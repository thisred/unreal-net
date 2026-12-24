$featureBuild = if ($editorMode) { "$work/EditorFeatures" } else { "$work/Features" }

# A feature is an independently installable entry and the ProjectReference closure it owns.
# Ask MSBuild for effective paths and names, including imported props and conditioned items.
function Get-UnrealNetFeatureGraph {
    $folder = Join-Path $root 'Features'
    if (![IO.Directory]::Exists($folder)) { return }
    $owners = @{}
    $names = @{}
    $projects = @{}
    $maps = @{}
    $chunks = @{}
    $shared = @{}
    $common = [IO.Path]::GetFullPath("$root/Shared") + [IO.Path]::DirectorySeparatorChar
    function Read-FeatureProject([string] $Path, [string] $Owner, [string] $Base, [hashtable] $Files) {
        $path = [IO.Path]::GetFullPath($Path)
        if ($path.StartsWith($common, [StringComparison]::OrdinalIgnoreCase)) {
            if ($Base -ne $common -and !$shared.ContainsValue($path)) {
                throw "Shared library $path must also be a ProjectReference of the lobby."
            }
            $Base = $common
            $Files = $shared
        }
        if (!$path.StartsWith($Base, [StringComparison]::OrdinalIgnoreCase)) {
            throw "Cross-feature ProjectReference in $Owner to $path. Keep private projects under $Base."
        }
        if ($owners.ContainsKey($path)) {
            if (!$projects.ContainsKey($path)) { throw "Circular feature dependency at $path." }
            return $projects[$path]
        }
        $owners[$path] = $Owner
        $info = & dotnet msbuild $path -nologo -p:Configuration=Release -p:PatchVersion=1 "-p:BindingDir=$work/References" -getProperty:AssemblyName,OrbitMap,OrbitGameMode,OrbitChunk -getItem:ProjectReference
        if ($LASTEXITCODE) { throw "Cannot evaluate $path." }
        $info = $info | Out-String | ConvertFrom-Json
        $assembly = $info.Properties.AssemblyName
        if ($assembly -notmatch '\A[A-Za-z_][A-Za-z0-9_.-]*\z' -or $assembly -match '^(Orbit\.|System(\.|$)|Microsoft\.|mscorlib$|netstandard$)' -or $names.ContainsKey($assembly)) {
            throw "Invalid, reserved or duplicate feature assembly '$assembly' in $path."
        }
        $names[$assembly] = $path
        foreach ($reference in $info.Items.ProjectReference) {
            $null = Read-FeatureProject $reference.FullPath $Owner $Base $Files
        }
        $Files[$assembly] = $path
        $projects[$path] = $info.Properties
        return $info.Properties
    }

    $lobby = & dotnet msbuild $gameProject -nologo -p:Configuration=Release -p:PatchVersion=1 -getItem:ProjectReference
    if ($LASTEXITCODE) { throw "Cannot evaluate $gameProject." }
    foreach ($reference in ($lobby | Out-String | ConvertFrom-Json).Items.ProjectReference) {
        $null = Read-FeatureProject $reference.FullPath 'lobby' $common $shared
    }
    foreach ($dir in Get-ChildItem -LiteralPath $folder -Directory | Sort-Object Name) {
        $id = $dir.Name
        $entry = Join-Path $dir.FullName 'Managed'
        if (![IO.Directory]::Exists($entry)) { continue }
        $items = @(Get-ChildItem -LiteralPath $entry -File -Filter '*.csproj')
        if ($items.Count -ne 1 -or $id -notmatch '\A[A-Za-z][A-Za-z0-9_-]*\z') {
            throw "Expected Features/<id>/Managed with exactly one .csproj in $dir."
        }
        $files = @{}
        $props = Read-FeatureProject $items[0].FullName $id ($dir.FullName + [IO.Path]::DirectorySeparatorChar) $files
        $map = $props.OrbitMap
        if ($map -notmatch '\A/(Game|Engine)/[A-Za-z0-9_]+(/[A-Za-z0-9_]+)*\z' -or $maps.ContainsKey($map)) {
            throw "Supply a unique OrbitMap package name in $($items[0].FullName)."
        }
        $maps[$map] = $id
        $mode = if ($props.OrbitGameMode) { $props.OrbitGameMode }
        if ($mode -and $mode -notmatch '\A/Script/[A-Za-z0-9_]+\.[A-Za-z0-9_]+\z') { throw "Invalid OrbitGameMode in $id." }
        $chunk = 0
        if ($props.OrbitChunk) {
            if ($props.OrbitChunk -notmatch '^[1-9][0-9]{0,4}$' -or [int]$props.OrbitChunk -gt 32767 -or $chunks.ContainsKey($props.OrbitChunk)) {
                throw "Invalid or duplicate OrbitChunk in $id."
            }
            $chunk = [int]$props.OrbitChunk
            $chunks[$props.OrbitChunk] = $id
        }
        [pscustomobject]@{
            Id = $id; Map = $map; GameMode = $mode; Chunk = $chunk
            Project = $items[0]; Entry = $props.AssemblyName; Assemblies = @($files.Keys | Sort-Object)
            Shared = @($shared.Keys | Sort-Object)
        }
    }
}

