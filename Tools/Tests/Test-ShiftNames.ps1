#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(ParameterSetName = 'Test')] [switch] $Prepared
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$game = (Get-Item -LiteralPath $Project).FullName
if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists("$game/PowerShiftManaged.uproject")) {
    throw 'Use a temporary PowerShiftManaged project under out/.'
}
$file = "$game/Managed/AShiftNamesProbe.cs"
$source = @'
using System.Collections.Generic;
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UStruct]
public struct FShiftTextPacket
{
    [UProperty] public FName Identity { get; set; }
    [UProperty] public FText Caption { get; set; }
    [UProperty] public FGameplayTag Status { get; set; }
}

[UClass]
public sealed partial class AShiftNamesProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int NamesStage { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FName ProbeName { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FText ProbeText { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FGameplayTag ProbeTag { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FShiftTextPacket ProbePacket { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FText[] Lines { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FGameplayTag[] Statuses { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial Dictionary<FName, FText> Captions { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial HashSet<FName> Aliases { get; set; }

    public override void BeginPlay() => NamesStage = 1;

    [UFunction]
    public FText VerifyNames(FName incoming, FText localized, FGameplayTag status, ref FName alias, out FGameplayTag picked)
    {
        picked = FGameplayTag.Empty;
        NamesStage = 2;
        if (!ProbeName.IsNone || !ProbeText.IsEmpty || !ProbeTag.IsEmpty || !alias.IsNone ||
            !localized.HasHistory || localized.IsEmpty || incoming.ToString() != "ShiftPilot_3" ||
            status.Name.ToString() != "Orbit.Shift.Probe")
            return FText.Empty;
        ProbeName = incoming;
        ProbeText = localized;
        ProbeTag = new FGameplayTag("Orbit.Shift.Probe");
        ProbePacket = new() { Identity = ProbeName, Caption = ProbeText, Status = ProbeTag };
        var packet = ProbePacket;
        NamesStage = 3;
        if (packet.Identity.ToString() != incoming.ToString() || !packet.Caption.HasHistory ||
            packet.Caption.DisplayString != localized.DisplayString || packet.Status.Name.ToString() != status.Name.ToString())
            return FText.Empty;

        Lines = [FText.Empty, new FText("入口🎮"), packet.Caption];
        Statuses = [FGameplayTag.Empty, packet.Status];
        Captions = new() { [packet.Identity] = packet.Caption };
        Aliases = [incoming, new FName("ShiftPilot_4")];
        NamesStage = 4;
        if (Lines is not [var blank, var literal, var saved] || !blank.IsEmpty ||
            literal.DisplayString != "入口🎮" || !saved.HasHistory || saved.DisplayString != localized.DisplayString ||
            Statuses is not [var empty, var known] || !empty.IsEmpty || known.Name.ToString() != status.Name.ToString() ||
            !Captions.TryGetValue(incoming, out var title) || !title.HasHistory ||
            !Aliases.Contains(incoming) || Aliases.Count != 2)
            return FText.Empty;

        NamesStage = 5;
        var result = EchoCaption(title, known, ref alias, out picked);
        if (result.HasHistory && result.DisplayString == localized.DisplayString &&
            alias.ToString() == "ShiftPilot_4" && picked.Name.ToString() == status.Name.ToString())
            NamesStage = 6;
        return result;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial FText EchoCaption(FText original, FGameplayTag code, ref FName selected, out FGameplayTag delivered);

    private FText EchoCaption_Implementation(FText original, FGameplayTag code, ref FName selected, out FGameplayTag delivered)
    {
        selected = new FName("ShiftPilot_4");
        delivered = code;
        return original;
    }
}
'@
$config = "$game/Config/Tags/ShiftNames.ini"
$tags = @'
[/Script/GameplayTags.GameplayTagsList]
GameplayTagList=(Tag="Orbit.Shift.Probe",DevComment="Temporary ShiftNames PIE test")
'@
foreach ($entry in @(@($file, $source), @($config, $tags))) {
    $path, $contents = $entry
    if ([IO.File]::Exists($path)) {
        if ([IO.File]::ReadAllText($path) -cne $contents) { throw "Refusing to replace $path." }
    } elseif ($Prepared) {
        throw 'Run Test-ShiftNames.ps1 -SeedOnly before prepare.'
    } else {
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($path))
        [IO.File]::WriteAllText($path, $contents)
    }
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftNames ShiftNamesProbe ShiftNames -Prepared:$Prepared
$mode = if ($Prepared) { 'Native' } else { 'Dynamic' }
$inputs = @($file, $config, "$game/Content/PowerShift/Calibration.umap")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe $mode
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'The original map or probe changed.' }
Write-Host "Verified $mode names, localized text and gameplay tags in PowerShift PIE. Reports are in $reports."
