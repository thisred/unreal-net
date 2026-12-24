#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Project,
    [Parameter(Mandatory)] [string] $Player,
    [Parameter(Mandatory)] [string] $Managed,
    [Parameter(Mandatory)] [string] $UpdatedGame,
    [Parameter(Mandatory)] [string] $ThirdGame,
    [ValidateRange(10,600)] [int] $TimeoutSeconds = 90
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$game = (Get-Item -LiteralPath $Project).FullName
$bin = [IO.Path]::GetFullPath("$game/out/Package/Windows/PowerShiftManaged/Binaries/Win64")
$exe = (Get-Item -LiteralPath $Player).FullName
$managedRoot = (Get-Item -LiteralPath $Managed).FullName
$base = "$managedRoot/Orbit.Game.dll"
$update2 = (Get-Item -LiteralPath $UpdatedGame).FullName
$update4 = (Get-Item -LiteralPath $ThirdGame).FullName
$publish = (Get-Item -LiteralPath "$PSScriptRoot/../Updates/Publish-GameUpdate.ps1").FullName
if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists("$game/PowerShiftManaged.uproject") -or
    $exe -ne [IO.Path]::GetFullPath("$bin/PowerShiftManaged-Win64-Shipping.exe") -or
    $managedRoot -ne [IO.Path]::GetFullPath("$bin/Managed") -or ![IO.File]::Exists($base)) {
    throw 'Use the actual Win64 Shipping executable and its sibling Managed directory from an isolated PowerShiftManaged project under out/.'
}
foreach ($target in $exe, $managedRoot) {
    for ($item = Get-Item -LiteralPath $target; $item; $item = Get-Item -LiteralPath ([IO.Path]::GetDirectoryName($item.FullName))) {
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Refusing a redirected package path $item." }
        if ($item.FullName -eq $game) { break }
    }
}
$config = "$managedRoot/Orbit.Update.json"
if (Test-Path -LiteralPath $config) { throw "Refusing to replace existing $config." }
$inputs = @($exe, $base, $update2, $update4)
$before = (Get-FileHash -LiteralPath $inputs -Algorithm SHA256).Hash
if (@($before | Sort-Object -Unique).Count -ne 4) { throw 'Expected different compatible game images for revisions 1, 2 and 4.' }

$label = "ShiftStartup-$([guid]::NewGuid().ToString('N'))"
$run = [IO.Path]::GetFullPath("$game/out/$label")
if (Test-Path -LiteralPath $run) { throw "Test path already exists at $run." }
$userDir = [IO.Directory]::CreateDirectory("$run/User").FullName
$web = "$run/Web"
$key = "$run/signing-key.pem"
$owner = @{ ConfigHash = $null; BuildId = $null; Cache = $null; Marker = $null }
$listener = $null
$passed = $false

function Publish-StartupVersion([int] $Version, [string] $Image) {
    $publishArgs = @{
        Managed = $managedRoot
        Output = $web
        Game = $Image
        PrivateKey = $key
        Version = $Version
        ManifestUrl = $url
    }
    if ($Version -eq 2) {
        if (Test-Path -LiteralPath $config) { throw "The test configuration path is no longer empty." }
        $publishArgs.GenerateKey = $true
    }
    try {
        & $publish @publishArgs | Out-Host
    } finally {
        # Publication can fail after writing the initial config but before replacing the web manifest.
        if ($Version -eq 2 -and [IO.File]::Exists($config) -and !(Get-Item -LiteralPath $config).LinkType) {
            $contents = [IO.File]::ReadAllBytes($config)
            $initial = [Text.Encoding]::UTF8.GetString($contents) | ConvertFrom-Json
            if ($initial.ManifestUrl -ceq $url -and $initial.BuildId -cmatch '^[a-f0-9]{32}$') {
                $owner.ConfigHash = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($contents))
                $owner.BuildId = $initial.BuildId
            }
        }
    }
    $digest = (Get-FileHash -LiteralPath $config -Algorithm SHA256).Hash
    if ($digest -cne $owner.ConfigHash) { throw "Release $Version changed the installed client configuration." }
    if ((Get-FileHash -LiteralPath "$web/$Version/Orbit.Game.dll").Hash -cne (Get-FileHash -LiteralPath $Image).Hash) {
        throw "The publisher did not stage the expected DLL for release $Version."
    }
}

