# UE 5.9 Win64/IoStore. Always scope generated settings to the cook.
function Invoke-UnrealNetCookWithChunks {
    param(
        [Parameter(Mandatory)][string] $ProjectRoot,
        [Parameter(Mandatory)][AllowEmptyCollection()][object[]] $Features,
        [string] $LobbyMap,
        [Parameter(Mandatory)][scriptblock] $Cook,
        [switch] $CookGeneratedClasses
    )
    if (!$Features.Count -and !$CookGeneratedClasses) { & $Cook; return }
    $directories = @{}
    $maps = [Collections.Generic.List[string]]::new()
    if ($LobbyMap) { $maps.Add($LobbyMap) }
    foreach ($feature in $Features) {
        $maps.Add($feature.Map)
        if ($feature.Chunk -le 0) { continue }
        if ($feature.Map -notmatch '^/Game/([A-Za-z0-9_]+)/[A-Za-z0-9_/]+$') {
            throw "Place the chunked map $($feature.Map) under /Game/<dedicated directory>/."
        }
        $folder = $Matches[1]
        if ($CookGeneratedClasses -and $folder -eq 'UnrealNet') {
            throw 'Generated C# classes must stay in the base game. Move the optional map outside /Game/UnrealNet/.'
        }
        if ($directories.ContainsKey($folder)) { throw "Multiple chunks claim /Game/$folder." }
        if ($LobbyMap -like "/Game/$folder/*") { throw "Lobby $LobbyMap cannot be in an optional chunk." }
        $directories[$folder] = $feature.Chunk
    }
    foreach ($feature in $Features) {
        if ($feature.Chunk -eq 0 -and $feature.Map -match '^/Game/([^/]+)/' -and $directories.ContainsKey($Matches[1])) {
            throw "Base map $($feature.Map) cannot be in an optional chunk."
        }
    }

    # C# travel uses package names, so a map without a reference in another
    # cooked asset needs an explicit cook rule even when it stays in chunk 0.
    $rules = [Collections.Generic.List[string]]::new()
    foreach ($map in $maps | Sort-Object -Unique) {
        if ($map -notmatch '\A/(Game|Engine)/[A-Za-z0-9_]+(/[A-Za-z0-9_]+)*\z') {
            throw "Invalid gameplay map package '$map'."
        }
        $rules.Add('+MapsToCook=(FilePath="' + $map + '")')
    }
    # Generic factories resolve these classes by path even if no map references them.
    if ($CookGeneratedClasses) {
        $rules.Add('+DirectoriesToAlwaysCook=(Path="/Game/UnrealNet/Generated")')
    }
    $ini = (Get-Item -LiteralPath "$ProjectRoot/Config/DefaultGame.ini").FullName
    $utf8 = [Text.UTF8Encoding]::new($false, $true)
    $null = $utf8.GetString([IO.File]::ReadAllBytes($ini))
    $added = [Collections.Generic.List[string]]::new()
    try {
        $block = "`n[/Script/UnrealEd.ProjectPackagingSettings]`n" + ($rules -join "`n") + "`n"
        [IO.File]::AppendAllText($ini, $block)
        $added.Add($block)
        foreach ($folder in $directories.Keys | Sort-Object) {
            New-UnrealNetChunk -ProjectRoot $ProjectRoot -Directory $folder -ChunkId $directories[$folder] -Added $added
        }
        & $Cook
    } finally {
        if ($added.Count) {
            # Read bytes as UTF-8 without stripping the original BOM. Remove only
            # our exact additions so unrelated edits made during UAT survive.
            $current = $utf8.GetString([IO.File]::ReadAllBytes($ini))
            foreach ($block in $added) {
                $position = $current.LastIndexOf($block, [StringComparison]::Ordinal)
                if ($position -lt 0) { Write-Warning "Generated settings were modified in $ini. Inspect the chunk configuration."; continue }
                $current = $current.Remove($position, $block.Length)
            }
            [IO.File]::WriteAllText($ini, $current, $utf8)
        }
    }
}

