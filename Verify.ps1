#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Package = "$PSScriptRoot\out\Package\Windows",
    [switch] $PublishPatch
)

$ErrorActionPreference = 'Stop'
$Package = [IO.Path]::GetFullPath($Package)
$run = "$PSScriptRoot\out\Test-$([guid]::NewGuid().ToString('N').Substring(0, 10))"
$game = "$run\Windows"
$bin = "$game\Orbit\Binaries\Win64"
$exe = "$bin\Orbit-Win64-Shipping.exe"
$managed = "$bin\Managed"
$patch = "$managed\Patch\Orbit.Game.dll"
$publish = "$Package\Orbit\Binaries\Win64\Managed\Patch"
$evidence = "$run\Evidence"
New-Item -ItemType Directory -Path $evidence | Out-Null
Write-Host "Evidence: $evidence"

function Get-OrbitManifest([string] $Windows) {
    $player = "$Windows\Orbit\Binaries\Win64"
    $files = @("$Windows\Orbit.exe", "$player\Orbit-Win64-Shipping.exe")
    foreach ($assembly in 'Host', 'Bindings', 'Game', 'Contracts') {
        $files += "$player\Managed\Orbit.$assembly.dll"
    }
    foreach ($extension in 'pak', 'utoc', 'ucas') {
        $assets = @(Get-ChildItem -LiteralPath "$Windows\Orbit\Content\Paks" -File -Recurse -Filter "*.$extension")
        if (!$assets.Count) { throw "Missing .$extension assets under $Windows" }
        $files += $assets.FullName
    }
    foreach ($path in $files | Sort-Object) {
        $hash = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
        "$hash  $([IO.Path]::GetRelativePath($Windows, $path))"
    }
}

$before = @(Get-OrbitManifest $Package)
$before | Set-Content -LiteralPath "$evidence\before.sha256"
& {
    # Robocopy uses exit codes 0-7 for successful copy operations.
    $PSNativeCommandUseErrorActionPreference = $false
    & robocopy.exe $Package $game /E /XD $publish Saved /NFL /NDL /NJH /NJS /NP /R:1 /W:1
    if ($LASTEXITCODE -ge 8) { throw "Could not copy the Windows package. Robocopy returned $LASTEXITCODE" }
}
if ((Test-Path -LiteralPath "$managed\Patch") -or (Compare-Object $before @(Get-OrbitManifest $game))) {
    throw 'Expected an isolated copy of the original package with V1 only.'
}
Copy-Item -LiteralPath "$managed\Orbit.Game.dll" -Destination "$evidence\V1.dll"
$v1 = (Get-FileHash -LiteralPath "$evidence\V1.dll").Hash

function Wait-OrbitOutput([string] $Path, [int] $TimeoutSeconds = 30) {
    $until = [datetime]::UtcNow.AddSeconds($TimeoutSeconds)
    while ([datetime]::UtcNow -lt $until) {
        if ($process.HasExited) { throw "Game exited ($($process.ExitCode)) while waiting for $Path" }
        if (Test-Path -LiteralPath $Path -PathType Leaf) {
            try {
                $file = [IO.File]::Open($Path, 'Open', 'Read', 'None')
                try {
                    if ($file.Length -gt 0) { return }
                } finally {
                    $file.Dispose()
                }
            } catch [IO.IOException] {
                # UE is still writing the frame.
            }
        }
        Start-Sleep -Milliseconds 70
    }
    throw "Timed out waiting for $Path"
}

function Get-OrbitRuntime {
    $modules = (Get-Process -Id $process.Id).Modules |
        Where-Object { $_.ModuleName -in 'hostfxr.dll', 'coreclr.dll', 'clrjit.dll' } |
        Select-Object ModuleName, FileName, @{ Name = 'Version'; Expression = { $_.FileVersionInfo.ProductVersion } },
            @{ Name = 'Major'; Expression = { $_.FileVersionInfo.ProductMajorPart } }
    $cores = @($modules | Where-Object ModuleName -eq 'coreclr.dll')
    if ($cores.Count -ne 1) { throw "Expected one CoreCLR in PID $($process.Id), found $($cores.Count)" }
    $path = [IO.Path]::GetRelativePath("$bin\DotNet", $cores[0].FileName)
    if ($path -notmatch '^shared\\Microsoft\.NETCore\.App\\11\.0\.\d+\\coreclr\.dll$' -or $cores[0].Major -ne 11) {
        throw "Expected the package-local CoreCLR 11, loaded $($cores[0].FileName) $($cores[0].Version)"
    }
    return $modules
}

