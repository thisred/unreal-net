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
using Orbit.Bindings;
using Orbit.Contracts;
using Orbit.Bindings.Native.PowerShiftManaged;
using Orbit.Bindings.Native.ShiftPlugin;

namespace PowerShiftManaged;

[BlueprintProxy("/Script/ShiftPlugin.ShiftRelay")]
public sealed partial class ShiftRelayView : BlueprintProxy
{
    [BlueprintMember] public partial string Relay(string message, ref int step, out int[] values);
    [BlueprintMember] public partial UShiftRelay? Echo(UShiftRelay? component);
}

[BlueprintProxy("/Script/ShiftPlugin.ShiftBeacon")]
public sealed partial class WrongBeaconView : BlueprintProxy
{
    [BlueprintMember("EchoBeacon")] public partial AShiftBeaconProxy? Wrong(AShiftReceiverProxy? other);
}

[UClass]
public sealed partial class AShiftModulesProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int ModuleStage { get; set; }
    public override void BeginPlay() => ModuleStage = 1;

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
        var project = new AShiftReceiverProxy(receiver);
        var plugin = new AShiftBeaconProxy(beacon);
        if (project.Score != 0 || plugin.Score != 0) return -3;
        project.Score = 10;
        plugin.Score = 20;
        if (project.Charge(7) != 17 || project.Score != 17 || plugin.Charge(7) != 34 || plugin.Score != 34)
            return -4;
        ModuleStage = 4;
        var target = project.GetRecord();
        if (target == null) return -5;
        var record = new UShiftRecordProxy(target);
        record.Score = 30;
        if (record.Charge(7) != 51 || record.Score != 51 || record.Calls != 1) return -6;
        var relay = AddComponent<UShiftRelay>();
        int step = 3;
        if (relay.Relay("原生", ref step, out var a) != "原生!" || step != 4 || a is not [3, 4]) return -7;
        if (new ShiftRelayView(relay).Relay("代理", ref step, out var b) != "代理!" ||
            step != 5 || b is not [4, 5]) return -8;
        if (project.GetTypedRecord()?.Target != target || project.GetTypedRecord()?.Score != 51) return -9;
        project.Selected = record;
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
class POWERSHIFTMANAGED_API UShiftRecord : public UObject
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
            Record = NewObject<UShiftRecord>(this);
        return Record.Get();
    }

    UFUNCTION(BlueprintCallable, Category = "Probe")
    UShiftRecord* GetTypedRecord() const { return Record.Get(); }

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Probe")
    TObjectPtr<UShiftRecord> Selected;

private:
    UPROPERTY(Transient)
    TObjectPtr<UShiftRecord> Record;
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
#include "ShiftBeacon.generated.h"

UCLASS(BlueprintType, meta=(BlueprintSpawnableComponent))
class SHIFTPLUGIN_API UShiftRelay : public UActorComponent
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable, Category = "Probe")
    UShiftRelay* Echo(UShiftRelay* Component) { return Component; }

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

    UFUNCTION(BlueprintCallable, Category = "Probe")
    AShiftBeacon* EchoBeacon(AShiftBeacon* Other) { ++EchoCount; return Other; }

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Probe")
    int32 Score = 0;

    UFUNCTION(BlueprintCallable, Category = "Probe")
    int32 Charge(int32 Units) { return Score += 2 * Units; }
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
$recordProxy = [regex]::Match($bindings, '(?s)\bclass UShiftRecordProxy\b.*?(?=\bclass \w+Proxy\b|\bnamespace |\z)').Value
if (!$recordProxy -or $recordProxy -match '\b(?:EditorCount|OldCharge)\b') {
    throw 'The project record proxy is missing or includes editor-only or deprecated members.'
}
$inputs = @("$game/PowerShiftManaged.uproject", "$game/Source/PowerShiftManaged/PowerShiftManaged.Build.cs",
    "$game/Content/PowerShift/Calibration.umap") + @($files.Keys | ForEach-Object { "$game/$_" })
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe 'Native'
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'The project or a probe input changed.' }
Write-Host "Verified automatic project, plugin and Engine proxies in PIE. Reports are in $reports."
