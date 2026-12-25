#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(Mandatory, ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(Mandatory, ParameterSetName = 'Test')] [switch] $Prepared,
    [Parameter(Mandatory, ParameterSetName = 'Clean')] [switch] $Clean
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$game = (Get-Item -LiteralPath $Project).FullName
if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists("$game/PowerShiftManaged.uproject") -or
    ![IO.File]::Exists("$game/Source/PowerShiftManaged/PowerShiftManaged.Build.cs")) {
    throw 'Use a temporary PowerShiftManaged project under out/.'
}
if (!$Clean -and (Test-Path -LiteralPath "$game/Managed/Api.json")) {
    throw 'This automatic discovery test requires a copy without Managed/Api.json.'
}

$source = @'
using System.Collections.Generic;
using Orbit.Bindings;
using Orbit.Contracts;
using Orbit.Bindings.Native.PowerShiftManaged;
using UE = Orbit.Bindings.Native.Engine;
using Orbit.Bindings.Native.ShiftPlugin;

namespace PowerShiftManaged;

[BlueprintProxy("/Script/ShiftPlugin.ShiftRelay")]
public sealed partial class ShiftRelayView : BlueprintProxy
{
    [BlueprintMember] public partial string Relay(string message, ref int step, out int[] values);
    [BlueprintMember] public partial UShiftRelay? Echo(UShiftRelay? component);
    [BlueprintMember] public partial FShiftSample[] TransformSamples(Dictionary<FName, FShiftSample> samples,
        ref EShiftRank rank, out HashSet<string> labels);
    [BlueprintMember("CountBytes")] public partial int WrongArray(float[] data);
}

[BlueprintProxy("/Script/ShiftPlugin.ShiftBeacon")]
public sealed partial class WrongBeaconView : BlueprintProxy
{
    [BlueprintMember("EchoBeacon")] public partial AShiftBeaconProxy? Wrong(AShiftReceiverProxy? other);
    [BlueprintMember] public partial DynamicDelegate Exchange(ref DynamicDelegate current, out DynamicDelegate saved);
}

