#requires -Version 7.2
[CmdletBinding()]
param(
    [Alias('Project')] [string] $Destination,
    [Alias('Sdk')] [string] $SdkRoot = "$PSScriptRoot/../..",
    [string] $Engine,
    [ValidateRange(10,600)] [int] $TimeoutSeconds = 120
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$sdk = (Get-Item -LiteralPath $SdkRoot).FullName
if (!$Engine) { $Engine = & "$sdk/Tools/CLI/DefaultEngine.ps1" }
$cli = "$sdk/unreal-net.ps1"
$editor = (Get-Item -LiteralPath "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe").FullName
$run = [guid]::NewGuid().ToString('N')
$owned = !$Destination
$folder = [IO.Path]::GetFullPath("$sdk/out/Network-$run")
if ($owned) { $Destination = "$folder/NetLab" }
$game = [IO.Path]::TrimEndingDirectorySeparator($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination))
$name = [IO.Path]::GetFileName($game)
$project = "$game/$name.uproject"
if (!(Test-Path -LiteralPath $game)) {
    & $cli init $game -Engine $Engine
} elseif ($owned -or ![IO.File]::Exists($project) -or ![IO.File]::Exists("$game/Plugins/OrbitBridge/.unreal-net") -or
          $game -notmatch '[\\/]out[\\/]') {
    throw 'To reuse an existing project, select a temporary prepared project under out/.'
}
$trace = "$game/out/Network-$run"
$file = "$game/Managed/ANetProbeController.cs"
if (Test-Path -LiteralPath $file) { throw "Refusing to overwrite $file." }
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace __GAME__;

[UClass(DefaultPlayerController = true)]
public sealed partial class ANetProbeController : APlayerController
{
    [UProperty(0, BlueprintReadWrite = true, Replicated = true)]
    public partial int RoundToken { get; set; }

    [UProperty(0, BlueprintReadWrite = true, ReplicatedUsing = nameof(OnRep_Score))]
    public partial int Score { get; set; }

    private bool started, sent, finished;
    private int notified, reply, broadcast;

    private void Record(string kind, int value)
    {
        string file = Environment.GetEnvironmentVariable("UNREALNET_RPC_TRACE")!;
        File.AppendAllText(file, $"{Environment.ProcessId},{(HasAuthority() ? 1 : 0)},{kind},{value}\n");
    }

    public override void BeginPlay()
    {
        if (HasAuthority())
        {
            if (IsLocalController()) return;
            RoundToken = 17;
            Score = Environment.ProcessId;
        }
        Record("Begin", 0);
        started = true;
    }

    // Wait for the initial replication and notify before asking for a second update.
    public override void Tick(float deltaSeconds)
    {
        if (!started || finished || HasAuthority() || !IsLocalController()) return;
        if (!sent)
        {
            if (Score <= 0 || notified != Score || RoundToken != 17) return;
            sent = true;
            Record("Submit", Environment.ProcessId);
            SubmitScore(Environment.ProcessId);
        }
        // Property replication and RPC delivery have no relative ordering guarantee.
        if (Score > 0 && notified == Score && RoundToken == Environment.ProcessId + 7 &&
            reply == Score + 11 && broadcast == Score + 19)
        {
            finished = true;
            Record("Replicated", RoundToken);
            ConfirmScore(Score);
        }
    }

    [UFunction(Server = true, Reliable = true)]
    public partial void SubmitScore(int token);
    private void SubmitScore_Implementation(int token)
    {
        Record("Server", token);
        if (!HasAuthority()) return;
        RoundToken = token + 7;
        Score = token + Environment.ProcessId;
        ReplyScore(Score + 11);
        BroadcastScore(Score + 19);
    }

    [UFunction(Client = true, Reliable = true)]
    public partial void ReplyScore(int value);
    private void ReplyScore_Implementation(int value) => Record("Client", reply = value);

    [UFunction(NetMulticast = true, Reliable = true)]
    public partial void BroadcastScore(int value);
    private void BroadcastScore_Implementation(int value) => Record("Multicast", broadcast = value);

    [UFunction]
    public void OnRep_Score() => Record(started ? "OnRep" : "EarlyNotify", notified = Score);

    [UFunction(Server = true, Reliable = true)]
    public partial void ConfirmScore(int value);
    private void ConfirmScore_Implementation(int value) => Record("Confirmed", value);
}
'@
$source = $source.Replace('__GAME__', $name)

