#requires -Version 7.2
param([Parameter(Mandatory)][string] $Project, [ValidateRange(1,30)][int] $Visits = 2)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = (Get-Item -LiteralPath $Project).FullName
$dist = "$root/out/Package/Windows/PowerShiftManaged"
$bin = "$dist/Binaries/Win64"
$catalog = Get-Content "$bin/Managed/Orbit.Features.json" -Raw | ConvertFrom-Json
$source = "$root/out/Features/$($catalog.BuildId)"
$run = [IO.Directory]::CreateDirectory("$root/out/Tests/$([guid]::NewGuid().ToString('N'))").FullName
$saved = "$run/Saved"
$install = "$saved/Features/$($catalog.BuildId)"
$trace = "$saved/FeatureTest/log.txt"
foreach ($feature in $catalog.Features) {
    foreach ($file in $feature.Files.PSObject.Properties) {
        if (Get-ChildItem -LiteralPath "$root/out/Package/Windows" -File -Recurse -Filter $file.Name) {
            throw "Optional file leaked into base client: $($file.Name)."
        }
    }
}

function Wait-GameEvent([string] $Event, [int] $Count = 1) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    do {
        if ($process.HasExited) { throw "Game exited before $Event, code $($process.ExitCode)." }
        if ([IO.File]::Exists($trace)) {
            try {
                # The game may still be appending the last line.
                $stream = [IO.File]::Open($trace, 'Open', 'Read', 'ReadWrite')
                try { $lines = [IO.StreamReader]::new($stream).ReadToEnd() -split '\r?\n' }
                finally { $stream.Dispose() }
            } catch [IO.IOException] {
                Start-Sleep -Milliseconds 50
                continue
            }
            if ($lines -match ' error |ShiftPlayer') { throw "Unexpected lobby state: $lines" }
            if (@($lines -match "^$($process.Id) $Event").Count -ge $Count) { return }
        }
        Start-Sleep -Milliseconds 120
    } while ($watch.Elapsed.TotalSeconds -lt 35)
    throw "No $Event in $trace."
}

function Request-GameFeature([string] $Id) {
    [IO.File]::WriteAllText("$trace.tmp",$Id)
    [IO.File]::Move("$trace.tmp","$saved/FeatureTest/request.txt")
}

$info = [Diagnostics.ProcessStartInfo]::new("$bin/PowerShiftManaged-Win64-Shipping.exe")
$info.WorkingDirectory = $bin
$info.UseShellExecute = $false
$info.WindowStyle = 'Hidden'
foreach ($arg in '-windowed','-ResX=1440','-ResY=810','-ForceRes','-RenderOffscreen','-unattended','-NoSplash','-NoVSync','-FeatureTest','-ShiftTest',"-UserDir=$run/") {
    $info.ArgumentList.Add($arg)
}
$process = [Diagnostics.Process]::Start($info)
Write-Host "PID $($process.Id) $run"
try {
    Wait-GameEvent 'lobby /Engine/Maps/Entry'
    Request-GameFeature PowerShift
    Wait-GameEvent 'rejected PowerShift'
    [IO.Directory]::CreateDirectory($install) | Out-Null
    Copy-Item -LiteralPath "$source/Practice" -Destination $install -Recurse
    for ($i = 1; $i -le $Visits; ++$i) {
        Request-GameFeature Practice
        Wait-GameEvent "practice /Engine/Maps/Templates/Template_Default visit=$i$"
        Wait-GameEvent "lobby /Engine/Maps/Entry .*practice=$i powershift=0"
    }
    Copy-Item -LiteralPath "$source/PowerShift" -Destination $install -Recurse
    foreach ($file in 'PowerShift.Rules.dll','pakchunk1-Windows.ucas') {
        $path = "$install/PowerShift/$file"
        [IO.File]::WriteAllText($path, 'truncated')
        Request-GameFeature PowerShift
        Wait-GameEvent "rejected PowerShift Package hash mismatch for PowerShift/$file"
        Copy-Item -LiteralPath "$source/PowerShift/$file" -Destination $path -Force
    }
    Request-GameFeature PowerShift
    Wait-GameEvent "powershift /Game/PowerShift/Calibration visit=1 practice=$Visits"
    Wait-GameEvent "lobby /Engine/Maps/Entry .*practice=$Visits powershift=1"
    Request-GameFeature PowerShift
    Wait-GameEvent "powershift /Game/PowerShift/Calibration visit=2 practice=$Visits"
    if (!$process.WaitForExit(140000)) { throw 'PowerShift walkthrough timed out.' }
    $result = Get-Content "$saved/ShiftTest/Result.txt" -Raw
    if ($process.ExitCode -ne 0 -or $result -notlike 'PASS step=44*sounds=8*') { throw "Failed walkthrough: $result" }
    Write-Host $result
} finally {
    if (Test-Path -LiteralPath $trace) { Get-Content -LiteralPath $trace }
    if (!$process.HasExited -and (!$process.CloseMainWindow() -or !$process.WaitForExit(5000))) { $process.Kill() }
    $process.Dispose()
}
