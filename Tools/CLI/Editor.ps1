function Write-UnrealNetEditorShortcut([string] $Cli, [string] $Shell) {
    $output = [IO.Directory]::CreateDirectory("$root/out").FullName
    $engineRoot = (Get-Item -LiteralPath $Engine).FullName
    $link = (New-Object -ComObject WScript.Shell).CreateShortcut("$output\OpenEditor.lnk")
    $link.TargetPath = $Shell
    $link.Arguments = '-NoProfile -File "{0}" prepare "{1}" -Engine "{2}" -Open' -f $Cli,$uproject.FullName,$engineRoot
    $link.WorkingDirectory = $root
    $link.Description = "Build C# and open $name"
    $link.IconLocation = "$engineRoot\Engine\Binaries\Win64\UnrealEditor.exe,0"
    $link.Save()
}

function Build-UnrealNetEditor {
    $build = "$Engine/Engine/Build/BatchFiles/Build.bat"
    $editor = "$Engine/Engine/Binaries/Win64/UnrealEditor.exe"
    if (!(Test-Path -LiteralPath $build) -or !(Test-Path -LiteralPath $editor)) {
        throw "Expected a UE installation at $Engine. Specify -Engine <UE root>."
    }
    if ([IO.File]::Exists($player)) {
        try {
            $check = [IO.File]::Open($player,'Open','ReadWrite','None')
            $check.Dispose()
        } catch {
            throw "Close the editor for $name before running prepare."
        }
    }
    New-UnrealNetBindings
    # Different engine versions can build concurrently but otherwise rotate the same per-user UBT log.
    & $build "$($name)Editor" Win64 Development "-Project=$($uproject.FullName)" "-Log=$work/EditorBuild.txt" -WaitMutex -NoHotReloadFromIDE
    if ($LASTEXITCODE -or ![IO.File]::Exists($player) -or
        ![IO.File]::Exists("$bridge/Binaries/Win64/UnrealEditor-UnrealNetEditor.dll")) {
        throw "Failed to build the $name editor modules."
    }
    Install-UnrealNetHost
    Copy-Item -LiteralPath "$work/EditorTypes.json" -Destination "$managed/NativeTypes.json" -Force
    Copy-Item -LiteralPath "$work/EditorTypes.json","$work/EditorIndex.json" -Destination $managed -Force
    $cli = [IO.Path]::GetFullPath("$sdkRoot/unreal-net.ps1")
    $shell = (Get-Command pwsh.exe -CommandType Application | Select-Object -First 1).Source
    [IO.File]::WriteAllText("$work/EditorCli.txt",$cli)
    [IO.File]::WriteAllText("$work/EditorPwsh.txt",$shell)
    try {
        Write-UnrealNetEditorShortcut $cli $shell
        Write-Host "Editor shortcut: $root/out/OpenEditor.lnk"
    } catch {
        Write-Warning "Shortcut unavailable. Use prepare -Open instead. $_"
    }
    Write-Host "Ready for PIE: $($uproject.FullName)"
    if ($Open) {
        Start-Process -FilePath $editor -ArgumentList ('"{0}"' -f $uproject.FullName) -WorkingDirectory $root
    }
}
