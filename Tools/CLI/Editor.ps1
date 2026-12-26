function Write-UnrealNetEditorShortcut([string] $Cli, [string] $Shell) {
    $output = [IO.Directory]::CreateDirectory("$root/out").FullName
    $engineRoot = (Get-Item -LiteralPath $Engine).FullName
    $link = (New-Object -ComObject WScript.Shell).CreateShortcut("$output\OpenEditor.lnk")
    $link.TargetPath = $Shell
    $link.Arguments = '-NoProfile -File "{0}" compile "{1}" -Engine "{2}" -Open' -f $Cli,$uproject.FullName,$engineRoot
    $link.WorkingDirectory = $root
    $link.Description = "Build C# and open $name"
    $link.IconLocation = "$engineRoot\Engine\Binaries\Win64\UnrealEditor.exe,0"
    $link.Save()
}

function Get-UnrealNetEditorInputs {
    # Ignore compiler intermediates, cooked assets and gameplay C# sources.
    $hash = [Security.Cryptography.IncrementalHash]::CreateHash([Security.Cryptography.HashAlgorithmName]::SHA256)
    try {
        $dirs = @('Managed/Bindings','Managed/Contracts','Managed/Host','Tools/BehaviorGenerator',
            'Tools/CLI','Tools/Editor','Tools/Generator','Tools/UhtExport','Tools/ScriptExport','Plugins/OrbitBridge/Source') |
            ForEach-Object { "$sdkRoot/$_" }
        if ([IO.Directory]::Exists("$root/Source")) { $dirs += "$root/Source" }
        # The SDK itself may live under a project's Intermediate/SDK directory.
        # Exclude build outputs only below each individual source root.
        $inputs = @(foreach ($dir in $dirs) {
            Get-ChildItem -LiteralPath $dir -Recurse -File | Where-Object {
                $_.Extension -in '.cpp','.inl','.inc','.h','.cs','.csproj','.props','.targets','.ps1','.uplugin' -and
                    [IO.Path]::GetRelativePath($dir,$_.FullName) -notmatch '(^|[/\\])(obj|bin|Intermediate|Binaries)[/\\]'
            }
        })
        foreach ($file in 'Managed/Directory.Build.props','Export-Uht.ps1','Plugins/OrbitBridge/OrbitBridge.uplugin') {
            if ([IO.File]::Exists("$sdkRoot/$file")) { $inputs += Get-Item -LiteralPath "$sdkRoot/$file" }
        }
        $inputs += Get-Item -LiteralPath $uproject.FullName,"$sdkRoot/unreal-net.ps1","$Engine/Engine/Build/Build.version"
        foreach ($inputFile in $inputs | Sort-Object FullName) {
            $hash.AppendData([Text.Encoding]::UTF8.GetBytes($inputFile.FullName))
            $hash.AppendData([Security.Cryptography.SHA256]::HashData([IO.File]::ReadAllBytes($inputFile.FullName)))
        }
        return [Convert]::ToHexString($hash.GetHashAndReset())
    } finally { $hash.Dispose() }
}

function Assert-UnrealNetEditorIdle {
    foreach ($dll in "$bridge/Binaries/Win64/UnrealEditor-OrbitBridge.dll","$bridge/Binaries/Win64/UnrealEditor-UnrealNetEditor.dll") {
        if (![IO.File]::Exists($dll)) { continue }
        try {
            $check = [IO.File]::Open($dll,'Open','ReadWrite','None')
            $check.Dispose()
        } catch {
            throw "The editor module for $name is in use. Compile C# inside the editor or close it before an offline build."
        }
    }
}

