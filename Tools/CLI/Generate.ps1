$gameBuild = if ($editorMode) { "$work/EditorGame" } else { "$work/Game" }

function Build-UnrealNetModule([int] $Version) {
    $options = @()
    if ($editorMode) {
        $options = @('-p:Optimize=false', '-p:DebugType=embedded', '-p:EmbedAllSources=true',
            "-p:CustomAfterMicrosoftCommonTargets=$sdkRoot/Tools/CLI/EditorMethods.targets")
    }
    & dotnet build $gameProject -c Release "-p:PatchVersion=$Version" @options --artifacts-path "$gameBuild$Version" --nologo -v:q
    if ($LASTEXITCODE) { throw "Game V$Version build failed." }
    if ($features.Count) { Build-UnrealNetFeatures -Options $options }
}

function Export-UnrealNetScripts([int] $Version, [string] $Destination) {
    $dll = "$gameBuild$Version/bin/$name/release/Orbit.Game.dll"
    $other = @(Get-UnrealNetFeatureAssemblies $Version)
    if ($editorMode) { $other = @('--index', $root) + $other }
    & dotnet $exporter --assembly $dll $Destination @other
    if ($LASTEXITCODE) { throw "Could not export the project's C# types." }
}

function Export-UnrealNetPreviews([string] $Directory = $work) {
    $other = @(Get-UnrealNetFeatureAssemblies)
    [IO.Directory]::CreateDirectory($Directory) | Out-Null
    & dotnet $exporter --previews "${gameBuild}1/bin/$name/release/Orbit.Game.dll" $Directory @other
    if ($LASTEXITCODE) { throw 'Could not generate editor previews.' }
}

function Export-UnrealNetBlueprints {
    $editor = "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
    $generator = "$artifacts/bin/Orbit.Generator/release/Orbit.Generator.dll"
    if (!(Test-Path -LiteralPath $editor -PathType Leaf) -or !(Test-Path -LiteralPath $generator -PathType Leaf)) {
        throw 'The UE editor and generator are required. Run prepare first.'
    }
    $request = [guid]::NewGuid().ToString('N')
    $scan = "$work/Scan-$request.json"
    $log = "$work/BlueprintScan.log"
    try {
        & $editor $uproject.FullName -unattended -nosplash -nosound -nullrhi -nop4 -NoLiveCoding -NoAutoSave -NoEditorStartupMap "-abslog=$log" "-OrbitScan=$request" '-ExecCmds=UnrealNet.ScanBlueprints,QUIT_EDITOR'
        if ($LASTEXITCODE -or !(Test-Path -LiteralPath $scan -PathType Leaf)) {
            throw "Blueprint scan failed. See $log and ensure the project was prepared with this SDK."
        }
        & dotnet $generator $root --blueprints $scan
        if ($LASTEXITCODE) { throw 'Could not generate Blueprint proxies.' }
    } finally {
        if ([IO.File]::Exists($scan)) { [IO.File]::Delete($scan) }
    }
}

function New-UnrealNetBindings {
    Install-UnrealNetBridge
    & dotnet build "$sdkRoot/Tools/Generator" -c Release --artifacts-path $artifacts --nologo -v:q
    if ($LASTEXITCODE) { throw 'Binding generator build failed.' }
    & dotnet build "$sdkRoot/Tools/BehaviorGenerator" -c Release --artifacts-path $artifacts --nologo -v:q
    if ($LASTEXITCODE) { throw 'C# behavior generator build failed.' }
    [IO.Directory]::CreateDirectory("$work/References") | Out-Null
    Copy-Item -LiteralPath "$artifacts/bin/Orbit.BehaviorGenerator/release/Orbit.BehaviorGenerator.dll" -Destination "$work/References" -Force
    for ($pass = 1; $pass -le 2; $pass++) {
        $before = (Get-FileHash -LiteralPath "$root/$header").Hash
        & "$sdkRoot/Export-Uht.ps1" -Engine $Engine -Project $uproject.FullName -Standalone
        & dotnet "$artifacts/bin/Orbit.Generator/release/Orbit.Generator.dll" $root --standalone $sdkRoot
        if ($LASTEXITCODE) { throw 'Generating native and managed bindings failed.' }
        & dotnet build "$sdkRoot/Tools/ScriptExport" -c Release @properties --artifacts-path $artifacts --nologo -v:q
        if ($LASTEXITCODE) { throw 'Building the script exporter failed.' }
        $tools = Split-Path -Parent $exporter
        Copy-Item -LiteralPath "$tools/Orbit.Bindings.dll","$tools/Orbit.Contracts.dll" -Destination "$work/References" -Force
        Build-UnrealNetModule 1
        Export-UnrealNetScripts 1 $root
        Write-UnrealNetBridgeDescriptor
        if ((Get-FileHash -LiteralPath "$root/$header").Hash -eq $before) {
            Export-UnrealNetPreviews
            Write-Host "Generated $name bindings at $bindings"
            return
        }
        # UHT now sees the component classes declared by this project's C# scripts.
    }
    throw 'C# reflection types changed on the second generation pass.'
}
