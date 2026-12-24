#requires -Version 7.2
[CmdletBinding()]
param(
    [ValidateSet('Native','Managed','Both')][string]$Edition = 'Both',
    [string]$Project,
    [switch]$HotReload,
    [switch]$NoScreenshots,
    [string]$Engine = (Join-Path $HOME 'Epic Games/UE_5.9')
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path "$PSScriptRoot/../..").Path
if ($Project) {
    $Project = (Resolve-Path -LiteralPath $Project).Path
    $name = Split-Path -Leaf $Project
    if ($name -cnotin 'PowerShiftManaged','PowerShiftNative' -or ![IO.File]::Exists("$Project/$name.uproject") -or
        ($Edition -ne 'Both' -and "PowerShift$Edition" -ne $name)) {
        throw 'Expected the matching PowerShiftManaged or PowerShiftNative project directory.'
    }
    $Edition = $name.Substring('PowerShift'.Length)
}
foreach ($suffix in @('Native','Managed')) {
    if ($Edition -notin @($suffix,'Both')) { continue }
    $name = "PowerShift$suffix"
    $game = if ($Project) { $Project } else { "$repo/Samples/$name" }
    $dist = "$game/out/Package/Windows/$name"
    $exe = "$dist/Binaries/Win64/$name-Win64-Shipping.exe"
    $reload = $suffix -eq 'Managed' -and $HotReload
    $locations = @("$env:LOCALAPPDATA/$name/Saved/ShiftTest","$dist/Saved/ShiftTest")
    if (!(Test-Path -LiteralPath $exe)) { throw "Build $name before running this test." }
    if (Get-Process -Name "$name-Win64-Shipping" -ErrorAction SilentlyContinue) { throw "$name is already running." }
    $argsGame = '-windowed -ResX=1440 -ResY=810 -ForceRes -RenderOffscreen -nosound -unattended -NoSplash -NoVSync -ShiftTest'
    if ($Project) {
        # Never overwrite the regular player's saves or earlier test reports.
        $user = [IO.Directory]::CreateDirectory("$game/out/Play-$([guid]::NewGuid().ToString('N'))").FullName
        $argsGame += ' -UserDir="' + $user + '"'
        $locations = @("$user/Saved/ShiftTest")
    }
    if ($NoScreenshots) { $argsGame += ' -NoShiftShots' }
    if ($reload) { $argsGame += ' -ShiftReloadTest' }
    $info = [Diagnostics.ProcessStartInfo]::new($exe, $argsGame)
    $info.UseShellExecute = $false
    $info.WindowStyle = 'Hidden'
    $info.WorkingDirectory = Split-Path -Parent $exe
    if ($reload) { $info.Environment['UNREALNET_HOTFIX'] = '1' }
    $start = [datetime]::UtcNow
    $process = [Diagnostics.Process]::Start($info)
    Write-Host "Running $name (PID $($process.Id))."
    $sent = $false
    try {
        while (!$process.WaitForExit(250)) {
            if (([datetime]::UtcNow-$start).TotalSeconds -gt 200) { throw "$name timed out." }
            if (!$reload -or $sent) { continue }
            foreach ($dir in $locations) {
                $marker = Get-Item -LiteralPath "$dir/Seated.txt" -ErrorAction SilentlyContinue
                if (!$marker -or $marker.LastWriteTimeUtc -lt $start) { continue }
                if ((Get-Content $marker.FullName -Raw).Trim() -ne [string]$process.Id) { continue }
                Write-Host "Box is on the pressure pad. Testing V1 -> V2 -> V1."
                try {
                    & "$repo/unreal-net.ps1" hotfix $game -Engine $Engine
                    & "$repo/unreal-net.ps1" hotfix $game -Engine $Engine -Restore
                    $sent = $true
                } finally {
                    Set-Content -LiteralPath "$dir/Resume.txt" -Encoding ascii -Value $process.Id
                }
                break
            }
        }
        $result = $locations | ForEach-Object { Get-Item -LiteralPath "$_/Result.txt" -ErrorAction SilentlyContinue } |
            Where-Object LastWriteTimeUtc -ge $start | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1
        if (!$result) { throw "No result was written by $name. Process exit $($process.ExitCode)." }
        $report = Get-Content $result.FullName -Raw
        Write-Host $result.FullName
        Write-Host $report
        if ($report -notlike 'PASS step=44*' -or $process.ExitCode -ne 0 -or ($reload -and !$sent)) {
            throw "$name failed its walkthrough."
        }
    } finally {
        if (!$process.HasExited -and !$process.WaitForExit(5000)) {
            if (!$process.CloseMainWindow() -or !$process.WaitForExit(6000)) { $process.Kill() }
        }
        $process.Dispose()
    }
}
