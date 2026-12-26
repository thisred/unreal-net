function Get-UnrealNetProject([string] $Path) {
    $item = Get-Item -LiteralPath $Path
    if ($item.PSIsContainer) {
        $projects = @(Get-ChildItem -LiteralPath $item.FullName -File -Filter '*.uproject')
        if ($projects.Count -ne 1) { throw 'Specify a single .uproject or its containing folder.' }
        $item = $projects[0]
    }
    if ($item.Extension -ne '.uproject' -or $item.BaseName -cnotmatch '^[A-Za-z][A-Za-z0-9_]*$') {
        throw 'Expected a UE project with a C++ identifier as its name.'
    }
    if ($item.DirectoryName -eq $sdkRoot) { throw 'Use Build.ps1 for the Orbit demo, or select a separate project.' }
    return $item
}

function New-UnrealNetProject([string] $Path, [string] $EngineRoot) {
    $destination = [IO.Path]::TrimEndingDirectorySeparator($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path))
    $title = [IO.Path]::GetFileName($destination)
    if ($title -cnotmatch '^[A-Za-z][A-Za-z0-9_]*$') { throw 'Choose an ASCII project name beginning with a letter.' }
    if ((Test-Path -LiteralPath $destination) -and
        (!(Test-Path -LiteralPath $destination -PathType Container) -or (Get-ChildItem -LiteralPath $destination -Force))) {
        throw "Refusing to overwrite a nonempty path: $destination"
    }
    $legacy57 = $false
    $engineOption = ''
    if ($EngineRoot) {
        $EngineRoot = (Get-Item -LiteralPath $EngineRoot).FullName
        $version = Get-Content -LiteralPath "$EngineRoot/Engine/Build/Build.version" -Raw | ConvertFrom-Json
        $legacy57 = $version.MajorVersion -eq 5 -and $version.MinorVersion -eq 7
        $engineOption = " -Engine '$($EngineRoot.Replace("'","''"))'"
    }
    $template = "$sdkRoot/Samples/FirstGame"
    $files = @('.gitignore','FirstGame.uproject','Config/DefaultEngine.ini','Config/DefaultGame.ini','Content/.gitkeep',
        'Source/FirstGame.Target.cs','Source/FirstGameEditor.Target.cs','Source/FirstGame/FirstGame.cpp',
        'Source/FirstGame/FirstGame.Build.cs','Managed/FirstGame.csproj','Managed/GameEntry.cs','Managed/AFirstGameBeacon.cs','README.md')
    $guid = [guid]::NewGuid().ToString('N').ToUpperInvariant()
    foreach ($relative in $files) {
        $target = Join-Path $destination $relative.Replace('FirstGame',$title)
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target)) | Out-Null
        $text = [IO.File]::ReadAllText("$template/$relative").Replace('FirstGame',$title).Replace('1425166D4E174B99AE17B78FA0505AA8',$guid)
        # The template targets 5.9. Preserve the previous settings for an explicitly selected 5.7 installation.
        if ($legacy57) {
            if ($relative -eq 'FirstGame.uproject') {
                $text = $text.Replace('"EngineAssociation": "5.9"', '"EngineAssociation": "5.7"')
            } elseif ($relative.EndsWith('.Target.cs')) {
                $text = $text.Replace('BuildSettingsVersion.V8', 'BuildSettingsVersion.V6').Replace('Unreal5_9', 'Unreal5_7')
            } elseif ($relative -eq 'Config/DefaultGame.ini') {
                $text = $text -creplace '(?m)^(?:; UE 5\.9 Landmass |\+DirectoriesToNeverCook=\(Path="/Landmass/)[^\r\n]*\r?\n?', ''
            } elseif ($relative -eq 'README.md') {
                $text = $text.Replace('UE 5.9', 'UE 5.7.4').Replace('UE_5.9', 'UE_5.7')
            }
        }
        [IO.File]::WriteAllText($target,$text)
    }
    Write-Host "Created $destination/$title.uproject"
    Write-Host "Editor: ./unreal-net.ps1 prepare '$destination'$engineOption -Open"
    Write-Host "Shipping: ./unreal-net.ps1 build '$destination'$engineOption"
}