function New-UnrealNetChunk {
    param(
        [Parameter(Mandatory)][string] $ProjectRoot,
        [Parameter(Mandatory)][ValidatePattern('^[A-Za-z0-9_]+(?:/[A-Za-z0-9_]+)*$')][string] $Directory,
        [Parameter(Mandatory)][ValidateRange(1, 32767)][int] $ChunkId,
        [Collections.Generic.List[string]] $Added
    )

    $project = (Get-Item -LiteralPath $ProjectRoot).FullName
    $ini = "$project/Config/DefaultGame.ini"
    # Do not append UTF-8 to an INI saved with a different encoding.
    $config = [Text.UTF8Encoding]::new($false, $true).GetString([IO.File]::ReadAllBytes($ini))
    $list = "Intermediate/UnrealNet/Chunks/pakchunk$ChunkId.txt"
    $files = @(Get-ChildItem -LiteralPath "$project/Content/$Directory" -File -Recurse |
        Where-Object Extension -in '.umap','.uasset' | Sort-Object FullName)
    if (!$files.Count) { throw "No cookable packages in /Game/$Directory." }
    $packages = foreach ($file in $files) {
        $path = [IO.Path]::GetRelativePath("$project/Content", $file.FullName).Replace('\','/')
        "/Game/" + $path.Substring(0, $path.Length - $file.Extension.Length)
    }

    # AlwaysCook includes string-only references (e.g. PowerShift sounds).
    # PackageChunkListFiles assigns each cooked package to exactly one chunk.
    $settings = @"
; UnrealNet chunk $ChunkId
[/Script/UnrealEd.ProjectPackagingSettings]
bGenerateChunks=True
+DirectoriesToAlwaysCook=(Path="/Game/$Directory")

[/Script/Engine.AssetManagerSettings]
+PackageChunkListFiles=(ChunkId=$ChunkId,File="$list")
"@
    # A checkout or editor can normalize INI line endings between builds.
    if (!$config.ReplaceLineEndings().Contains($settings.ReplaceLineEndings())) {
        if ($config.Contains("File=`"$list`"")) { throw "Chunk $ChunkId is already configured." }
        $block = "`n$settings`n"
        [IO.File]::AppendAllText($ini, $block)
        if ($null -ne $Added) { $Added.Add($block) }
    }
    [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName("$project/$list")) | Out-Null
    # Always refresh the list. The directory may now contain more or fewer assets.
    [IO.File]::WriteAllLines("$project/$list", [string[]]$packages)
    Write-Host "Assigned $($files.Count) packages in /Game/$Directory to pakchunk$ChunkId."
}

function Export-UnrealNetChunk {
    param(
        [Parameter(Mandatory)][string] $ProjectRoot,
        [Parameter(Mandatory)][ValidateRange(1, 32767)][int] $ChunkId,
        [Parameter(Mandatory)][string] $Destination,
        [string] $Engine = (& "$PSScriptRoot/DefaultEngine.ps1")
    )

    $project = (Get-Item -LiteralPath $ProjectRoot).FullName
    $games = @(Get-ChildItem -LiteralPath $project -File -Filter '*.uproject')
    if ($games.Count -ne 1) { throw 'Expected exactly one .uproject.' }
    $title = $games[0].BaseName
    $archive = [IO.Path]::GetFullPath("$project/out/Package/Windows")
    $output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination)
    if ($output -eq $archive -or $output.StartsWith("$archive\", [StringComparison]::OrdinalIgnoreCase)) {
        throw 'Export chunks outside the shipping archive.'
    }
    $paks = "$archive/$title/Content/Paks"
    $stem = "pakchunk$ChunkId-Windows"
    $files = foreach ($ext in 'pak','utoc','ucas') {
        $file = Get-Item -LiteralPath "$paks/$stem.$ext" -ErrorAction Stop
        if (!$file.Length) { throw "Empty chunk file: $file" }
        if (Test-Path -LiteralPath "$output/$($file.Name)") { throw "Chunk destination already contains $($file.Name)." }
        $file
    }
    if (Get-ChildItem -LiteralPath $paks -Filter "$stem*.ucas" -File | Where-Object BaseName -ne $stem) {
        throw 'Partitioned chunk containers are not supported yet.'
    }

    # Check the real IoStore indexes, not just the requested chunk assignments.
    $wanted = @{}
    foreach ($package in [IO.File]::ReadAllLines("$project/Intermediate/UnrealNet/Chunks/pakchunk$ChunkId.txt")) {
        $wanted[$package] = $false
    }
    if (!$wanted.Count) { throw "Empty package list for $stem." }
    if (!(Test-Path -LiteralPath "$paks/pakchunk0-Windows.utoc" -PathType Leaf)) { throw 'Missing base container.' }
    $pattern = '"(?:\.\./)*' + [regex]::Escape($title) + '/Content/([^"]+)\.(uasset|umap|ubulk|uptnl)" offset:'
    foreach ($index in Get-ChildItem -LiteralPath $paks -File -Filter '*.utoc' | Where-Object BaseName -ne 'global') {
        $entries = & "$Engine/Engine/Binaries/Win64/UnrealPak.exe" $index.FullName -List 2>&1
        if ($LASTEXITCODE -or !($entries -match 'LogIoStore: Display: "\S.*" offset:')) {
            throw "Cannot inspect $($index.Name) with UnrealPak."
        }
        foreach ($entry in $entries) {
            if ($entry -notmatch $pattern) { continue }
            $package = "/Game/$($Matches[1])"
            if (!$wanted.ContainsKey($package)) { continue }
            if ($index.BaseName -ne $stem) { throw "$package also occurs in $($index.Name)." }
            if ($Matches[2] -in 'uasset','umap') { $wanted[$package] = $true }
        }
    }
    $missing = @($wanted.Keys | Where-Object { !$wanted[$_] })
    if ($missing.Count) { throw "$stem is missing cooked packages: $($missing -join ', ')." }

    [IO.Directory]::CreateDirectory($output) | Out-Null
    $moved = @()
    try {
        foreach ($file in $files) {
            Move-Item -LiteralPath $file.FullName -Destination $output -ErrorAction Stop
            $moved += $file.Name
        }
    } catch {
        foreach ($leaf in $moved) { Move-Item -LiteralPath "$output/$leaf" -Destination $paks -ErrorAction Stop }
        throw
    }
    Write-Host "Exported $stem after verifying $($wanted.Count) exclusive packages in the Shipping containers."
}
