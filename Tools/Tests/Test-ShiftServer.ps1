#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(Mandatory, ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(Mandatory, ParameterSetName = 'Test')] [switch] $Prepared,
    [Parameter(ParameterSetName = 'Test')] [string] $ServerExe,
    [Parameter(ParameterSetName = 'Test')] [string] $ClientExe,
    [ValidateRange(10,600)] [int] $TimeoutSeconds = 120
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$game = (Get-Item -LiteralPath $Project).FullName
$uproject = "$game/PowerShiftManaged.uproject"
if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists($uproject) -or
    ![IO.File]::Exists("$game/Managed/AShiftPlayer.cs")) {
    throw 'Use a temporary PowerShiftManaged project under out/.'
}
$file = "$game/Managed/AShiftController.ServerProbe.cs"
$source = @'
using System;
using System.IO;
using System.Net;
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

// Extend the actual default controller. The original player, map and game mode remain in use.
public sealed partial class AShiftController
{
    [UProperty(0, BlueprintReadWrite = true, ReplicatedUsing = nameof(OnRep_ServerTicket))]
    public partial int ServerTicket { get; set; }
    [UProperty(0, BlueprintReadWrite = true, ReplicatedUsing = nameof(OnRep_ServerReceipt))]
    public partial int ServerReceipt { get; set; }

    private static int _accepted, _active;
    private string? _trace;
    private int _round, _ticket, _client, _receipt, _reply, _broadcast;
    private bool _server, _proven, _confirmed;

    private void RecordPeer(string kind, int value)
    {
        if (_trace != null)
            File.AppendAllText(_trace, $"{Environment.ProcessId},{_round},{kind},{value}\n");
    }

    public override void BeginPlay()
    {
        if (!World.HasLaunchFlag("ShiftServerProbe")) return;
        _server = HasAuthority();
        var trace = Environment.GetEnvironmentVariable("UNREALNET_SHIFT_TRACE");
        if (trace == null || !int.TryParse(Environment.GetEnvironmentVariable("UNREALNET_SHIFT_ROUND"), out _round))
            return;
        if (_server && IsLocalController() && _round > 0)
        {
            // Shipping ignores a positional map/server URL. Join from the default local world instead.
            if ((File.Exists(trace) && File.ReadAllText(trace).Contains($"{Environment.ProcessId},{_round},Join,")) ||
                !int.TryParse(Environment.GetEnvironmentVariable("UNREALNET_SHIFT_PORT"), out int port))
            {
                File.AppendAllText(trace, $"{Environment.ProcessId},{_round},Reject,11\n");
                return;
            }
            try
            {
                ConnectToServer(new IPEndPoint(IPAddress.Loopback, 0));
                File.AppendAllText(trace, $"{Environment.ProcessId},{_round},Reject,12\n");
                return;
            }
            catch (ArgumentException) { }
            ConnectToServer(new IPEndPoint(IPAddress.Loopback, port));
            File.AppendAllText(trace, $"{Environment.ProcessId},{_round},Join,{port}\n");
            return;
        }
        if (_server == IsLocalController()) return;
        _trace = trace;
        if ((_round == 0) != _server || (_server && World.GetPlayerController() != null) ||
            World.FindActorByTag("PowerShift.Lab")?.GetClassPath() != "/Game/PowerShift/Blueprints/BP_Calibration.BP_Calibration_C")
        {
            RecordPeer("Reject", 1);
            return;
        }
        if (_server)
        {
            _round = ++_accepted;
            if (_round > 3 || _active != 0) { RecordPeer("Reject", 2); return; }
            _active = _round;
            _ticket = Environment.ProcessId + _round * 100;
            ServerTicket = _ticket;
        }
        RecordPeer("Begin", _ticket);
    }

    [UFunction]
    public void OnRep_ServerTicket()
    {
        if (_server || _ticket != 0 || ServerTicket <= 0) { RecordPeer("Reject", 3); return; }
        _ticket = ServerTicket;
        _client = Environment.ProcessId;
        RecordPeer("Ticket", _ticket);
        SubmitServerProof(_ticket, _client);
    }

    [UFunction(Server = true, Reliable = true)]
    public partial void SubmitServerProof(int token, int process);
    private void SubmitServerProof_Implementation(int token, int process)
    {
        if (!_server || _active != _round || _client != 0 || token != _ticket || process <= 0)
        {
            RecordPeer("Reject", 4);
            return;
        }
        _client = process;
        _receipt = token + process;
        RecordPeer("Submit", process);
        ServerReceipt = _receipt;
        ReplyServerProof(_receipt + 11);
        PublishServerProof(_receipt + 19);
    }

    [UFunction]
    public void OnRep_ServerReceipt()
    {
        if (_server || _receipt != 0 || ServerReceipt != _ticket + _client) { RecordPeer("Reject", 5); return; }
        _receipt = ServerReceipt;
        RecordPeer("Receipt", _receipt);
        TryConfirmPeer();
    }

