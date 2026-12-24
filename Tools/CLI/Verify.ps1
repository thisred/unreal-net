$trace = "$bin/Beacon.csv"
$columns = 'ProcessId','Phase','Version','Actor','Class','StartFrame','EndFrame','BeforeX','AfterX','DistanceMoved'
function Read-BeaconTrace([int] $Count) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.Elapsed.TotalSeconds -lt 20) {
        if ($game.HasExited) { throw "Game exited with code $($game.ExitCode)." }
        if ([IO.File]::Exists($trace)) {
            # Beacon appends a complete row on the game thread. Wait for its handle to close
            # within the existing deadline instead of accepting a partially written row.
            try {
                $rows = [IO.File]::ReadAllLines($trace)
            } catch [IO.IOException] {
                # Win32 sharing and lock violations only. Report other I/O errors immediately.
                if ($_.Exception.GetBaseException().HResult -notin 0x80070020, 0x80070021) { throw }
                Start-Sleep -Milliseconds 100
                continue
            }
            $lines = @($rows | Select-Object -Skip $priorLines)
            if ($lines -match '^Error,') { throw ($lines -join [Environment]::NewLine) }
            if ($lines.Count -gt $Count) { throw 'Unexpected duplicate Beacon callbacks.' }
            if ($lines.Count -eq $Count) { return $lines | ConvertFrom-Csv -Header $columns }
        }
        Start-Sleep -Milliseconds 100
    }
    throw "Missing Beacon row $Count. This test expects the unmodified init sample. Inspect $trace."
}

$priorLines = if ([IO.File]::Exists($trace)) { [IO.File]::ReadAllLines($trace).Length } else { 0 }
$game = Start-UnrealNetGame -VerifyUnload
try {
    $null = Read-BeaconTrace 1
    Update-UnrealNetGame -VerifyPid $game.Id
    $null = Read-BeaconTrace 2
    Update-UnrealNetGame -VerifyPid $game.Id -UseOriginal
    $rows = @(Read-BeaconTrace 3)
    $expected = 'BeginPlay,1,100,110,10','OnReload,2,110,135,35','OnReload,1,135,145,45'
    $lastFrame = 0
    for ($i = 0; $i -lt 3; $i++) {
        $row = $rows[$i]
        $actual = $row.Phase,$row.Version,$row.BeforeX,$row.AfterX,$row.DistanceMoved
        if ($row.ProcessId -ne [string]$game.Id -or $row.Actor -cnotmatch '^[0-9A-F]{16}$' -or
            $row.Actor -eq '0000000000000000' -or $row.Actor -cne $rows[0].Actor -or
            $row.Class -cne "/Script/OrbitBridge.$($name)Beacon" -or
            [long]$row.EndFrame -le [long]$row.StartFrame -or [long]$row.StartFrame -lt $lastFrame -or
            ($actual -join ',') -cne $expected[$i]) {
            throw "Unexpected Beacon step $i. $($row | ConvertTo-Json -Compress)"
        }
        $lastFrame = [long]$row.EndFrame
    }
    Assert-UnrealNetPackage
    $game.Refresh()
    $runtime = @($game.Modules | Where-Object ModuleName -EQ 'coreclr.dll')
    $prefix = [IO.Path]::GetFullPath("$bin/DotNet/shared/Microsoft.NETCore.App/11.0.")
    if ($runtime.Count -ne 1 -or !$runtime[0].FileName.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)) {
        throw 'Expected the packaged .NET 11 CoreCLR.'
    }
    $report = "$root/out/Verify.json"
    [ordered]@{
        Project = $name
        Runtime = $runtime[0].FileName
        PlayerSHA256 = (Get-FileHash -LiteralPath $player).Hash
        OriginalGameSHA256 = (Get-FileHash -LiteralPath "$managed/Orbit.Game.dll").Hash
        UnloadedContexts = 2
        Steps = $rows
    } | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $report -Encoding utf8NoBOM
    $rows | Format-Table ProcessId,Phase,Version,Actor,StartFrame,EndFrame,BeforeX,AfterX,DistanceMoved -AutoSize | Out-Host
    Write-Host "PASS: V1 -> V2 -> V1, same UE actor and process, two contexts unloaded. $report"
} finally {
    Stop-UnrealNetGame $game
    $game.Dispose()
}