[UClass]
public sealed partial class AShiftModulesProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int ModuleStage { get; set; }
    public override void BeginPlay() => ModuleStage = 1;

    private int _total;
    [UFunction] public void ReceivePulse(int amount) => _total += amount;
    [UFunction] public int DoubleInput(int amount) => amount * 2;

    // Borrow the two native actors so the bridge has world-scoped handles before the UE call below.
    [UFunction]
    public int BorrowTargets(int value) =>
        World.FindActorByTag("Shift.Modules.Receiver") != null &&
        World.FindActorByTag("Shift.Modules.Beacon") != null ? value : -1;

    [UFunction]
    public int VerifyModules(AActor? receiver, AActor? beacon)
    {
        if (receiver == null || beacon == null || receiver == beacon) return -1;
        ModuleStage = 2;
        var engine = new Orbit.Bindings.Native.Engine.AActorProxy(receiver);
        if (engine.K2_GetActorLocation() != new FVector(19, -4, 65)) return -2;
        ModuleStage = 3;
        var project = receiver.As<AShiftReceiverProxy>();
        AShiftBeaconProxy plugin = beacon;
        AActor? missing = null;
        AShiftBeaconProxy? absent = missing;
        if (absent != null || plugin.Target != beacon || project.Target != receiver) return -31;
        try
        {
            AShiftBeaconProxy wrong = receiver;
            return -32;
        }
        catch (System.InvalidCastException) { }
        if (project.Score != 0 || plugin.Score != 0) return -3;
        project.Score = 10;
        plugin.Score = 20;
        if (project.Charge(7) != 17 || project.Score != 17 || plugin.Charge(7) != 34 || plugin.Score != 34)
            return -4;
        ModuleStage = 4;
        var target = project.GetRecord();
        if (target == null) return -5;
        var record = new UShiftProbeRecordProxy(target);
        record.Score = 30;
        if (record.Charge(7) != 51 || record.Score != 51 || record.Calls != 1) return -6;
        var relay = AddComponent<UShiftRelay>();
        int step = 3;
        if (relay.Relay("原生", ref step, out var a) != "原生!" || step != 4 || a is not [3, 4]) return -7;
        if (relay.As<ShiftRelayView>().Relay("代理", ref step, out var b) != "代理!" ||
            step != 5 || b is not [4, 5]) return -8;
        if (project.GetTypedRecord()?.Target != target || project.GetTypedRecord()?.Score != 51) return -9;
        project.Selected = target;
        if (project.Selected?.Target != target) return -10;
        project.Selected = null;
        if (project.Selected != null || !ReferenceEquals(relay.Echo(relay), relay) ||
            new ShiftRelayView(relay).Echo(null) != null) return -11;
        if (plugin.EchoBeacon(plugin)?.Target != beacon || plugin.EchoBeacon(null) != null) return -12;
        try
        {
            // A null value must not hide a mismatched class pin.
            new WrongBeaconView(beacon).Wrong(null);
            return -13;
        }
        catch (System.InvalidOperationException) { }
        if (plugin.EchoCount != 2) return -14;
        var view = new ShiftRelayView(relay);
        var sample = new FShiftSample
        {
            Rank = EShiftRank.High, Label = "原生", Distance = 1.125, Changes = [3, 11], Key = 5000000001L
        };
        var samples = new Dictionary<FName, FShiftSample> { [new FName("First")] = sample };
        var rank = EShiftRank.Low;
        if ((long)sample.Rank != 7 || relay.TransformSamples(samples, ref rank, out var labels) is not
            [{ Rank: EShiftRank.High, Label: "原生!", Changes: [3, 11, 4], Distance: 1.25, Key: 5000000002L }] ||
            rank != EShiftRank.High || !labels.SetEquals(["原生", "Second"])) return -15;
        rank = EShiftRank.Low;
        if (view.TransformSamples(samples, ref rank, out labels).Length != 1 || rank != EShiftRank.High ||
            !labels.Contains("Second") || relay.CountBytes([0, 255, 4]) != 3) return -16;
        try { view.WrongArray([]); return -17; }
        catch (System.InvalidOperationException) { }
        try { rank = (EShiftRank)2; relay.TransformSamples(samples, ref rank, out labels); return -18; }
        catch (System.ArgumentOutOfRangeException) { }
        if (relay.ValueCalls != 3) return -19;
        var reading = new FShiftReading3D { Channels = EShiftChannel.Power | EShiftChannel.Signal,
            Zone = "Lab", Detail = new FInstancedStruct(new FVector(3, 7, 11)) };
        var changed = relay.ReadZone(reading);
        if (changed.Zone != "Lab3D" || changed.Channels != EShiftChannel.Signal ||
            !changed.Detail.TryGet<FVector>(out var point) || point != new FVector(8, 7, 11) ||
            changed.Detail.TryGet<FRotator>(out _) || !relay.EchoDetail(default).IsEmpty) return -33;
        var turn = new FRotator(1, 2, 3);
        if (!relay.EchoDetail(new FInstancedStruct(turn)).TryGet<FRotator>(out var resultTurn) ||
            turn != resultTurn) return -34;
        var pose = FTransform.Identity with { Translation = point };
        var color = new FLinearColor(1, 0, .5f, 1);
        var tag = new FGameplayTag("PowerShift.Scan.Active");
        if (!relay.EchoDetail(new FInstancedStruct(pose)).TryGet<FTransform>(out var echoedPose) || echoedPose != pose ||
            !relay.EchoDetail(new FInstancedStruct(color)).TryGet<FLinearColor>(out var echoedColor) || echoedColor != color ||
            !relay.EchoDetail(new FInstancedStruct(tag)).TryGet<FGameplayTag>(out var echoedTag) || !tag.Equals(echoedTag))
            return -36;
        try { reading.Channels = (EShiftChannel)2; relay.ReadZone(reading); return -35; }
        catch (System.ArgumentOutOfRangeException) { }
        var parts = relay.RoundTripParts([relay, null]);
        if (parts.Length != 2 || !ReferenceEquals(parts[0], relay) || parts[1] != null) return -20;
        var instances = plugin.RoundTripActors([plugin, null]);
        if (instances.Length != 2 || instances[0]?.Target != beacon || instances[1] != null) return -21;
        using var listener = relay.SubscribeOnPulse(new(this, nameof(ReceivePulse)));
        relay.SendPulse(6);
        if (_total != 6) return -22;
        try { relay.SubscribeOnPulse(new(this, nameof(ReceivePulse))); return -23; }
        catch (System.InvalidOperationException) { }
        try { relay.SubscribeOnPulse(new(this, nameof(BorrowTargets))); return -24; }
        catch (System.InvalidOperationException) { }
        listener.Dispose();
        listener.Dispose();
        relay.SendPulse(12);
        if (_total != 6) return -25;
        if (plugin.Evaluate(new(this, nameof(DoubleInput)), 11) != 22) return -26;
        try { plugin.Evaluate(new(this, nameof(ReceivePulse)), 21); return -27; }
        catch (System.InvalidOperationException) { }
        if (plugin.Evaluations != 1 || _total != 6) return -28;
        DynamicDelegate current = new(this, nameof(DoubleInput));
        var returned = plugin.ForwardHandler(current);
        if (!returned.HasTarget || plugin.Evaluate(returned, 7) != 14) return -37;
        returned = beacon.As<WrongBeaconView>().Exchange(ref current, out var saved);
        if (current.HasTarget || !saved.HasTarget || plugin.Evaluate(saved, 9) != 18 ||
            plugin.Evaluate(returned, 8) != 16) return -38;
        var uv = new FVector2D(1.25, -.5);
        var rotation = new FQuat(.1, .2, .3, .4);
        if (plugin.PackCoordinates(uv, ref rotation, out var echoed) != new FVector4(1.25, -.5, .1, .4) ||
            rotation != FQuat.Identity || echoed != uv) return -39;
        try { plugin.PackCoordinates(new FVector2D(double.NaN, 1), ref rotation, out _); return -40; }
        catch (System.ArgumentOutOfRangeException) { }
        if (UE.UKismetMathLibrary.Sqrt(World, 2.25) != 1.5 ||
            UE.UKismetStringLibrary.Len(World, "游戏🙂") != 4) return -29;
        if (UE.UGameplayStatics.GetCurrentLevelName(World, true) != "Calibration" ||
            UE.UGameplayStatics.GetTimeSeconds(World) < 0) return -30;
        UE.UGameplayStatics.GetAllActorsWithTag(World, new FName("Shift.Modules.Beacon"), out var found);
        if (found is not [var instance] || instance != beacon) return -31;
        if (UShiftQueries.WorldQuery(World, 33, plugin) != 34) return -32;
        ModuleStage = 5;
        return project.Score + plugin.Score + record.Score;
    }
}
'@

