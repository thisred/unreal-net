#requires -Version 7.2
param([Parameter(Mandatory)][string] $Project, [ValidateRange(1,30)][int] $Visits = 2, [switch] $Download)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = (Get-Item -LiteralPath $Project).FullName
$dist = "$root/out/Package/Windows/PowerShiftManaged"
$bin = "$dist/Binaries/Win64"
$catalog = Get-Content "$bin/Managed/Orbit.Features.json" -Raw | ConvertFrom-Json
$source = "$root/out/Features/$($catalog.BuildId)"
$runId = [guid]::NewGuid().ToString('N')
$run = [IO.Directory]::CreateDirectory("$root/out/Tests/$runId").FullName
$saved = "$run/Saved"
$install = "$saved/Features/$($catalog.BuildId)"
$trace = "$saved/FeatureTest/log.txt"
$http = @{ Listener = $null; Held = $null; Feature = ''; Mode = ''; Range = 0L; Resumed = $false }
$routes = @{}
if ($catalog.BuildId -cnotmatch '^[a-f0-9]{32}$') { throw 'Expected a packaged gameplay build ID.' }
foreach ($feature in $catalog.Features) {
    foreach ($file in $feature.Files.PSObject.Properties) {
        if (Get-ChildItem -LiteralPath "$root/out/Package/Windows" -File -Recurse -Filter $file.Name) {
            throw "Optional file leaked into base client: $($file.Name)."
        }
        if ($Download) {
            if ($feature.Id -cnotmatch '^[A-Za-z0-9_-]+$' -or $file.Name -cnotmatch '^[A-Za-z0-9_-][A-Za-z0-9_.-]*$') {
                throw 'Invalid gameplay route in the packaged catalog.'
            }
            $routes["/$($catalog.BuildId)/$($feature.Id)/$($file.Name)"] = "$source/$($feature.Id)/$($file.Name)"
        }
    }
}

function Send-FeatureResponse {
    # Only serve files listed in this build's embedded catalog, never arbitrary filesystem paths.
    $peer = $http.Listener.AcceptTcpClient()
    try {
        $peer.ReceiveTimeout = 3000
        $peer.SendTimeout = 10000
        $stream = $peer.GetStream()
        $reader = [IO.StreamReader]::new($stream, [Text.Encoding]::ASCII, $false, 1024, $true)
        try {
            $line = $reader.ReadLine()
            if ($line -cnotmatch '^GET (/[^ ]+) HTTP/1\.[01]$') { throw "Unexpected request $line." }
            $route = $Matches[1]
            $offset = 0L
            for ($n = 0; $n -lt 64; $n++) {
                $line = $reader.ReadLine()
                if ($null -eq $line) { throw 'Truncated HTTP headers.' }
                if (!$line.Length) { break }
                if ($line -match '^Range:') {
                    if ($offset -or $line -notmatch '^Range:\s*bytes=([1-9][0-9]*)-$') { throw "Unexpected range $line." }
                    $offset = [long]$Matches[1]
                }
            }
        } finally { $reader.Dispose() }
        if ($n -eq 64 -or $route -cnotin $routes.Keys -or !$http.Feature -or
            !$route.StartsWith("/$($catalog.BuildId)/$($http.Feature)/", [StringComparison]::Ordinal) -or
            !$http.Requests.Add($route)) { throw "Unexpected or duplicate download $route." }
        $path = $routes[$route]
        $chunk = $route.EndsWith('.ucas', [StringComparison]::Ordinal)
        $expected = if ($chunk -and $http.Mode -eq 'resume') { $http.Range } else { 0L }
        if ($offset -ne $expected) { throw "Expected offset $expected for $route, got $offset." }
        $file = [IO.File]::OpenRead($path)
        try {
            $size = $file.Length
            $headers = @('HTTP/1.1 200 OK')
            if ($offset) {
                if ($offset -ge $size) { throw "Invalid saved prefix for $route." }
                $headers = @('HTTP/1.1 206 Partial Content', "Content-Range: bytes $offset-$($size - 1)/$size")
                $file.Position = $offset
                $http.Resumed = $true
            }
            $bad = [Text.Encoding]::ASCII.GetBytes('wrong gameplay build')
            $length = if ($http.Mode -eq 'damage') { $bad.Length } else { $size - $offset }
            $headers += @("Content-Length: $length", 'Content-Type: application/octet-stream',
                'Accept-Ranges: bytes', 'Connection: close', '', '')
            $bytes = [Text.Encoding]::ASCII.GetBytes(($headers -join ([char]13 + [string][char]10)))
            $stream.Write($bytes, 0, $bytes.Length)
            if ($http.Mode -eq 'damage') {
                $stream.Write($bad, 0, $bad.Length)
            } elseif ($chunk -and $http.Mode -eq 'pause') {
                # Keep the socket open. Only the C# cancellation token may interrupt this transfer.
                $prefix = [byte[]]::new([int][Math]::Min(65536L, [long]($size / 2)))
                $count = $file.Read($prefix, 0, $prefix.Length)
                if ($count -le 0 -or $count -ge $size) { throw "No partial chunk available at $route." }
                $stream.Write($prefix, 0, $count)
                $stream.Flush()
                $http.Held = $peer
            } else {
                $file.CopyTo($stream)
            }
        } finally { $file.Dispose() }
    } finally {
        if ($http.Held -ne $peer) { $peer.Dispose() }
    }
}