function Send-StartupResponse([hashtable] $Routes) {
    # A small, synchronous server with an explicit route list. Never serve the signing key or a filesystem path.
    $client = $listener.AcceptTcpClient()
    try {
        $client.ReceiveTimeout = 3000
        $client.SendTimeout = 5000
        $stream = $client.GetStream()
        $reader = [IO.StreamReader]::new($stream, [Text.Encoding]::ASCII, $false, 1024, $true)
        try {
            $request = $reader.ReadLine()
            if ($request -cnotmatch '^GET (/[^ ]*) HTTP/1\.[01]$') { throw "Unexpected HTTP request $request." }
            $route = $Matches[1]
            for ($n = 0; $n -lt 64; $n++) {
                $line = $reader.ReadLine()
                if ($null -eq $line) { throw 'Truncated HTTP headers.' }
                if (!$line.Length) { break }
            }
            if ($n -eq 64 -or $route -cnotin $Routes.Keys) { throw "Unexpected startup download $route." }
            [byte[]] $body = $Routes[$route]
            $mime = if ($route -ceq '/manifest.json') { 'application/json' } else { 'application/octet-stream' }
            $crlf = [char]13 + [string][char]10
            $header = @('HTTP/1.1 200 OK', "Content-Type: $mime", "Content-Length: $($body.Length)",
                'Cache-Control: no-store', 'Connection: close', '', '') -join $crlf
            $bytes = [Text.Encoding]::ASCII.GetBytes($header)
            $stream.Write($bytes, 0, $bytes.Length)
            $stream.Write($body, 0, $body.Length)
            $stream.Flush()
            # Let the client send FIN first so the test can stop the listener for the offline launch and rebind.
            [void]$client.Client.Poll(500000, [Net.Sockets.SelectMode]::SelectRead)
            return $route
        } finally { $reader.Dispose() }
    } finally { $client.Dispose() }
}

function Invoke-StartupLaunch([string] $Case, [int] $Revision, [int] $Highest, [int] $Confirmed, [int] $Previous,
    [hashtable] $Routes = @{}) {
    if ($owner.Marker) { Remove-Item -LiteralPath $owner.Marker }
    $start = [Diagnostics.ProcessStartInfo]::new($exe)
    $start.WorkingDirectory = $bin
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.WindowStyle = 'Hidden'
    $start.Environment['NO_PROXY'] = '127.0.0.1,localhost'
    foreach ($arg in '-ShiftStartupProbe', '-unattended', '-NullRHI', '-NoSound', '-NoSplash', '-NoSteam',
        '-NoEOS', '-DisablePlugins=UdpMessaging,TcpMessaging', '-MULTIHOME=127.0.0.1', "-UserDir=$userDir/",
        "-abslog=$run/$Case.log") {
        $start.ArgumentList.Add($arg)
    }
    $requests = @()
    $timer = [Diagnostics.Stopwatch]::StartNew()
    $process = [Diagnostics.Process]::Start($start)
    try {
        while (!$process.HasExited) {
            if ($timer.Elapsed.TotalSeconds -gt $TimeoutSeconds) { throw "Timed out at $Case. Inspect $run." }
            if ($listener -and $listener.Pending()) { $requests += Send-StartupResponse $Routes }
            else { Start-Sleep -Milliseconds 25 }
        }
        if ($process.ExitCode) { throw "Game failed at $Case with exit code $($process.ExitCode). Inspect $run." }
    } finally {
        try {
            if (!$process.HasExited) {
                $process.Kill()
                if (!$process.WaitForExit(10000)) { throw "The test player did not exit at $Case." }
            }
        } finally { $process.Dispose() }
    }
    if ($requests.Count -ne $Routes.Count -or ($requests.Count -and
        (Compare-Object -ReferenceObject @($Routes.Keys) -DifferenceObject $requests -CaseSensitive))) {
        throw "$Case requested unexpected update files ($($requests -join ', '))."
    }
    $markers = @(Get-ChildItem -LiteralPath $userDir -File -Recurse -Filter 'ShiftStartup.txt')
    if ($markers.Count -ne 1 -or $markers[0].LinkType -or
        [IO.File]::ReadAllText($markers[0].FullName).Trim() -cne "$Revision") {
        throw "$Case did not run game revision $Revision. Inspect $userDir."
    }
    $owner.Marker = $markers[0].FullName
    if ($Highest) {
        $states = @(Get-ChildItem -LiteralPath "$($markers[0].DirectoryName)/Updates" -Recurse -File -Filter 'state.json')
        if ($states.Count -ne 1 -or $states[0].LinkType -or $states[0].Directory.Name -cne $owner.BuildId -or
            ($owner.Cache -and $owner.Cache -ne $states[0].DirectoryName)) {
            throw "$Case did not preserve the private update cache."
        }
        $owner.Cache = $states[0].DirectoryName
        $state = [IO.File]::ReadAllText($states[0].FullName) | ConvertFrom-Json
        if ($state.Highest -ne $Highest -or $state.Confirmed -ne $Confirmed -or $state.Previous -ne $Previous) {
            throw "$Case reported unexpected update state $($state | ConvertTo-Json -Compress)."
        }
    }
    Write-Host "PASS $Case ran revision $Revision with $($requests.Count) HTTP request(s)."
}