$files = [ordered]@{
    'Managed/AShiftModulesProbe.cs' = $source
    'Source/PowerShiftManaged/Public/ShiftReceiver.h' = @'
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ShiftReceiver.generated.h"

UCLASS(BlueprintType)
class POWERSHIFTMANAGED_API UShiftProbeRecord : public UObject
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Probe")
    int32 Score = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Probe")
    int32 Calls = 0;

    UFUNCTION(BlueprintCallable, Category = "Probe")
    int32 Charge(int32 Units) { ++Calls; return Score += 3 * Units; }

    UFUNCTION(BlueprintCallable, Category = "Probe", meta = (DeprecatedFunction, DeprecationMessage = "Use Charge"))
    int32 OldCharge(int32 Units) { return Charge(Units); }

#if WITH_EDITORONLY_DATA
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Probe")
    int32 EditorCount = 0;
#endif

    UFUNCTION()
    int32 NativeOnly() const { return Score; }
private:
    UPROPERTY()
    int32 InternalCount = 0;
};

UCLASS(BlueprintType)
class POWERSHIFTMANAGED_API AShiftReceiver : public AActor
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Probe")
    int32 Score = 0;

    UFUNCTION(BlueprintCallable, Category = "Probe")
    int32 Charge(int32 Units) { return Score += Units; }

    UFUNCTION(BlueprintCallable, Category = "Probe")
    UObject* GetRecord()
    {
        if (!Record)
            Record = NewObject<UShiftProbeRecord>(this);
        return Record.Get();
    }

    UFUNCTION(BlueprintCallable, Category = "Probe")
    UShiftProbeRecord* GetTypedRecord() const { return Record.Get(); }

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Probe")
    TObjectPtr<UShiftProbeRecord> Selected;

private:
    UPROPERTY(Transient)
    TObjectPtr<UShiftProbeRecord> Record;
};
'@
    'Plugins/ShiftPlugin/ShiftPlugin.uplugin' = @'
{
    "FileVersion": 3,
    "Version": 1,
    "VersionName": "1.0",
    "FriendlyName": "Shift Binding Test",
    "EnabledByDefault": true,
    "CanContainContent": false,
    "Modules": [
        { "Name": "ShiftPlugin", "Type": "Runtime", "LoadingPhase": "Default" }
    ]
}
'@
    'Plugins/ShiftPlugin/Source/ShiftPlugin/ShiftPlugin.Build.cs' = @'