function Wait-GameEvent([string] $Event, [int] $Count = 1) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    do {
        if ($process.HasExited) { throw "Game exited before $Event, code $($process.ExitCode)." }
        if ($Download -and $http.Listener.Pending()) { Send-FeatureResponse }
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

function Invoke-FeatureDownload([string] $Id, [string] $Mode, [int] $Visit = 1) {
    $http.Feature = $Id
    $http.Mode = $Mode
    $http.Requests = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    $package = $catalog.Features | Where-Object Id -CEQ $Id
    $files = @($package.Files.PSObject.Properties)
    try {
        if ($Mode -eq 'pause') {
            Request-GameFeature "pause $Id"
            Wait-GameEvent "background $Id$"
            Wait-GameEvent "paused $Id$"
            $part = Get-Item -LiteralPath "$install/.$Id.partial/pakchunk1-Windows.ucas"
            $http.Range = $part.Length
            if (!$http.Held -or !$http.Range -or (Test-Path -LiteralPath "$install/$Id")) {
                throw 'Cancellation did not leave an unpublished prefix.'
            }
            return
        }
        Request-GameFeature "fetch $Id"
        if ($Mode -eq 'damage') {
            Wait-GameEvent "damaged $Id$"
            if ($http.Requests.Count -ne 1 -or (Test-Path -LiteralPath "$install/$Id")) {
                throw 'A mismatched gameplay package was published.'
            }
            return
        }
        Wait-GameEvent "installed $Id files=$($files.Count)$" $Visit
        if (($Mode -eq 'resume' -and !$http.Resumed) -or ($Mode -eq 'fresh' -and !$http.Requests.Count) -or
            ($Mode -eq 'cached' -and $http.Requests.Count) -or (Test-Path -LiteralPath "$install/.$Id.partial")) {
            throw "Unexpected $Mode download behavior for $Id."
        }
        foreach ($file in $files) {
            if ((Get-FileHash -LiteralPath "$install/$Id/$($file.Name)" -Algorithm SHA256).Hash -ne $file.Value) {
                throw "The published package differs from its catalog for $($file.Name)."
            }
        }
    } finally {
        if ($http.Held) { $http.Held.Dispose(); $http.Held = $null }
        $http.Feature = ''
    }
}

$info = [Diagnostics.ProcessStartInfo]::new("$bin/PowerShiftManaged-Win64-Shipping.exe")
$info.WorkingDirectory = $bin
$info.UseShellExecute = $false
$info.WindowStyle = 'Hidden'
foreach ($arg in '-windowed','-ResX=1440','-ResY=810','-ForceRes','-RenderOffscreen','-unattended','-NoSplash','-NoVSync','-FeatureTest','-ShiftTest',"-UserDir=$run/") {
    $info.ArgumentList.Add($arg)
}
$process = $null
try {
    if ($Download) {
        $http.Listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
        $http.Listener.Start()
        $info.Environment['UNREALNET_FEATURE_URL'] = "http://127.0.0.1:$($http.Listener.LocalEndpoint.Port)/"
        $info.Environment['NO_PROXY'] = '127.0.0.1,localhost'
        $info.ArgumentList.Add('-MULTIHOME=127.0.0.1')
    }
    $process = [Diagnostics.Process]::Start($info)
    Write-Host "PID $($process.Id) $run"
    Wait-GameEvent 'lobby /Engine/Maps/Entry'
    Request-GameFeature PowerShift
    Wait-GameEvent 'rejected PowerShift'
    [IO.Directory]::CreateDirectory($install) | Out-Null
    if ($Download) {
        Invoke-FeatureDownload Practice damage
        Request-GameFeature Practice
        Wait-GameEvent 'rejected Practice'
        Invoke-FeatureDownload Practice fresh
    } else {
        Copy-Item -LiteralPath "$source/Practice" -Destination $install -Recurse
    }
    for ($i = 1; $i -le $Visits; ++$i) {
        Request-GameFeature Practice
        Wait-GameEvent "practice /Engine/Maps/Templates/Template_Default visit=$i$"
        Wait-GameEvent "lobby /Engine/Maps/Entry .*practice=$i powershift=0"
    }
    if ($Download) {
        Invoke-FeatureDownload PowerShift pause
        Request-GameFeature PowerShift
        Wait-GameEvent 'rejected PowerShift' 2
        Invoke-FeatureDownload PowerShift resume
    } else {
        Copy-Item -LiteralPath "$source/PowerShift" -Destination $install -Recurse
        foreach ($file in 'PowerShift.Rules.dll','pakchunk1-Windows.ucas') {
            $path = "$install/PowerShift/$file"
            [IO.File]::WriteAllText($path, 'truncated')
            Request-GameFeature PowerShift
            Wait-GameEvent "rejected PowerShift Package hash mismatch for PowerShift/$file"
            Copy-Item -LiteralPath "$source/PowerShift/$file" -Destination $path -Force
        }
    }
    Request-GameFeature PowerShift
    Wait-GameEvent "powershift /Game/PowerShift/Calibration visit=1 practice=$Visits"
    Wait-GameEvent "lobby /Engine/Maps/Entry .*practice=$Visits powershift=1"
    if ($Download) { Invoke-FeatureDownload PowerShift cached 2 }
    Request-GameFeature PowerShift
    Wait-GameEvent "powershift /Game/PowerShift/Calibration visit=2 practice=$Visits"
    if (!$process.WaitForExit(140000)) { throw 'PowerShift walkthrough timed out.' }
    $result = Get-Content "$saved/ShiftTest/Result.txt" -Raw
    if ($process.ExitCode -ne 0 -or $result -notlike 'PASS step=44*sounds=8*') { throw "Failed walkthrough: $result" }
    Write-Host $result
} finally {
    if ($http.Listener) { $http.Listener.Stop() }
    if (Test-Path -LiteralPath $trace) { Get-Content -LiteralPath $trace }
    if ($process) {
        try {
            if (!$process.HasExited -and (!$process.CloseMainWindow() -or !$process.WaitForExit(5000))) {
                $process.Kill()
                [void]$process.WaitForExit(10000)
            }
        } finally { $process.Dispose() }
    }
}
$folder = Get-Item -LiteralPath $run
if ($folder.FullName -ne [IO.Path]::GetFullPath("$root/out/Tests/$runId") -or $folder.LinkType) {
    throw "Unexpected test directory $run."
}
Remove-Item -LiteralPath $folder.FullName -Recurse -Force