    [UFunction(Client = true, Reliable = true)]
    public partial void ReplyServerProof(int value);
    private void ReplyServerProof_Implementation(int value)
    {
        if (_server || _reply != 0 || value != _ticket + _client + 11) { RecordPeer("Reject", 6); return; }
        RecordPeer("Reply", _reply = value);
        TryConfirmPeer();
    }

    [UFunction(NetMulticast = true, Reliable = true)]
    public partial void PublishServerProof(int value);
    private void PublishServerProof_Implementation(int value)
    {
        if (_broadcast != 0 || value != _ticket + _client + 19) { RecordPeer("Reject", 7); return; }
        RecordPeer("Broadcast", _broadcast = value);
        if (!_server) TryConfirmPeer();
    }

    private void TryConfirmPeer()
    {
        // UE does not guarantee ordering between property replication and RPC delivery.
        if (_proven || _receipt == 0 || _reply != _receipt + 11 || _broadcast != _receipt + 19) return;
        _proven = true;
        ConfirmServerProof(_receipt);
    }

    [UFunction(Server = true, Reliable = true)]
    public partial void ConfirmServerProof(int value);
    private void ConfirmServerProof_Implementation(int value)
    {
        if (!_server || _confirmed || value != _receipt || _broadcast != value + 19)
        {
            RecordPeer("Reject", 8);
            return;
        }
        _confirmed = true;
        RecordPeer("Confirmed", value);
        FinishServerProof(value);
    }

    [UFunction(Client = true, Reliable = true)]
    public partial void FinishServerProof(int value);
    private void FinishServerProof_Implementation(int value)
    {
        if (_server || !_proven || _confirmed || value != _receipt) { RecordPeer("Reject", 9); return; }
        _confirmed = true;
        RecordPeer("Finished", value);
        if (_round == 1)
        {
            // Only the child process owns this environment. Keep the round across destruction
            // of the old controller, world and managed game instance.
            Environment.SetEnvironmentVariable("UNREALNET_SHIFT_ROUND", "2");
            World.OpenLevel("/Game/PowerShift/Calibration");
            return;
        }
        if (!World.RequestGameExit()) RecordPeer("Reject", 10);
    }