function Assert-OrbitActor($Row, [int] $Percent, [int] $Count, [Collections.Generic.List[string]] $Identities) {
    if ($Row.ActorCount -ne '1' -or [int]$Row.ActorId -le 0 -or [int]$Row.ActorSerial -le 0) {
        throw "Step $($Row.Step) expected one live managed target point. Found $($Row.ActorCount), ID $($Row.ActorId), serial $($Row.ActorSerial)."
    }
    $key = "$($Row.ActorId)/$($Row.ActorSerial)"
    if ($Row.Action -in 'Boot', 'Reset') {
        if ($Identities.Contains($key)) { throw "Step $($Row.Step) expected a new actor, found $key again." }
        $Identities.Add($key)
    } elseif ($key -ne $Identities[-1]) {
        throw "Step $($Row.Step) replaced actor $($Identities[-1]) with $key during $($Row.Action)."
    }

    $expected = @{ ActorX = $Percent * 10.0 + 0.125; ActorY = $Count * -2.5; ActorZ = 123.75 }
    foreach ($axis in $expected.Keys) {
        $actual = [double]::Parse($Row.$axis, [Globalization.CultureInfo]::InvariantCulture)
        if (![double]::IsFinite($actual) -or [Math]::Abs($actual - $expected[$axis]) -gt 0.000001) {
            throw "Step $($Row.Step) expected $axis $($expected[$axis]), found $actual on actor $key."
        }
    }
}

$columns = 'Pid', 'PanelId', 'ScanId', 'ResetId', 'SwapId', 'SignalId', 'PercentId', 'CountId', 'Result', 'Signal',
    'ScanEnabled', 'PercentLabel', 'CountLabel', 'Headline', 'Status', 'Sector', 'ScanLabel', 'ResetLabel',
    'ModuleLabel', 'SwapLabel', 'ActorCount', 'ActorId', 'ActorSerial', 'ActorX', 'ActorY', 'ActorZ'
# Each entry specifies the action and the expected module, scan count and percent after it.
$cases = @(
    @('Boot',   1, 0,   0),
    @('Scan',   1, 1,  12),
    @('Scan',   1, 2,  24),
    @('Scan',   1, 3,  36),
    @('Scan',   1, 4,  48),
    @('Scan',   1, 5,  60),
    @('Scan',   1, 6,  72),
    @('Scan',   1, 7,  84),
    @('Scan',   1, 8,  96),
    @('Scan',   1, 9, 100),
    @('Reset',  1, 0,   0),
    @('Scan',   1, 1,  12),
    @('Reject', 1, 1,  12),
    @('Scan',   1, 2,  24),
    @('Swap',   2, 2,  24),
    @('Scan',   2, 3,  49),
    @('Swap',   1, 3,  49),
    @('Scan',   1, 4,  61),
    @('Swap',   2, 4,  61),
    @('Scan',   2, 5,  86),
    @('Swap',   1, 5,  86),
    @('Scan',   1, 6,  98),
    @('Scan',   1, 7, 100),
    @('Reset',  1, 0,   0)
)
$rows = [Collections.Generic.List[object]]::new()
$actorIdentities = [Collections.Generic.List[string]]::new()
$oldProbe = $env:ORBIT_PROBE
try {
    $env:ORBIT_PROBE = $evidence
    $process = Start-Process -FilePath $exe -WorkingDirectory $bin -PassThru -WindowStyle Hidden -ArgumentList @(
        '-windowed', '-ResX=1280', '-ResY=720', '-NoSplash', '-unattended', '-nosound', '-NoScreenMessages')
} finally {
    $env:ORBIT_PROBE = $oldProbe
}

