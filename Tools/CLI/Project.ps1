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
    $association = '5.7'
    $engineOption = ''
    if ($EngineRoot) {
        $EngineRoot = (Get-Item -LiteralPath $EngineRoot).FullName
        $version = Get-Content -LiteralPath "$EngineRoot/Engine/Build/Build.version" -Raw | ConvertFrom-Json
        $association = "$($version.MajorVersion).$($version.MinorVersion)"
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
        if ($association -eq '5.9') {
            if ($relative -eq 'FirstGame.uproject') {
                $text = $text.Replace('"EngineAssociation": "5.7"', '"EngineAssociation": "5.9"')
            } elseif ($relative.EndsWith('.Target.cs')) {
                $text = $text.Replace('BuildSettingsVersion.V6', 'BuildSettingsVersion.V8').Replace('Unreal5_7', 'Unreal5_9')
            } elseif ($relative -eq 'Config/DefaultGame.ini') {
                # UE 5.9 loads BrushBounds and M_BrushSprite_01 at startup even on the empty Entry map.
                # Both reference editor-only packages. Limit this workaround to newly created blank projects.
                $text = $text.TrimEnd() + [Environment]::NewLine + (@(
                    '; UE 5.9 Landmass brush previews reference editor content. Revisit these exclusions if using Landmass.'
                    '+DirectoriesToNeverCook=(Path="/Landmass/Landscape/BlueprintBrushes/Materials/Internal")'
                    '+DirectoriesToNeverCook=(Path="/Landmass/Landscape/BlueprintBrushes/Materials/Sprite")'
                    ''
                ) -join [Environment]::NewLine)
            } elseif ($relative -eq 'README.md') {
                $text = $text.Replace('UE 5.7.4', 'UE 5.9').Replace('UE_5.7', 'UE_5.9')
                $text = $text.Replace('把第一行改为 SDK 中脚本的实际位置。', '把脚本和引擎路径改为本机的实际位置。')
                foreach ($commandName in 'prepare','generate','build') {
                    $commandText = '& $net ' + $commandName + ' .'
                    $text = $text.Replace($commandText, $commandText + " -Engine 'D:\Epic\UE_5.9'")
                }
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
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target)) | Out-Null
        if (!(Test-Path -LiteralPath $target) -or (Get-FileHash -LiteralPath $target).Hash -ne (Get-FileHash -LiteralPath $file.FullName).Hash) {
            Copy-Item -LiteralPath $file.FullName -Destination $target -Force
            # SDK archives carry reproducible timestamps. UBT must see changed inputs as newer than cached objects.
            [IO.File]::SetLastWriteTimeUtc($target, [DateTime]::UtcNow)
        }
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
    $plugin = Get-Content -LiteralPath "$source/OrbitBridge.uplugin" -Raw | ConvertFrom-Json
    $plugin.Modules = @($plugin.Modules | Where-Object Name -CEQ 'OrbitBridge')
    $plugin.SupportedTargetPlatforms = @('Win64')
    $plugin.Modules[0].PlatformAllowList = @('Win64')
    $plugin.Modules += [ordered]@{
        Name = 'UnrealNetEditor'
        Type = 'EditorNoCommandlet'
        LoadingPhase = 'PostEngineInit'
        PlatformAllowList = @('Win64')
    }
    $descriptorPath = "$bridge/OrbitBridge.uplugin"
    $json = $plugin | ConvertTo-Json -Depth 8
    if (![IO.File]::Exists($descriptorPath) -or [IO.File]::ReadAllText($descriptorPath) -cne $json) {
        [IO.File]::WriteAllText($descriptorPath,$json)
    }
    Copy-UnrealNetSource "$source/Source/OrbitBridge" "$bridge/Source/OrbitBridge"
    Copy-UnrealNetSource "$sdkRoot/Tools/Editor/UnrealNetEditor" "$bridge/Source/UnrealNetEditor"
    # UHT builds the first world surface before the project's business assembly exists.
    if (!(Test-Path -LiteralPath "$root/$header")) { [IO.File]::WriteAllText("$root/$header","#pragma once") }
}
