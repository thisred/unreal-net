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
$file = "$game/Managed/AShiftMathProbe.cs"
$source = @'
using System.Collections.Generic;
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UStruct]
public struct FShiftPosePacket
{
    [UProperty] public FRotator Aim { get; set; }
    [UProperty] public FTransform Pose { get; set; }
    [UProperty] public FLinearColor Tint { get; set; }
}

[UClass, ActorDefaults(Tags = new[] { "PowerShift.Lab" })]
public sealed partial class AShiftMathProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int MathStage { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FRotator ProbeAim { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FTransform ProbePose { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FLinearColor ProbeTint { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FTransform[] PoseBatch { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial Dictionary<int, FLinearColor> Palette { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FShiftPosePacket PosePacket { get; set; }

    public override void BeginPlay() => MathStage = 1;

    [UFunction]
    public FTransform VerifyMath(FRotator angles, FTransform incoming, FLinearColor color, out FLinearColor adjusted)
    {
        adjusted = color;
        MathStage = 2;
        ProbeAim = angles;
        ProbePose = incoming;
        ProbeTint = color;
        PoseBatch = [FTransform.Identity, incoming];
        Palette = new() { [11] = color };
        PosePacket = new() { Aim = angles, Pose = incoming, Tint = color };
        var packet = PosePacket;
        if (ProbeAim != angles || ProbePose != incoming || ProbeTint != color ||
            packet.Aim != angles || packet.Pose != incoming || packet.Tint != color ||
            PoseBatch is not [var origin, var next] || origin != FTransform.Identity || next != incoming ||
            !Palette.TryGetValue(11, out var value) || value != color)
            return FTransform.Identity;

        MathStage = 3;
        var result = OffsetPose(packet.Aim, packet.Pose, ref adjusted, out var trail);
        if (trail is [var first, var last] && first == incoming && last == result)
            MathStage = 4;
        return result;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial FTransform OffsetPose(FRotator angles, FTransform incoming, ref FLinearColor color, out FTransform[] trail);

    private FTransform OffsetPose_Implementation(FRotator angles, FTransform incoming, ref FLinearColor color,
        out FTransform[] trail)
    {
        color = new FLinearColor(color.G, color.B, color.R, color.A);
        var result = incoming with { Translation = incoming.Translation + new FVector(angles.Pitch, angles.Yaw, angles.Roll) };
        trail = [incoming, result];
        return result;
    }
}
'@
# The active dynamic class remains part of this disposable project's layout between probes.
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
} elseif ($Prepared) {
    throw 'Run this probe with -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftMath ShiftMathProbe ShiftMath -Prepared:$Prepared
$mode = if ($Prepared) { 'Native' } else { 'Dynamic' }
Invoke-PowerShiftProbe $mode
Write-Host "Verified $mode math properties and Blueprint calls in PIE. Reports are in $reports."