using UnrealBuildTool;

public class ShiftPlugin : ModuleRules
{
    public ShiftPlugin(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
    }
}
'@
    'Plugins/ShiftPlugin/Source/ShiftPlugin/Private/ShiftPlugin.cpp' = @'
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, ShiftPlugin)
'@
    'Plugins/ShiftPlugin/Source/ShiftPlugin/Public/ShiftBeacon.h' = @'
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Components/ActorComponent.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "StructUtils/InstancedStruct.h"
#include "ShiftBeacon.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FShiftPulse, int32, Amount);
DECLARE_DYNAMIC_DELEGATE_RetVal_OneParam(int32, FShiftEvaluate, int32, Input);

UENUM(BlueprintType)
enum class EShiftRank : uint8
{
    Low = 0, Unused = 3 UMETA(Hidden), High = 7
};

UENUM(BlueprintType, Flags)
enum class EShiftChannel : uint8
{
    None = 0, Power = 1, Signal = 4
};
ENUM_CLASS_FLAGS(EShiftChannel)

USTRUCT(BlueprintType)
struct SHIFTPLUGIN_API FShiftReading
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite, Category = "Probe")
    EShiftChannel Channels = EShiftChannel::None;
    UPROPERTY(BlueprintReadWrite, Category = "Probe")
    FString Zone;
};

USTRUCT(BlueprintType)
struct SHIFTPLUGIN_API FShiftReading3D : public FShiftReading
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite, Category = "Probe")
    FInstancedStruct Detail;
};

USTRUCT(BlueprintType)
struct SHIFTPLUGIN_API FShiftSample
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite, Category = "Probe")
    EShiftRank Rank = EShiftRank::Low;
    UPROPERTY(BlueprintReadWrite, Category = "Probe")
    FString Label;
    UPROPERTY(BlueprintReadWrite, Category = "Probe")
    double Distance = 0;
    UPROPERTY(BlueprintReadWrite, Category = "Probe")
    TArray<int32> Changes;
    UPROPERTY(BlueprintReadWrite, Category = "Probe")
    int64 Key = 0;
};

UCLASS(BlueprintType, meta=(BlueprintSpawnableComponent))
class SHIFTPLUGIN_API UShiftRelay : public UActorComponent
{
    GENERATED_BODY()
public:
    UPROPERTY(BlueprintAssignable, Category = "Probe")
    FShiftPulse OnPulse;

    UFUNCTION(BlueprintCallable, Category = "Probe")
    void SendPulse(int32 Amount) { OnPulse.Broadcast(Amount); }

    UFUNCTION(BlueprintCallable, Category = "Probe")
    FShiftReading3D ReadZone(FShiftReading3D Input)
    {
        if (Input.Channels == (EShiftChannel::Power | EShiftChannel::Signal) && Input.Zone == TEXT("Lab"))
            if (auto* Position = Input.Detail.GetMutablePtr<FVector>())
            {
                Position->X += 5;
                Input.Channels = EShiftChannel::Signal;
                Input.Zone += TEXT("3D");
            }
        return Input;
    }

    UFUNCTION(BlueprintCallable, Category = "Probe")
    FInstancedStruct EchoDetail(const FInstancedStruct& Input) { return Input; }

    UPROPERTY(BlueprintReadWrite, Category = "Probe", meta=(BaseStruct="/Script/ShiftPlugin.ShiftReading"))
    FInstancedStruct ConstrainedDetail;

    UFUNCTION(BlueprintCallable, Category = "Probe")
    UShiftRelay* Echo(UShiftRelay* Component) { return Component; }

    UFUNCTION(BlueprintCallable, Category = "Probe")
    TArray<UShiftRelay*> RoundTripParts(const TArray<UShiftRelay*>& Parts) { return Parts; }

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Probe")
    int32 ValueCalls = 0;

    UFUNCTION(BlueprintCallable, Category = "Probe")
    int32 CountBytes(const TArray<uint8>& Data) { ++ValueCalls; return Data.Num(); }