function Start-NetworkPeer([string] $Role, [string[]] $Options) {
    $start = [Diagnostics.ProcessStartInfo]::new($editor)
    $start.WorkingDirectory = $game
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.WindowStyle = 'Hidden'
    $start.Environment['UNREALNET_RPC_TRACE'] = "$trace/$Role.csv"
    foreach ($arg in @($project) + $Options + @('-MULTIHOME=127.0.0.1', '-NoSteam', '-NoEOS', '-NoSound',
        '-DisablePlugins=UdpMessaging,TcpMessaging', '-NullRHI', '-NoAutoSave', '-NoLiveCoding', '-NoSplash',
        '-unattended', '-nop4', '-FORCELOGFLUSH', "-abslog=$trace/$Role.log")) {
        $start.ArgumentList.Add($arg)
    }
    [Diagnostics.Process]::Start($start)
}

function Stop-NetworkPeer([Diagnostics.Process] $Peer) {
    if (!$Peer) { return }
    try {
        if (!$Peer.HasExited) {
            # Both headless peers were started by this invocation. Never find or stop another editor by name.
            $Peer.Kill()
            if (!$Peer.WaitForExit(10000)) { throw "Test process $($Peer.Id) did not exit." }
        }
    } finally { $Peer.Dispose() }
}

$server = $client = $null
try {
    [IO.File]::WriteAllText($file, $source)
    & $cli prepare $game -Engine $Engine
    [void][IO.Directory]::CreateDirectory($trace)
    $socket = [Net.Sockets.UdpClient]::new([Net.IPEndPoint]::new([Net.IPAddress]::Loopback, 0))
    try { $port = $socket.Client.LocalEndPoint.Port } finally { $socket.Dispose() }
    $server = Start-NetworkPeer 'Server' @('/Engine/Maps/Entry?game=/Script/OrbitBridge.OrbitPlayerGameMode', '-server', "-port=$port")
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($true) {
        if ($server.HasExited) { throw "Server exited ($($server.ExitCode)). Inspect $trace/Server.log." }
        if ($timer.Elapsed.TotalSeconds -ge $TimeoutSeconds) { throw "Timed out waiting for the server. Inspect $trace." }
        $endpoint = @(Get-NetUDPEndpoint -LocalPort $port -OwningProcess $server.Id -ErrorAction SilentlyContinue)
        if ($endpoint.Count) {
            if ($endpoint.Count -ne 1 -or $endpoint[0].LocalAddress -ne '127.0.0.1') {
                throw 'Expected the test server to bind only to IPv4 loopback.'
            }
            break
        }
        Start-Sleep -Milliseconds 250
    }
    $client = Start-NetworkPeer 'Client' @("127.0.0.1:$port", '-game')
    $s = $server.Id
    $c = $client.Id
    $score = $s + $c
    $expected = @("$s,1,Begin,0", "$s,1,Server,$c", "$s,1,Multicast,$($score + 19)", "$s,1,Confirmed,$score",
        "$c,0,Begin,0", "$c,0,OnRep,$s", "$c,0,Submit,$c", "$c,0,Client,$($score + 11)", "$c,0,Multicast,$($score + 19)",
        "$c,0,OnRep,$score", "$c,0,Replicated,$($c + 7)")
    $timer.Restart()
    while ($true) {
        if ($server.HasExited -or $client.HasExited) { throw "A network peer exited unexpectedly. Inspect $trace." }
        if ($timer.Elapsed.TotalSeconds -ge $TimeoutSeconds) { throw "Timed out waiting for RPC and replication. Inspect $trace." }
        Start-Sleep -Milliseconds 200
        if (![IO.File]::Exists("$trace/Server.csv") -or ![IO.File]::Exists("$trace/Client.csv")) { continue }
        try {
            $rows = [IO.File]::ReadAllLines("$trace/Server.csv") + [IO.File]::ReadAllLines("$trace/Client.csv")
        } catch [IO.IOException] { continue }
        if ($rows -match ',Confirmed,') { break }
    }
    if (Compare-Object -ReferenceObject $expected -DifferenceObject $rows -CaseSensitive) {
        throw "Wrong RPC recipient, authority, replicated value or duplicate delivery. Inspect $trace."
    }
    $rows | Write-Host
} finally {
    try { Stop-NetworkPeer $client } finally { Stop-NetworkPeer $server }
    if ([IO.File]::Exists($file) -and [IO.File]::ReadAllText($file) -ceq $source) {
        Remove-Item -LiteralPath $file
    }
}
# Keep failed diagnostics and caller-owned projects. Delete only this run's disposable output after success.
$cleanup = if ($owned) { $folder } else { $trace }
$item = Get-Item -LiteralPath $cleanup
if ($item.FullName -ne [IO.Path]::GetFullPath($cleanup) -or $item.Name -cne "Network-$run" -or $item.LinkType) {
    throw "Unexpected network test output path $cleanup."
}
Remove-Item -LiteralPath $item.FullName -Recurse -Force
Write-Host "PASS UE server $s and client $c on 127.0.0.1:$port verified Server, Client, NetMulticast, replication and OnRep."