try {
    $started = $process.StartTime.ToUniversalTime()
    for ($step = 0; $step -lt $cases.Count; $step++) {
        $action, $version, $count, $percent = $cases[$step]
        if ($step -eq 12) {
            New-Item -ItemType Directory -Path "$managed\Patch" | Out-Null
            [IO.File]::WriteAllBytes($patch, [byte[]](1, 2, 3, 4, 5))
            $bad = (Get-FileHash -LiteralPath $patch).Hash
        }
        if ($step -eq 14) {
            $compileStart = [datetime]::UtcNow
            if ($process.HasExited -or $compileStart -le $started) { throw 'V1 must be running before building V2.' }
            & "$PSScriptRoot\Build-Patch.ps1" -Destination $managed -Artifacts "$run\NewBuild" |
                Tee-Object -FilePath "$evidence\patch-build.log" | Out-Host
            $compileEnd = [datetime]::UtcNow
            if ($process.HasExited) { throw 'The game exited during V2 compilation.' }
            $v2 = (Get-FileHash -LiteralPath $patch).Hash
            if ($v2 -in $v1, $bad) { throw 'The patch build did not produce a new assembly.' }
            Copy-Item -LiteralPath $patch -Destination "$evidence\V2.dll"
        }
        $stem = Join-Path $evidence $step.ToString('00')
        [IO.File]::WriteAllText("$stem.go", $action)
        Wait-OrbitOutput "$stem.csv" 60
        $row = Get-Content -LiteralPath "$stem.csv" -Raw -Encoding utf8 | ConvertFrom-Csv -Header $columns
        $row | Add-Member -NotePropertyMembers @{ Step = $step; Action = $action; Utc = [datetime]::UtcNow.ToString('O') }
        $rows.Add($row)
        Write-Host "$step  $action  $($row.ModuleLabel)  $($row.PercentLabel)  $($row.CountLabel)  $($row.Status)"
        Wait-OrbitOutput "$stem.png"
        $ids = ($columns[1..7] | ForEach-Object { $row.$_ }) -join ','
        if ($step -eq 0) {
            $identity = $ids
            $modules = @(Get-OrbitRuntime)
            $modules | ConvertTo-Json | Set-Content -LiteralPath "$evidence\runtime.json"
        }
        if ([int]$row.Pid -ne $process.Id -or $ids -ne $identity -or $row.Result -ne '0') {
            throw "Step $step failed. PID $($row.Pid), widgets $ids, result $($row.Result). $($row.Status)"
        }
        Assert-OrbitActor -Row $row -Percent $percent -Count $count -Identities $actorIdentities

        $headline, $swapLabel, $gain = if ($version -eq 1) {
            'Deep space scan', 'Load V2 patch', 12
        } else {
            'Pulsar sweep', 'Restore V1', 25
        }
        if ($percent -eq 100) { $headline = 'Signal acquired' }
        if ($action -eq 'Reject' -and $row.Status -cnotlike 'Patch rejected*') {
            throw "Step $step failed to report a rejected patch. $($row.Status)"
        }
        $enabled = [int]($percent -lt 100)
        $signal = [double]::Parse($row.Signal, [Globalization.CultureInfo]::InvariantCulture)
        if ($row.PercentLabel -ne "$percent%" -or $row.CountLabel -ne $count.ToString('00') -or
            $row.ScanEnabled -ne "$enabled" -or ![double]::IsFinite($signal) -or
            [Math]::Abs($signal * 100 - $percent) -gt 0.001 -or $row.Headline -cne $headline -or
            $row.ModuleLabel -cne "MODULE   /   V$version" -or $row.SwapLabel -cne $swapLabel -or
            ($enabled -and $row.ScanLabel -cne "Scan   +$gain%")) {
            throw "Step $step expected V$version, $percent%, count $count, enabled $enabled. See $stem.csv"
        }
    }
    [IO.File]::WriteAllText("$evidence\24.go", 'Exit')
    if (!$process.WaitForExit(30000) -or $process.ExitCode -ne 0) { throw 'Game did not exit cleanly' }
} finally {
    if (!$process.HasExited) {
        $null = $process.CloseMainWindow()
        if (!$process.WaitForExit(6000)) { $process.Kill() }
    }
    $process.Dispose()
    $rows | Export-Csv -LiteralPath "$evidence\frames.csv"
}

$actorChecks = @(Get-Content -LiteralPath "$evidence\actors.txt")
if (($actorChecks -join ',') -cne 'bindings,expired,reused,reused,reused,reused,native-expired') {
    throw "Missing actor lifetime checks or unexpected actor replacement: $actorChecks"
}
if ((Get-Content -LiteralPath "$evidence\unmounted.txt" -Raw) -cne 'empty') {
    throw 'The actor was not cleared on unmount.'
}
$unloads = @(Import-Csv -LiteralPath "$evidence\unloads.csv" -Header 'Switches', 'Collected')
if ($unloads.Count -ne 4) { throw "Expected four unload probes, found $($unloads.Count)." }
for ($i = 0; $i -lt $unloads.Count; $i++) {
    $expected = $i + 1
    if ($unloads[$i].Switches -ne "$expected" -or $unloads[$i].Collected -ne "$expected") {
        throw "Old context still alive or unexpected switch count at swap $expected. See $evidence\unloads.csv"
    }
}
$after = @(Get-OrbitManifest $game)
$after | Set-Content -LiteralPath "$evidence\after.sha256"
if ((Compare-Object $before $after) -or (Compare-Object $before @(Get-OrbitManifest $Package))) {
    throw 'The executable, original assemblies or cooked assets changed during verification.'
}
if ((Get-FileHash -LiteralPath $patch).Hash -ne $v2) { throw 'V2 changed during verification.' }
if ($PublishPatch) {
    New-Item -ItemType Directory -Path $publish -Force | Out-Null
    $temporary = "$publish\Orbit.Game.$([guid]::NewGuid().ToString('N')).tmp"
    Copy-Item -LiteralPath "$evidence\V2.dll" -Destination $temporary
    if ((Get-FileHash -LiteralPath $temporary).Hash -ne $v2) { throw 'Unexpected publish hash.' }
    [IO.File]::Move($temporary, "$publish\Orbit.Game.dll", $true)
}

[ordered]@{
    Passed = $true
    Executable = $exe
    StartedUtc = $started.ToString('O')
    CompileStartUtc = $compileStart.ToString('O')
    CompileEndUtc = $compileEnd.ToString('O')
    StableFiles = $before.Count
    V1 = $v1
    V2 = $v2
    PublishedPatch = [bool]$PublishPatch
    ActorChecks = $actorChecks
    ActorCleanup = 'empty'
    ActorIdentities = $actorIdentities
    Unloads = $unloads
    Runtime = $modules
    Frames = $rows
} | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath "$evidence\results.json"
& "$PSScriptRoot\Report.ps1" -Evidence $evidence
$evidence | Set-Content -LiteralPath "$PSScriptRoot\out\LastRun.path"
Write-Host "PASS  $($rows.Count) frames, 23 Slate clicks, 4 swaps, 4 contexts collected, $($actorIdentities.Count) actor lifetimes, $($before.Count) files stable. $evidence"