function Copy-UnrealNetSource([string] $SourcePath, [string] $TargetPath) {
    foreach ($file in Get-ChildItem -LiteralPath $SourcePath -File -Recurse) {
        if ($file.Name -in 'OrbitGenerated.inl','OrbitScriptTypes.h') { continue }
        $target = Join-Path $TargetPath ([IO.Path]::GetRelativePath($SourcePath,$file.FullName))
        # Preserve the last cook table across prepare and incremental builds.
        if ($file.Name -eq 'OrbitCookedFactories.inl' -and [IO.File]::Exists($target)) { continue }
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target)) | Out-Null
        if (!(Test-Path -LiteralPath $target) -or (Get-FileHash -LiteralPath $target).Hash -ne (Get-FileHash -LiteralPath $file.FullName).Hash) {
            Copy-Item -LiteralPath $file.FullName -Destination $target -Force
            # SDK archives carry reproducible timestamps. UBT must see changed inputs as newer than cached objects.
            [IO.File]::SetLastWriteTimeUtc($target, [DateTime]::UtcNow)
        }
    }
}

function Write-UnrealNetBridgeDescriptor {
    $source = "$sdkRoot/Plugins/OrbitBridge"
    $plugin = Get-Content -LiteralPath "$source/OrbitBridge.uplugin" -Raw | ConvertFrom-Json
    $plugin.Modules = @($plugin.Modules | Where-Object Name -CEQ 'OrbitBridge')
    $plugin.SupportedTargetPlatforms = @('Win64')
    $plugin.Modules[0].PlatformAllowList = @('Win64')
    $plugin.Modules += [ordered]@{
        Name = 'UnrealNetEditor'
        # Blueprint component contracts also apply to commandlet compilation and cook.
        Type = 'Editor'
        LoadingPhase = 'PostEngineInit'
        PlatformAllowList = @('Win64')
    }
    # UBT runs these steps before expanding RuntimeDependencies, including on
    # incremental builds. Keep machine-specific SDK paths out of the descriptor.
    $plugin | Add-Member -Force -NotePropertyName PreBuildSteps -NotePropertyValue @{
        Win64 = @('if "$(TargetPlatform)"=="Win64" if not "$(TargetType)"=="Editor" pwsh.exe -NoProfile -NonInteractive -File "$(PluginDir)/Stage.ps1" -Project "$(ProjectFile)" -Kind "$(TargetType)"')
    }
    if (Test-Path -LiteralPath "$root/$header" -PathType Leaf) {
        foreach ($line in [IO.File]::ReadLines("$root/$header")) {
            if ($line.StartsWith('#include "OrbitScriptTypes.generated.h"')) { break }
            if ($line -cmatch '^// OrbitBasePlugin ([A-Za-z_][A-Za-z_0-9]*)$' -and $plugin.Plugins.Name -notcontains $Matches[1]) {
                $plugin.Plugins += [ordered]@{ Name = $Matches[1]; Enabled = $true }
            }
        }
    }
    $descriptorPath = "$bridge/OrbitBridge.uplugin"
    $json = $plugin | ConvertTo-Json -Depth 8
    if (![IO.File]::Exists($descriptorPath) -or [IO.File]::ReadAllText($descriptorPath) -cne $json) {
        [IO.File]::WriteAllText($descriptorPath,$json)
    }
}

function Install-UnrealNetBridge {
    $source = "$sdkRoot/Plugins/OrbitBridge"
    $marker = "$bridge/.unreal-net"
    if ((Test-Path -LiteralPath $bridge) -and !(Test-Path -LiteralPath $marker -PathType Leaf)) {
        throw "This is not a generated plugin directory. Preserve your existing plugin at $bridge."
    }
    $descriptor = Get-Content -Raw -LiteralPath $uproject.FullName | ConvertFrom-Json
    if (!($descriptor.Plugins | Where-Object { $_.Name -eq 'OrbitBridge' -and $_.Enabled })) {
        throw "Enable OrbitBridge in $($uproject.Name) first."
    }
    [IO.Directory]::CreateDirectory($bridge) | Out-Null
    [IO.File]::WriteAllText($marker,'Generated by unreal-net. Edit the SDK source instead.')
    Copy-Item -LiteralPath "$sdkRoot/Tools/CLI/Stage.ps1" -Destination "$bridge/Stage.ps1" -Force
    @{ Sdk = $sdkRoot; DotNet = (Get-Command dotnet.exe -CommandType Application | Select-Object -First 1).Source } |
        ConvertTo-Json | Set-Content -LiteralPath "$work/Stage.json" -Encoding utf8NoBOM
    Write-UnrealNetBridgeDescriptor
    Copy-UnrealNetSource "$source/Source/OrbitBridge" "$bridge/Source/OrbitBridge"
    Copy-UnrealNetSource "$sdkRoot/Tools/Editor/UnrealNetEditor" "$bridge/Source/UnrealNetEditor"
    # UHT builds the first world surface before the project's business assembly exists.
    if (!(Test-Path -LiteralPath "$root/$header")) { [IO.File]::WriteAllText("$root/$header","#pragma once") }
}
