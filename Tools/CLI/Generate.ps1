$gameBuild = if ($editorMode) { "$work/EditorGame" } else { "$work/Game" }
$blueprintSource = "$root/Managed/UnrealNetBlueprints.g.cs"
$blueprintSnapshot = "$root/Managed/UnrealNetBlueprints.snapshot.zip"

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

# Only projects that opt in via 'blueprints -Snapshot' track this file. It stores
# scan inputs, not generated C#, so the current SDK and UHT surface drive recovery.
function Write-UnrealNetBlueprintSnapshot([string] $Scan) {
    $document = [Text.Json.JsonDocument]::Parse([IO.File]::ReadAllText($Scan), [Text.Json.JsonDocumentOptions]::new())
    try {
        # Asset registry enumeration order varies between processes. Preserve the
        # original field, parameter and enum order inside each individual asset.
        $rows = [Collections.Generic.SortedDictionary[string,Text.Json.JsonElement]]::new([StringComparer]::Ordinal)
        foreach ($row in $document.RootElement.EnumerateArray()) { $rows.Add($row.GetProperty('path').GetString(), $row) }
        $bytes = [Text.Json.JsonSerializer]::SerializeToUtf8Bytes([Text.Json.JsonElement[]]$rows.Values,
            [Text.Json.JsonElement[]], [Text.Json.JsonSerializerOptions]::new())
    } finally { $document.Dispose() }
    $hash = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes))
    $files = [ordered]@{ 'scan.json' = $bytes; 'UnrealNet.v1.sha256' = [Text.Encoding]::ASCII.GetBytes($hash) }
    $temp = "$blueprintSnapshot.$([guid]::NewGuid().ToString('N')).tmp"
    try {
        $archive = [IO.Compression.ZipFile]::Open($temp, [IO.Compression.ZipArchiveMode]::Create)
        try {
            foreach ($part in $files.GetEnumerator()) {
                $entry = $archive.CreateEntry($part.Key)
                $entry.LastWriteTime = [DateTimeOffset]::new(2000,1,1,0,0,0,[TimeSpan]::Zero)
                $stream = $entry.Open()
                try { $stream.Write($part.Value, 0, $part.Value.Length) } finally { $stream.Dispose() }
            }
        } finally { $archive.Dispose() }
        if ([IO.File]::Exists($blueprintSnapshot)) {
            $previous = [IO.Compression.ZipFile]::OpenRead($blueprintSnapshot)
            try {
                if ($previous.Entries.Count -ne 2 -or !$previous.GetEntry('scan.json') -or !$previous.GetEntry('UnrealNet.v1.sha256')) {
                    throw "Refusing to overwrite an unrelated archive at $blueprintSnapshot."
                }
            } finally { $previous.Dispose() }
            if ((Get-FileHash -LiteralPath $temp).Hash -ceq (Get-FileHash -LiteralPath $blueprintSnapshot).Hash) { return }
        }
        [IO.File]::Move($temp, $blueprintSnapshot, $true)
        Write-Host "Updated Blueprint scan snapshot at $blueprintSnapshot"
    } finally { [IO.File]::Delete($temp) }
}

function Read-UnrealNetBlueprintSnapshot([string] $OutputFile) {
    $archive = [IO.Compression.ZipFile]::OpenRead($blueprintSnapshot)
    try {
        $json = $archive.GetEntry('scan.json')
        $hash = $archive.GetEntry('UnrealNet.v1.sha256')
        if ($archive.Entries.Count -ne 2 -or !$json -or !$hash -or $hash.Length -ne 64) {
            throw "Invalid Blueprint snapshot at $blueprintSnapshot. Restore the tracked snapshot."
        }
        # Never extract arbitrary archive paths, even inside the scratch directory.
        $reader = [IO.BinaryReader]::new($json.Open())
        try { $bytes = $reader.ReadBytes([int]$json.Length) } finally { $reader.Dispose() }
        $reader = [IO.BinaryReader]::new($hash.Open())
        try { $expected = [Text.Encoding]::ASCII.GetString($reader.ReadBytes(64)) } finally { $reader.Dispose() }
        if ($bytes.Length -ne $json.Length -or [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes)) -cne $expected) {
            throw "Blueprint snapshot checksum failed at $blueprintSnapshot. Restore the tracked snapshot."
        }
        [IO.File]::WriteAllBytes($OutputFile, $bytes)
    } finally { $archive.Dispose() }
}

function Sync-UnrealNetBlueprintSnapshot([string] $VerifyScan) {
    if (![IO.File]::Exists($blueprintSnapshot) -or (!$VerifyScan -and [IO.File]::Exists($blueprintSource))) { return }
    $generator = "$artifacts/bin/Orbit.Generator/release/Orbit.Generator.dll"
    $scratch = "$work/Blueprint-$([guid]::NewGuid().ToString('N'))"
    $scan = "$scratch/Snapshot.json"
    $surface = "$scratch/Intermediate/Bindings/surface.json"
    $output = "$scratch/Managed/UnrealNetBlueprints.g.cs"
    [void][IO.Directory]::CreateDirectory("$scratch/Managed")
    [void][IO.Directory]::CreateDirectory("$scratch/Intermediate/Bindings")
    try {
        Read-UnrealNetBlueprintSnapshot $scan
        [IO.File]::Copy("$root/Intermediate/Bindings/surface.json", $surface)
        foreach ($inputFile in $scan, $VerifyScan) {
            if (!$inputFile) { continue }
            & dotnet $generator $scratch --blueprints $inputFile
            if ($LASTEXITCODE) { throw "Could not generate Blueprint proxies from $inputFile." }
            if ($VerifyScan) {
                if (![IO.File]::Exists($blueprintSource) -or
                    [IO.File]::ReadAllText($output).ReplaceLineEndings() -cne [IO.File]::ReadAllText($blueprintSource).ReplaceLineEndings()) {
                    $source = if ($inputFile -eq $scan) { 'tracked snapshot' } else { 'live Blueprint assets' }
                    throw "The $source and $blueprintSource differ. Run blueprints, review the changes, then rebuild."
                }
            } else {
                [IO.File]::Move($output, $blueprintSource)
                Write-Host "Restored $blueprintSource from $blueprintSnapshot"
            }
        }
    } finally {
        foreach ($file in $output, $scan, $surface) { [IO.File]::Delete($file) }
        foreach ($dir in "$scratch/Managed", "$scratch/Intermediate/Bindings", "$scratch/Intermediate", $scratch) {
            if ([IO.Directory]::Exists($dir) -and !(Get-ChildItem -LiteralPath $dir -Force)) { [IO.Directory]::Delete($dir) }
        }
    }
}

function Assert-UnrealNetBlueprintSnapshot {
    if (![IO.File]::Exists($blueprintSnapshot)) { return }
    . "$sdkRoot/Tools/CLI/Editor.ps1"
    Build-UnrealNetEditorModules
    Export-UnrealNetBlueprints -Verify
}

function Export-UnrealNetBlueprints([switch] $SaveSnapshot, [switch] $Verify) {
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
        if ($Verify) {
            Sync-UnrealNetBlueprintSnapshot -VerifyScan $scan
            Write-Host 'Verified project Blueprint proxies against the snapshot and live assets.'
            return
        }
        & dotnet $generator $root --blueprints $scan
        if ($LASTEXITCODE) { throw 'Could not generate Blueprint proxies.' }
        if ($SaveSnapshot -or [IO.File]::Exists($blueprintSnapshot)) { Write-UnrealNetBlueprintSnapshot $scan }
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
        Sync-UnrealNetBlueprintSnapshot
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