    UFUNCTION(BlueprintCallable, Category = "Probe")
    TArray<FShiftSample> TransformSamples(const TMap<FName, FShiftSample>& Samples, UPARAM(ref) EShiftRank& Rank,
                                          TSet<FString>& Labels)
    {
        ++ValueCalls;
        const auto* First = Samples.Find(TEXT("First"));
        if (!First || Rank != EShiftRank::Low) return {};
        auto Result = *First;
        Rank = Result.Rank;
        Labels.Add(Result.Label);
        Labels.Add(TEXT("Second"));
        Result.Label += TEXT("!");
        Result.Distance += 0.125;
        Result.Changes.Add(4);
        ++Result.Key;
        return {Result};
    }

    UFUNCTION(BlueprintCallable, Category = "Probe")
    FString Relay(const FString& Message, UPARAM(ref) int32& Step, TArray<int32>& Values)
    {
        Values = {Step, Step + 1};
        ++Step;
        return Message + TEXT("!");
    }
};

UCLASS(BlueprintType)
class SHIFTPLUGIN_API AShiftBeacon : public AActor
{
    GENERATED_BODY()
public:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Probe")
    int32 EchoCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Probe")
    int32 Evaluations = 0;

    UFUNCTION(BlueprintCallable, Category = "Probe")
    FShiftEvaluate ForwardHandler(const FShiftEvaluate& Current) { return Current; }

    // UE 5.9's generated thunk makes a temporary FShiftEvaluate for each delegate pin.
    // Use the original FScriptDelegate references in the UE stack to test writeback.
    UFUNCTION(BlueprintCallable, CustomThunk, Category = "Probe")
    FShiftEvaluate Exchange(UPARAM(ref) FShiftEvaluate& Current, FShiftEvaluate& Saved);

    DECLARE_FUNCTION(execExchange)
    {
        P_GET_PROPERTY_REF(FDelegateProperty, Current);
        P_GET_PROPERTY_REF(FDelegateProperty, Saved);
        P_FINISH;
        P_NATIVE_BEGIN;
        Saved = Current;
        Current.Unbind();
        *static_cast<FShiftEvaluate*>(RESULT_PARAM) = FShiftEvaluate(Saved);
        P_NATIVE_END;
    }

    UFUNCTION(BlueprintCallable, Category = "Probe")
    FVector4 PackCoordinates(FVector2D UV, UPARAM(ref) FQuat& Rotation, FVector2D& Echoed)
    {
        const FVector4 Packed(UV.X, UV.Y, Rotation.X, Rotation.W);
        Rotation = FQuat::Identity;
        Echoed = UV;
        return Packed;
    }

    UFUNCTION(BlueprintCallable, Category = "Probe")
    int32 Evaluate(const FShiftEvaluate& Handler, int32 Input)
    {
        ++Evaluations;
        return Handler.IsBound() ? Handler.Execute(Input) : -1;
    }

    UFUNCTION(BlueprintCallable, Category = "Probe")
    AShiftBeacon* EchoBeacon(AShiftBeacon* Other) { ++EchoCount; return Other; }

    UFUNCTION(BlueprintCallable, Category = "Probe")
    TArray<AShiftBeacon*> RoundTripActors(const TArray<AShiftBeacon*>& Instances) { return Instances; }

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Probe")
    int32 Score = 0;

    UFUNCTION(BlueprintCallable, Category = "Probe")
    int32 Charge(int32 Units) { return Score += 2 * Units; }
};

UCLASS()
class SHIFTPLUGIN_API UShiftQueries : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable, Category = "Probe", meta=(WorldContext="CurrentWorld"))
    static int32 WorldQuery(int32 Seed, const UObject* CurrentWorld, AShiftBeacon* Beacon)
    {
        return Beacon && CurrentWorld && CurrentWorld->GetWorld() == Beacon->GetWorld() ? Seed + 1 : -1;
    }
};
'@
}

# Only the fixed paths above can be owned. Never traverse user-supplied locations from a saved manifest.
$stamp = "$game/out/ShiftModules.seed.json"
$folders = @('Plugins/ShiftPlugin/Source/ShiftPlugin/Private', 'Plugins/ShiftPlugin/Source/ShiftPlugin/Public',
    'Plugins/ShiftPlugin/Source/ShiftPlugin', 'Plugins/ShiftPlugin/Source', 'Plugins/ShiftPlugin',
    'Source/PowerShiftManaged/Public')