    public override void EndPlay(int reason)
    {
        if (_trace == null) return;
        if (_server) _active = 0;
        RecordPeer(_confirmed ? "End" : "Reject", _receipt);
    }
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
} elseif ($Prepared) {
    throw 'Run Test-ShiftServer.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

$editor = $null
if (!$ServerExe -or !$ClientExe) {
    if (!$Engine) { $Engine = & "$PSScriptRoot/../CLI/DefaultEngine.ps1" }
    $editor = (Get-Item -LiteralPath "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe").FullName
    $header = "$game/Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h"
    if (![IO.File]::Exists($header) -or ![IO.File]::ReadAllText($header).Contains('SubmitServerProof(')) {
        throw 'The editor copy must be prepared and rebuilt with the dedicated-server probe.'
    }
}
# Pass actual cooked binaries here, not the packaging bootstrapper that launches a child process.
if ($ServerExe) { $ServerExe = (Get-Item -LiteralPath $ServerExe).FullName }
if ($ClientExe) { $ClientExe = (Get-Item -LiteralPath $ClientExe).FullName }
$trace = "$game/out/ShiftServer-$([guid]::NewGuid().ToString('N'))"
[void][IO.Directory]::CreateDirectory($trace)
$inputs = @($file, $uproject, "$game/Managed/AShiftPlayer.cs", "$game/Content/PowerShift/Calibration.umap",
    "$game/Content/PowerShift/Blueprints/BP_Calibration.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash

function Start-ShiftPeer([int] $Round, [string] $Executable, [string[]] $Options) {
    $name = if ($Round) { "Client$Round" } else { 'Server' }
    $binary = if ($Executable) { $Executable } else { $editor }
    $start = [Diagnostics.ProcessStartInfo]::new($binary)
    $start.WorkingDirectory = if ($Executable) { [IO.Path]::GetDirectoryName($binary) } else { $game }
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.WindowStyle = 'Hidden'
    $start.Environment['UNREALNET_SHIFT_TRACE'] = "$trace/$name.csv"
    $start.Environment['UNREALNET_SHIFT_ROUND'] = "$Round"
    $start.Environment['UNREALNET_SHIFT_PORT'] = "$port"
    if (!$Executable) { $start.ArgumentList.Add($uproject) }
    foreach ($argument in $Options + @('-ShiftServerProbe', '-MULTIHOME=127.0.0.1', '-NoSteam', '-NoEOS',
        '-DisablePlugins=UdpMessaging,TcpMessaging', '-NoSound', '-NullRHI', '-NoAutoSave', '-NoLiveCoding',
        '-NoSplash', '-unattended', '-nop4', '-FORCELOGFLUSH', "-UserDir=$trace/$name/", "-abslog=$trace/$name.log")) {
        $start.ArgumentList.Add($argument)
    }
    [Diagnostics.Process]::Start($start)
}

function Stop-ShiftPeer([Diagnostics.Process] $Peer) {
    if (!$Peer) { return }
    try {
        if (!$Peer.HasExited) {
            # Keep the server alive across all connections. Only stop a process owned by this invocation.
            $Peer.Kill()
            if (!$Peer.WaitForExit(10000)) { throw "Test process $($Peer.Id) did not exit." }
        }
    } finally { $Peer.Dispose() }
}

$server = $client = $null
try {
    $socket = [Net.Sockets.UdpClient]::new([Net.IPEndPoint]::new([Net.IPAddress]::Loopback, 0))
    try { $port = $socket.Client.LocalEndPoint.Port } finally { $socket.Dispose() }
    $server = Start-ShiftPeer 0 $ServerExe @('/Game/PowerShift/Calibration', '-server', "-port=$port")
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($true) {
        if ($server.HasExited) { throw "Server exited ($($server.ExitCode)). Inspect $trace." }
        if ($timer.Elapsed.TotalSeconds -ge $TimeoutSeconds) { throw "Timed out waiting for the server. Inspect $trace." }
        $endpoint = @(Get-NetUDPEndpoint -LocalPort $port -OwningProcess $server.Id -ErrorAction SilentlyContinue)
        if ($endpoint.Count) {
            if ($endpoint.Count -ne 1 -or $endpoint[0].LocalAddress -ne '127.0.0.1') {
                throw 'Expected the dedicated server to listen only on IPv4 loopback.'
            }
            break
        }
        Start-Sleep -Milliseconds 250
    }
    $s = $server.Id
    $expectedServer = @()
    foreach ($first in 1,3) {
        $last = if ($first -eq 1) { 2 } else { 3 }
        $client = Start-ShiftPeer $first $ClientExe @('-game')
        $c = $client.Id
        $expectedClient = @()
        foreach ($round in $first..$last) {
            $ticket = $s + 100 * $round
            $receipt = $ticket + $c
            $expectedServer += @("$s,$round,Begin,$ticket", "$s,$round,Submit,$c", "$s,$round,Broadcast,$($receipt + 19)",
                "$s,$round,Confirmed,$receipt", "$s,$round,End,$receipt")
            $expectedClient += @("$c,$round,Join,$port", "$c,$round,Begin,0", "$c,$round,Ticket,$ticket", "$c,$round,Receipt,$receipt",
                "$c,$round,Reply,$($receipt + 11)", "$c,$round,Broadcast,$($receipt + 19)",
                "$c,$round,Finished,$receipt", "$c,$round,End,$receipt")
        }
        $timer.Restart()
        while ($true) {
            if ($server.HasExited) { throw "Server stopped during connections $first..$last. Inspect $trace." }
            if ($client.HasExited -and $client.ExitCode) { throw "Client $c exited ($($client.ExitCode)). Inspect $trace." }
            if ($timer.Elapsed.TotalSeconds -ge $TimeoutSeconds) {
                throw "Timed out during connect, replication or disconnect for rounds $first..$last. Inspect $trace."
            }
            Start-Sleep -Milliseconds 200
            try {
                $serverRows = if ([IO.File]::Exists("$trace/Server.csv")) { [IO.File]::ReadAllLines("$trace/Server.csv") }
                $clientRows = if ([IO.File]::Exists("$trace/Client$first.csv")) { [IO.File]::ReadAllLines("$trace/Client$first.csv") }
            } catch [IO.IOException] { continue }
            if ($serverRows -match ',Reject,' -or $clientRows -match ',Reject,') {
                throw "A peer rejected the session or its messages. Inspect $trace."
            }
            if ($client.HasExited -and $serverRows -ccontains "$s,$last,End,$receipt") { break }
        }
        if (!$clientRows -or (Compare-Object $expectedServer $serverRows -CaseSensitive) -or
            (Compare-Object $expectedClient $clientRows -CaseSensitive)) {
            throw "Wrong RPC recipient, process, replicated value or lifecycle in rounds $first..$last. Inspect $trace."
        }
        if ($first -eq 1 -and
            [array]::IndexOf($clientRows, "$c,1,End,$($s + 100 + $c)") -ge [array]::IndexOf($clientRows, "$c,2,Join,$port")) {
            throw "The old controller survived into the second connection. Inspect $trace."
        }
        Stop-ShiftPeer $client
        $client = $null
        Write-Host "Verified dedicated server $s and client $c on connections $first..$last."
    }
} finally {
    try { Stop-ShiftPeer $client } finally { Stop-ShiftPeer $server }
}
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or test script changed.' }
Write-Host "Verified dedicated PowerShift replication, disconnect and reconnect on 127.0.0.1:$port. Reports are in $trace."