function Build-UnrealNetFeatures([string[]] $Options) {
    foreach ($feature in $features) {
        $output = "$featureBuild/$($feature.Id)"
        & dotnet build $feature.Project.FullName -c Release -p:PatchVersion=1 "-p:BindingDir=$work/References" @options --artifacts-path $output --nologo -v:q
        if ($LASTEXITCODE) { throw "Feature build failed for $($feature.Id)." }
    }
}

function Get-UnrealNetFeatureAssemblies([int] $Version = 1) {
    if (!$features.Count) { return }
    foreach ($assembly in $features[0].Shared) {
        '--shared'
        [IO.Path]::GetFullPath("$gameBuild$Version/bin/$name/release/$assembly.dll")
    }
    foreach ($feature in $features) {
        $folder = "$featureBuild/$($feature.Id)/bin/$($feature.Project.BaseName)/release"
        foreach ($assembly in @($feature.Entry) + @($feature.Assemblies | Where-Object { $_ -ne $feature.Entry })) {
            $dll = "$folder/$assembly.dll"
            if (![IO.File]::Exists($dll)) { throw "Missing feature output $dll. Check ProjectReference and CopyLocal." }
            if ($assembly -eq $feature.Entry) { '--entry' } else { '--private' }
            [IO.Path]::GetFullPath($dll)
        }
    }
}

function Get-UnrealNetLobbyMap {
    $map = Get-Content -LiteralPath "$root/Config/DefaultEngine.ini" |
        Select-String -Pattern '^\s*GameDefaultMap\s*=\s*(/(?:Game|Engine)/[A-Za-z0-9_/]+)(?:\.[A-Za-z0-9_]+)?\s*$'
    if (@($map).Count -ne 1) { throw 'Set a single GameDefaultMap for the lobby in DefaultEngine.ini.' }
    $lobby = $map.Matches[0].Groups[1].Value
    if ($lobby -in $features.Map) { throw "Lobby and gameplay maps must be distinct: $lobby." }
    return $lobby
}

# The base client pins all expected bytes. Never take file names or trust decisions from an install.
function Publish-UnrealNetFeatures([string] $IndexRoot = $managed, [switch] $Refresh, [switch] $Server) {
    $index = "$IndexRoot/Orbit.Features.json"
    if ($Refresh -and [IO.File]::Exists("$managed/Orbit.Features.json") -ne ($features.Count -gt 0)) {
        throw 'Changing between single-project and multi-entry mode requires prepare.'
    }
    if (!$features.Count) {
        if ([IO.File]::Exists($index)) { [IO.File]::Delete($index) }
        return
    }
    $lobby = Get-UnrealNetLobbyMap
    $buildId = [guid]::NewGuid().ToString('N')
    $shared = [ordered]@{}
    foreach ($assembly in $features[0].Shared) {
        $leaf = "$assembly.dll"
        $path = "${gameBuild}1/bin/$name/release/$leaf"
        if (!$Refresh) {
            $dir = [IO.Directory]::CreateDirectory("$managed/Shared")
            Copy-Item -LiteralPath $path -Destination $dir.FullName -Force
        }
        $shared[$leaf] = (Get-FileHash -LiteralPath $path).Hash
    }
    if ($Refresh) {
        $current = Get-Content "$managed/Orbit.Features.json" -Raw | ConvertFrom-Json -AsHashtable
        if (($current.Shared | ConvertTo-Json -Compress) -cne ($shared | ConvertTo-Json -Compress)) {
            throw 'Shared libraries changed. Close the editor and run prepare.'
        }
    }
    # Dedicated servers ship every gameplay assembly and keep all cooked chunks mounted.
    $bundled = $editorMode -or $Server
    $output = if ($bundled) { "$managed/Features/$buildId" } else { "$root/out/Features/$buildId" }
    $plans = foreach ($feature in $features) {
        $target = [IO.Directory]::CreateDirectory("$output/$($feature.Id)").FullName
        $files = [ordered]@{}
        $pak = $null
        if (!$bundled -and $feature.Chunk) {
            Export-UnrealNetChunk -ProjectRoot $root -ChunkId $feature.Chunk -Destination $target -Engine $Engine
            $pak = "pakchunk$($feature.Chunk)-Windows.pak"
            foreach ($ext in 'pak','utoc','ucas') {
                $leaf = [IO.Path]::ChangeExtension($pak, $ext)
                $files[$leaf] = (Get-FileHash -LiteralPath "$target/$leaf").Hash
            }
        }
        $folder = "$featureBuild/$($feature.Id)/bin/$($feature.Project.BaseName)/release"
        foreach ($assembly in $feature.Assemblies) {
            $leaf = "$assembly.dll"
            Copy-Item -LiteralPath "$folder/$leaf" -Destination $target -Force
            $files[$leaf] = (Get-FileHash -LiteralPath "$target/$leaf").Hash
        }
        $sizes = [ordered]@{}
        foreach ($leaf in $files.Keys) { $sizes[$leaf] = (Get-Item -LiteralPath "$target/$leaf").Length }
        [ordered]@{ Id = $feature.Id; Map = $feature.Map; GameMode = $feature.GameMode
            Entry = $feature.Entry; Pak = $pak; Files = $files; Sizes = $sizes }
    }
    $json = [ordered]@{ Format = 1; BuildId = $buildId; Lobby = $lobby; Shared = $shared; Features = @($plans) } |
        ConvertTo-Json -Depth 6
    [IO.File]::WriteAllText("$index.tmp", $json)
    [IO.File]::Move("$index.tmp", $index, $true)
    Write-Host "Gameplay packages: $output"
}