foreach ($directory in @('', 'out', 'Managed', 'Plugins', 'Source', 'Source/PowerShiftManaged') + $folders) {
    $item = Get-Item -LiteralPath "$game/$directory" -ErrorAction SilentlyContinue -Force
    if ($item -and (!$item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint))) {
        throw "Refusing to follow a redirected test directory $directory."
    }
}
function Write-ModuleFixture([string] $Path, [string] $Text) {
    [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($Path))
    $stream = [IO.File]::Open($Path, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::None)
    try {
        $bytes = [Text.Encoding]::UTF8.GetBytes($Text)
        $stream.Write($bytes, 0, $bytes.Length)
    } finally { $stream.Dispose() }
}

$expected = [ordered]@{}
foreach ($name in $files.Keys) {
    $bytes = [Text.Encoding]::UTF8.GetBytes($files[$name])
    $expected[$name] = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes))
}
if (![IO.File]::Exists($stamp)) {
    if ($Clean) { return }
    if (!$SeedOnly) { throw 'Run Test-ShiftModules.ps1 -SeedOnly before prepare.' }
    foreach ($name in $files.Keys) {
        if (Test-Path -LiteralPath "$game/$name") { throw "Refusing to replace $name." }
    }
    $owned = @($folders | Where-Object { ![IO.Directory]::Exists("$game/$_") })
    $manifest = [ordered]@{ project = $game; files = $expected; folders = $owned } | ConvertTo-Json -Depth 4
    Write-ModuleFixture $stamp $manifest
    foreach ($name in $files.Keys) { Write-ModuleFixture "$game/$name" $files[$name] }
}
$record = [IO.File]::ReadAllText($stamp) | ConvertFrom-Json -AsHashtable
if ($record.project -ne $game -or $record.files.Count -ne $expected.Count) { throw "Unexpected manifest $stamp." }
foreach ($name in $files.Keys) {
    if ($record.files[$name] -cne $expected[$name]) { throw "Unexpected manifest entry for $name." }
}
$kept = @()
foreach ($name in $files.Keys) {
    $path = "$game/$name"
    if ($Clean -and !(Test-Path -LiteralPath $path)) { continue }
    $item = Get-Item -LiteralPath $path -Force
    if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
        (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash -cne $expected[$name]) {
        if (!$Clean) { throw "Test input changed. Refusing to overwrite $name." }
        $kept += $name
        continue
    }
    if ($Clean) { Remove-Item -LiteralPath $path }
}
if ($Clean) {
    foreach ($name in $folders) {
        $dir = "$game/$name"
        if ($name -in $record.folders -and [IO.Directory]::Exists($dir) -and
            ![IO.Directory]::GetFileSystemEntries($dir).Length) { [IO.Directory]::Delete($dir) }
    }
    if ($kept.Count) { Write-Warning "Preserved changed test inputs: $($kept -join ', ')." }
    else { Remove-Item -LiteralPath $stamp }
    return
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftModules ShiftModulesProbe ShiftModules -Prepared:$Prepared
$bindings = [IO.File]::ReadAllText("$game/Intermediate/Bindings/OrbitBindings.g.cs")
$rank = [regex]::Match($bindings, '(?s)\benum EShiftRank : long\s*\{([^}]+)\}').Groups[1].Value
if ($rank -notmatch '\bLow = 0,' -or $rank -notmatch '\bHigh = 7,' -or $rank -match '\bUnused\b') {
    throw 'The native enum must keep declared values and exclude hidden entries.'
}
$recordProxy = [regex]::Match($bindings, '(?s)\bclass UShiftProbeRecordProxy\b.*?(?=\bclass \w+Proxy\b|\bnamespace |\z)').Value
if (!$recordProxy -or $recordProxy -match '\b(?:EditorCount|OldCharge)\b') {
    throw 'The project record proxy is missing or includes editor-only or deprecated members.'
}
$inputs = @("$game/PowerShiftManaged.uproject", "$game/Source/PowerShiftManaged/PowerShiftManaged.Build.cs",
    "$game/Content/PowerShift/Calibration.umap") + @($files.Keys | ForEach-Object { "$game/$_" })
function Assert-ShiftInventory {
    $directory = "$game/out/Bindings"
    $inventory = Get-Content -Raw -LiteralPath "$directory/inventory.json" | ConvertFrom-Json -AsHashtable
    $api = Get-Content -Raw -LiteralPath "$directory/coverage.json" | ConvertFrom-Json -AsHashtable
    if ($inventory.schema -cne $api.schema -or
        ![IO.File]::ReadAllText("$directory/index.html").Contains('href="inventory.html"') -or
        ![IO.File]::ReadAllText("$directory/inventory.html").Contains('href="index.html"')) {
        throw 'Missing or stale UHT inventory links.'
    }
    $expected = @{
        'PowerShiftManaged.UShiftProbeRecord.OldCharge.method' = '^skipped 已废弃'
        'PowerShiftManaged.UShiftProbeRecord.EditorCount.property' = '^skipped 条件编译'
        'PowerShiftManaged.UShiftProbeRecord.InternalCount.property' = '^skipped 非公开字段'
        'PowerShiftManaged.UShiftProbeRecord.NativeOnly.method' = '^skipped 方法未对蓝图公开'
        'PowerShiftManaged.UShiftProbeRecord.Charge.method' = '^automatic '
        'ShiftPlugin.UShiftRelay.ConstrainedDetail.property' = '^skipped '
        'ShiftPlugin.UShiftRelay.OnPulse.event' = '^automatic BlueprintAssignable'
        'Engine.UGameplayStatics.GetTimeSeconds.method' = '^automatic '
        'Engine.AActor.ReceiveActorBeginOverlap.method' = '^override Event'
    }
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    $counts = @{ automatic = 0; required = 0; override = 0; skipped = 0 }
    $runtime = $counts.Clone()
    foreach ($row in $inventory.methods) {
        $key = "$($row.module).$($row.owner).$($row.name).$($row.kind)"
        if (!$seen.Add($key) -or !$counts.ContainsKey($row.status) -or
            ($row.status -eq 'skipped' -and (!$row.reason -or $row.reason -match '未通过代理筛选'))) {
            throw "Invalid inventory row $key"
        }
        if ($expected.ContainsKey($key)) {
            if ("$($row.status) $($row.reason)" -notmatch $expected[$key]) { throw "Unexpected filter for $key" }
            if ($key -like 'PowerShiftManaged.UShiftProbeRecord.*' -and
                $row.publicRuntime -ne ($row.name -in 'Charge','NativeOnly')) { throw "Incorrect public scope for $key" }
            $expected.Remove($key)
        }
        if ($row.kind -in 'event','method','property') {
            $counts[$row.status]++
            if ($row.publicRuntime -isnot [bool] -or $row.publicRuntime -eq [bool]$row['runtimeExclusion']) {
                throw "Missing or contradictory scope information for $key"
            }
            if ($row.publicRuntime) { $runtime[$row.status]++ }
        } elseif ($row.ContainsKey('publicRuntime')) { throw "A type entered the member scope $key" }
    }
    $members = $inventory.members
    if ($expected.Count -or $members.exposed -ne ($counts.required + $counts.automatic) -or
        $members.overridesOnly -ne $counts.override -or $members.skipped -ne $counts.skipped -or
        $members.total -ne ($members.exposed + $counts.override + $counts.skipped) -or
        $members.total -ne ($inventory.modules.counts.total | Measure-Object -Sum).Sum) {
        throw "Invalid inventory counts or missing declarations $($expected.Keys)"
    }
    $visible = $inventory.publicRuntime
    if ($visible.total -le 0 -or $visible.total -ge $members.total -or
        $visible.exposed -ne ($runtime.required + $runtime.automatic) -or
        $visible.overridesOnly -ne $runtime.override -or $visible.skipped -ne $runtime.skipped -or
        $visible.total -ne ($visible.exposed + $runtime.override + $runtime.skipped) -or
        $visible.percent -ne [Math]::Round(100 * $visible.exposed / $visible.total, 2) -or
        $visible.total -ne ($inventory.modules.publicRuntime.total | Measure-Object -Sum).Sum -or
        $visible.total -ne ($inventory.publicKinds.counts.total | Measure-Object -Sum).Sum -or
        $visible.skipped -ne (($inventory.runtimeGaps | ForEach-Object { $_['count'] }) | Measure-Object -Sum).Sum -or
        ($members.total - $visible.total) -ne (($inventory.runtimeExclusions | ForEach-Object { $_['count'] }) | Measure-Object -Sum).Sum) {
        throw 'Incorrect public runtime coverage or unexplained gaps.'
    }
    Write-Host "Verified $($seen.Count) declarations including $($visible.total) public runtime members ($($visible.percent)% exposed)."
}
Assert-ShiftInventory
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe 'Native'
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'The project or a probe input changed.' }
Write-Host "Verified automatic project, plugin and Engine proxies in PIE. Reports are in $reports."