function Clear-UnrealNetOfflineStage([string] $Id) {
    # Only remove known outputs of this invocation. Retain backups after a failed publication.
    $stage = Join-Path $managed "Stage/$Id"
    if ($Id -cmatch '^[0-9a-f]{32}$' -and [IO.Directory]::Exists($stage) -and
        !((Get-Item -LiteralPath $stage).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        foreach ($item in 'EditorTypes.json','EditorIndex.json','Orbit.Game.dll','Orbit.Features.json') {
            [IO.File]::Delete("$stage/$item")
        }
        $previews = "$stage/Previews"
        if ([IO.Directory]::Exists($previews) -and
            !((Get-Item -LiteralPath $previews).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            foreach ($preview in Get-ChildItem -LiteralPath $previews -File -Filter '*.preview') {
                if (!($preview.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
                    [IO.File]::Delete($preview.FullName)
                }
            }
        }
        foreach ($dir in "$stage/Previews",$stage) {
            if ([IO.Directory]::Exists($dir) -and !((Get-Item -LiteralPath $dir).Attributes -band [IO.FileAttributes]::ReparsePoint) -and
                !(Get-ChildItem -LiteralPath $dir -Force)) { [IO.Directory]::Delete($dir) }
        }
    }
}

function Invoke-UnrealNetLayout([string] $Id) {
    $result = "$work/Apply-$Id.txt"
    $log = "$work/Apply.log"
    Write-Host '[UnrealNet:Layout] Validating changed declarations in the editor.'
    try {
        & "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" $uproject.FullName -unattended -nosplash -nosound -nullrhi -nop4 -NoLiveCoding -NoAutoSave -NoEditorStartupMap "-abslog=$log" "-OrbitApply=$Id" '-ExecCmds=UnrealNet.ApplyCandidate,QUIT_EDITOR'
        if ($LASTEXITCODE -or ![IO.File]::Exists($result)) { throw "Editor validation failed. See $log." }
        $message = [IO.File]::ReadAllText($result)
        if ($message -ceq 'OK' -or $message -match 'requires prepare') {
            Clear-UnrealNetOfflineStage $Id
        }
        if ($message -ceq 'OK') { return }
        if ($message -match 'requires prepare') { Stop-UnrealNetBuild $message }
        throw "Could not apply the C# changes. $message See $log."
    } finally { [IO.File]::Delete($result) }
}

function Invoke-UnrealNetCompile {
    Assert-UnrealNetEditorIdle
    try {
        Assert-UnrealNetPackage
        if (![IO.File]::Exists($blueprintSource) -and [IO.File]::Exists($blueprintSnapshot)) {
            Stop-UnrealNetBuild 'Recreating missing Blueprint proxies from the project snapshot.'
        }
        $stamp = "$work/CompileInputs.txt"
        if (![IO.File]::Exists($stamp) -or ![IO.File]::Exists("$bridge/Binaries/Win64/UnrealEditor-UnrealNetEditor.dll") -or
            [IO.File]::ReadAllText($stamp) -cne (Get-UnrealNetEditorInputs)) {
            Stop-UnrealNetBuild 'Editor, SDK or native project inputs changed.'
        }
        Publish-UnrealNetModule 1 $managed -Offline
    } catch {
        # Never treat compiler diagnostics, IO errors, or invalid assets as a request to rebuild.
        if ($_.Exception.Data['UnrealNetReason'] -ne 'Prepare') { throw }
        Write-Host "[UnrealNet:Native] $($_.Exception.Message)"
        Build-UnrealNetEditor
        return
    }
    if ($Open) {
        Start-Process -FilePath "$Engine/Engine/Binaries/Win64/UnrealEditor.exe" -ArgumentList ('"{0}"' -f $uproject.FullName) -WorkingDirectory $root
    }
}

function Build-UnrealNetEditorModules([switch] $Generate) {
    $build = "$Engine/Engine/Build/BatchFiles/Build.bat"
    $editor = "$Engine/Engine/Binaries/Win64/UnrealEditor.exe"
    if (!(Test-Path -LiteralPath $build) -or !(Test-Path -LiteralPath $editor)) {
        throw "Expected a UE installation at $Engine. Specify -Engine <UE root>."
    }
    Assert-UnrealNetEditorIdle
    if ($Generate) { New-UnrealNetBindings }
    # Different engine versions can build concurrently but otherwise rotate the same per-user UBT log.
    & $build "$($name)Editor" Win64 Development "-Project=$($uproject.FullName)" "-Log=$work/EditorBuild.txt" -WaitMutex -NoHotReloadFromIDE
    if ($LASTEXITCODE -or ![IO.File]::Exists("$bridge/Binaries/Win64/UnrealEditor-OrbitBridge.dll") -or
        ![IO.File]::Exists("$bridge/Binaries/Win64/UnrealEditor-UnrealNetEditor.dll")) {
        throw "Failed to build the $name editor modules."
    }
}

function Build-UnrealNetEditor {
    Build-UnrealNetEditorModules -Generate
    Install-UnrealNetHost
    Copy-Item -LiteralPath "$work/EditorTypes.json" -Destination "$managed/NativeTypes.json" -Force
    Copy-Item -LiteralPath "$work/EditorTypes.json","$work/EditorIndex.json" -Destination $managed -Force
    $cli = [IO.Path]::GetFullPath("$sdkRoot/unreal-net.ps1")
    $shell = (Get-Command pwsh.exe -CommandType Application | Select-Object -First 1).Source
    [IO.File]::WriteAllText("$work/EditorCli.txt",$cli)
    [IO.File]::WriteAllText("$work/EditorGenerator.txt",[IO.Path]::GetFullPath("$artifacts/bin/Orbit.Generator/release/Orbit.Generator.dll"))
    [IO.File]::WriteAllText("$work/EditorPwsh.txt",$shell)
    try {
        Write-UnrealNetEditorShortcut $cli $shell
        Write-Host "Editor shortcut: $root/out/OpenEditor.lnk"
    } catch {
        Write-Warning "Shortcut unavailable. Use prepare -Open instead. $_"
    }
    [IO.File]::WriteAllText("$work/CompileInputs.txt", (Get-UnrealNetEditorInputs))
    Write-Host "Ready for PIE: $($uproject.FullName)"
    if ($Open) {
        Start-Process -FilePath $editor -ArgumentList ('"{0}"' -f $uproject.FullName) -WorkingDirectory $root
    }
}
