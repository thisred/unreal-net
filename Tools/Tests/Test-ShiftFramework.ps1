#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(Mandatory, ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(Mandatory, ParameterSetName = 'Test')] [switch] $Prepared
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$game = (Get-Item -LiteralPath $Project).FullName
if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists("$game/PowerShiftManaged.uproject")) {
    throw 'Use a temporary PowerShiftManaged project under out/.'
}
$file = "$game/Managed/AShiftFrameworkProbe.cs"
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass]
public sealed partial class UShiftGameInstance : UGameInstance
{
    [UProperty(10, BlueprintReadWrite = true)] public partial int FrameworkValue { get; set; }
    [UFunction] public int AddPulse(int amount) => FrameworkValue += amount;
}

[UClass(GameState = typeof(AShiftGameState), PlayerState = typeof(AShiftPlayerState))]
public sealed partial class AShiftGameMode : AGameModeBase
{
    [UProperty(20, BlueprintReadWrite = true)] public partial int FrameworkValue { get; set; }
    [UFunction] public int AddPulse(int amount) => FrameworkValue += amount;
}

[UClass]
public sealed partial class AShiftGameState : AGameStateBase
{
    [UProperty(30, BlueprintReadWrite = true)] public partial int FrameworkValue { get; set; }
    [UFunction] public int AddPulse(int amount) => FrameworkValue += amount;
}

[UClass]
public sealed partial class AShiftPlayerState : APlayerState
{
    [UProperty(40, BlueprintReadWrite = true)] public partial int FrameworkValue { get; set; }
    [UFunction] public int AddPulse(int amount) => FrameworkValue += amount;
}

[UClass]
public sealed partial class AShiftFrameworkProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int FrameworkStage { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UShiftGameInstance? ActiveSession { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial AShiftGameMode? ActiveMode { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial AShiftGameState? ActiveMatch { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial AShiftPlayerState? ActiveParticipant { get; set; }

    public override void BeginPlay() => FrameworkStage = 1;

    [UFunction]
    public int CheckFramework(int amount)
    {
        var session = World.GetGameInstance<UShiftGameInstance>();
        var mode = World.GetGameMode<AShiftGameMode>();
        var match = World.GetGameState<AShiftGameState>();
        var participant = World.GetPlayerState<AShiftPlayerState>();
        if (session == null) return -1;
        if (mode == null) return -2;
        if (match == null) return -3;
        if (participant == null) return -4;
        if (session != World.GetGameInstance<UShiftGameInstance>() || mode != World.GetGameMode<AShiftGameMode>() ||
            match != World.GetGameState<AShiftGameState>() || participant != World.GetPlayerState<AShiftPlayerState>(0))
            return -5;
        if (FrameworkStage == 1)
        {
            ActiveSession = session;
            ActiveMode = mode;
            ActiveMatch = match;
            ActiveParticipant = participant;
        }
        if (ActiveSession != session || ActiveMode != mode || ActiveMatch != match || ActiveParticipant != participant)
            return -6;
        FrameworkStage++;
        return session.AddPulse(amount) + mode.AddPulse(amount) + match.AddPulse(amount) + participant.AddPulse(amount);
    }
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
} elseif ($Prepared) {
    throw 'Run Test-ShiftFramework.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftFramework ShiftFrameworkProbe ShiftFramework -Prepared:$Prepared
$mode = 'Native'
# Give this editor process its own UGameInstance. PIE selects the GameMode through FRequestPlaySessionParams.
$engineEditor = $editor
$editor = {
    & $engineEditor @args '-ini:Engine:[/Script/EngineSettings.GameMapsSettings]:GameInstanceClass=/Script/OrbitBridge.ShiftGameInstance'
}
$original = "$game/Content/PowerShift"
$inputs = @($file, "$game/Config/DefaultEngine.ini", "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe $mode
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified $mode game framework instances, player defaults and reflected calls in PIE. Reports are in $reports."