try {
    Invoke-StartupLaunch 'Base' 1 0 0 0
    $listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
    $listener.Start()
    $port = $listener.LocalEndpoint.Port
    $url = "http://127.0.0.1:$port/manifest.json"
    Publish-StartupVersion 2 $update2
    $v2 = [IO.File]::ReadAllBytes("$web/manifest.json")
    Invoke-StartupLaunch 'Install2' 2 2 2 0 @{
        '/manifest.json' = $v2
        '/2/Orbit.Game.dll' = [IO.File]::ReadAllBytes("$web/2/Orbit.Game.dll")
    }
    $cache2 = "$($owner.Cache)/2/Orbit.Game.dll"
    if ((Get-FileHash -LiteralPath $cache2).Hash -cne $before[2]) { throw 'Unexpected cached release 2.' }

    $listener.Stop()
    $listener = $null
    Invoke-StartupLaunch 'Offline2' 2 2 2 0
    $listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, $port)
    $listener.Start()

    # This known-compatible base image is revision 1, deliberately inconsistent with release 3.
    $wrongVersion = [IO.Directory]::CreateDirectory("$run/WrongVersion").FullName + '/Orbit.Game.dll'
    [IO.File]::Copy($base, $wrongVersion)
    Publish-StartupVersion 3 $wrongVersion
    $v3 = [IO.File]::ReadAllBytes("$web/manifest.json")
    $envelope = [IO.File]::ReadAllText("$web/manifest.json") | ConvertFrom-Json
    $signature = [Convert]::FromBase64String($envelope.Signature)
    $signature[0] = $signature[0] -bxor 1
    $envelope.Signature = [Convert]::ToBase64String($signature)
    $invalid = [Text.Encoding]::UTF8.GetBytes(($envelope | ConvertTo-Json -Compress))
    Invoke-StartupLaunch 'InvalidSignature3' 2 2 2 0 @{ '/manifest.json' = $invalid }
    $image = [IO.File]::ReadAllBytes("$web/3/Orbit.Game.dll")
    $damaged = $image.Clone()
    $damaged[-1] = $damaged[-1] -bxor 1
    Invoke-StartupLaunch 'DamagedDownload3' 2 2 2 0 @{ '/manifest.json' = $v3; '/3/Orbit.Game.dll' = $damaged }
    Invoke-StartupLaunch 'WrongRevision3' 2 3 2 0 @{ '/manifest.json' = $v3; '/3/Orbit.Game.dll' = $image }

    Publish-StartupVersion 4 $update4
    Invoke-StartupLaunch 'Install4' 4 4 4 2 @{
        '/manifest.json' = [IO.File]::ReadAllBytes("$web/manifest.json")
        '/4/Orbit.Game.dll' = [IO.File]::ReadAllBytes("$web/4/Orbit.Game.dll")
    }
    Invoke-StartupLaunch 'OlderManifest2' 4 4 4 2 @{ '/manifest.json' = $v2 }
    $listener.Stop()
    $listener = $null
    $cache4 = Get-Item -LiteralPath "$($owner.Cache)/4/Orbit.Game.dll"
    if ($cache4.LinkType -or (Get-FileHash -LiteralPath $cache4.FullName).Hash -cne $before[3]) {
        throw 'Unexpected cached release 4.'
    }
    # Replace a file only in the private UserDir. Never edit a published image or the installation DLL.
    Remove-Item -LiteralPath $cache4.FullName
    [IO.File]::WriteAllText($cache4.FullName, 'invalid cached DLL')
    Invoke-StartupLaunch 'DamagedCache4' 2 4 4 2
    if (Compare-Object $before (Get-FileHash -LiteralPath $inputs -Algorithm SHA256).Hash) {
        throw 'A packaged input or game image changed.'
    }
    $passed = $true
} finally {
    if ($listener) { $listener.Stop() }
    if ([IO.File]::Exists($key)) { Remove-Item -LiteralPath $key -Force }
    if ($owner.ConfigHash -and (Test-Path -LiteralPath $config)) {
        $item = Get-Item -LiteralPath $config
        if ($item.LinkType -or (Get-FileHash -LiteralPath $config -Algorithm SHA256).Hash -cne $owner.ConfigHash) {
            throw "The update configuration changed outside the test. Preserving $config."
        }
        Remove-Item -LiteralPath $config
    }
    if ($passed) {
        $folder = Get-Item -LiteralPath $run
        if ($folder.FullName -ne $run -or $folder.Name -ne $label -or $folder.LinkType) {
            throw "Unexpected test directory $run."
        }
        Remove-Item -LiteralPath $run -Recurse -Force
    } else { Write-Warning "Preserving failed startup diagnostics in $run." }
}
