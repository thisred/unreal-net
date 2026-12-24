#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Destination,
    [string] $Engine = (& "$PSScriptRoot/../CLI/DefaultEngine.ps1"),
    [switch] $CreateOnly
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$cli = "$PSScriptRoot/../../unreal-net.ps1"
$game = [IO.Path]::TrimEndingDirectorySeparator($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination))
if (Test-Path -LiteralPath $game) { throw "Expected a new directory: $game" }
$name = [IO.Path]::GetFileName($game)
if ($name -eq 'BindingProbeRuntime') { throw 'Choose a project name distinct from the fixture plugin.' }
& $cli init $game -Engine $Engine

# A real dependency from the game's public API to an enabled project plugin.
# Neither module references the bridge or supplies a managed binding manifest.
$project = "$game/$name.uproject"
$descriptor = Get-Content -LiteralPath $project -Raw | ConvertFrom-Json
$descriptor.Plugins += [pscustomobject]@{ Name = 'BindingProbeRuntime'; Enabled = $true }
$descriptor | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $project -Encoding utf8NoBOM
$plugin = "$game/Plugins/BindingProbeRuntime"
$module = "$plugin/Source/BindingProbeRuntime"
$source = "$game/Source/$name"
foreach ($directory in "$module/Public", "$module/Private", "$source/Public") {
    [IO.Directory]::CreateDirectory($directory) | Out-Null
}
@'
{
    "FileVersion": 3,
    "Version": 1,
    "VersionName": "1.0",
    "FriendlyName": "Binding Probe Runtime",
    "Modules": [
        { "Name": "BindingProbeRuntime", "Type": "Runtime", "LoadingPhase": "Default" }
    ]
}
'@ | Set-Content -LiteralPath "$plugin/BindingProbeRuntime.uplugin" -Encoding utf8NoBOM
@'
using UnrealBuildTool;

public class BindingProbeRuntime : ModuleRules
{
    public BindingProbeRuntime(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
    }
}
'@ | Set-Content -LiteralPath "$module/BindingProbeRuntime.Build.cs" -Encoding utf8NoBOM
@'
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, BindingProbeRuntime)
'@ | Set-Content -LiteralPath "$module/Private/BindingProbeRuntime.cpp" -Encoding utf8NoBOM
@'
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "ProbeBaseComponent.generated.h"

UCLASS()
class BINDINGPROBERUNTIME_API UProbeMathLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintPure, Category="Probe")
    static int32 Offset(int32 Value, int32 Delta) { return Value + Delta; }

    UFUNCTION(BlueprintCallable, Category="Probe", meta=(BlueprintInternalUseOnly="true"))
    static void HiddenHelper() {}
};

UCLASS(meta=(BlueprintSpawnableComponent))
class BINDINGPROBERUNTIME_API UProbeBaseComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UPROPERTY(BlueprintReadWrite, Category="Probe", meta=(ClampMin="0", ClampMax="10"))
    int32 Counter = 0;

    UPROPERTY(BlueprintReadWrite, Category="Probe")
    uint8 bLatched : 1;

    UPROPERTY(BlueprintReadOnly, Category="Probe")
    int32 ProbeSeed = 37;

    UFUNCTION(BlueprintCallable, Category="Probe")
    int32 Increment(int32 Delta) { Counter += Delta; return Counter; }
};
'@ | Set-Content -LiteralPath "$module/Public/ProbeBaseComponent.h" -Encoding utf8NoBOM
$rules = "$source/$name.Build.cs"
$text = [IO.File]::ReadAllText($rules)
$anchor = 'PublicDependencyModuleNames.AddRange('
if (!$text.Contains($anchor)) { throw "Missing public dependencies in $rules." }
$dependency = 'PublicDependencyModuleNames.Add("BindingProbeRuntime");'
[IO.File]::WriteAllText($rules, $text.Replace($anchor, "$dependency`n        $anchor"))
@"
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Engine/DataTable.h"
#include "ProbeBaseComponent.h"
#include "ProbeDerivedComponent.generated.h"

UCLASS()
class $($name.ToUpperInvariant())_API UProbeGameLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable, Category="Probe")
    static FVector MovePoint(FVector Point, double Distance) { return Point + FVector(Distance, 0, 0); }
};

UCLASS()
class UProbePrimaryAsset : public UPrimaryDataAsset
{
    GENERATED_BODY()
};

UCLASS(meta=(BlueprintSpawnableComponent))
class $($name.ToUpperInvariant())_API UProbeDerivedComponent : public UProbeBaseComponent
{
    GENERATED_BODY()

public:
    UPROPERTY(BlueprintReadWrite, Category="Probe", meta=(ClampMin="0.0", ClampMax="1.0"))
    float Ratio = 0.0f;

    UPROPERTY(BlueprintReadWrite, Category="Probe")
    bool bProbeReady = true;

    UFUNCTION(BlueprintCallable, Category="Probe")
    bool IsProbeReady() const { return bProbeReady && bLatched; }

    UFUNCTION(BlueprintCallable, Category="Probe")
    FVector ScaleProbe(FName Label, const FVector& Point, float Factor, bool bEnabled) const
    {
        return bEnabled && Label == TEXT("Probe") ? Point * Factor : FVector::ZeroVector;
    }

    UFUNCTION(BlueprintCallable, Category="Probe")
    void SetProbeRatio(float Value) { Ratio = Value; }

    UFUNCTION(BlueprintCallable, Category="Probe")
    void UnsupportedArray(const TArray<float>& Values) {}

    // The temporary project has no binary assets. Exercise the streaming cache
    // with native objects held by this component during the test.
    UPROPERTY()
    TObjectPtr<UProbePrimaryAsset> Primary;

    UPROPERTY()
    TObjectPtr<UDataTable> Table;

    UFUNCTION(BlueprintCallable, Category="Probe")
    void PrepareTestAssets()
    {
        Primary = FindObject<UProbePrimaryAsset>(nullptr, TEXT("/Game/Probe/Primary.Primary"));
        Table = FindObject<UDataTable>(nullptr, TEXT("/Game/Probe/Rows.Rows"));
        if (!Primary) Primary = NewObject<UProbePrimaryAsset>(CreatePackage(TEXT("/Game/Probe/Primary")), TEXT("Primary"), RF_Public);
        if (!Table) Table = NewObject<UDataTable>(CreatePackage(TEXT("/Game/Probe/Rows")), TEXT("Rows"), RF_Public);
        Table->RowStruct = FTableRowBase::StaticStruct();
    }
};
"@ | Set-Content -LiteralPath "$source/Public/ProbeDerivedComponent.h" -Encoding utf8NoBOM

# The template logs exceptions to Beacon.csv. Only move the actor after the module
# checks pass, so PlayReload validates both DLL changes and a fresh PIE world.
$beacon = "$game/Managed/A${name}Beacon.cs"
$text = [IO.File]::ReadAllText($beacon)
$hook = 'await World.NextFrameAsync();'
if ($text.Split($hook, [StringSplitOptions]::None).Length -ne 2) { throw "Expected one frame wait in $beacon." }
[IO.File]::WriteAllText($beacon, $text.Replace($hook, "$hook`n            await ModuleProbe.VerifyAsync(this);"))
@"
using Orbit.Bindings;

namespace $name;

internal static class ModuleProbe
{
    internal static async Task VerifyAsync(A${name}Beacon beacon)
    {
        int visit = beacon.DistanceMoved switch
        {
            0 => 0, 10 => 1, 35 => 2,
            _ => throw new InvalidOperationException("Unexpected Beacon state.")
        };
        var probe = visit == 0 ? beacon.AddComponent<UProbeDerivedComponent>() :
            beacon.GetComponent<UProbeDerivedComponent>() ?? throw new InvalidOperationException("Missing component after reload.");
        var parent = beacon.GetComponent<UProbeBaseComponent>();
        if (UProbeMathLibrary.Offset(beacon.World, visit, 5) != visit + 5 ||
            UProbeGameLibrary.MovePoint(beacon.World, new FVector(1, 2, 3), 2) != new FVector(3, 2, 3) ||
            typeof(UProbeMathLibrary).GetMethod("HiddenHelper") != null)
            throw new InvalidOperationException("Plugin or project Blueprint library dispatch failed.");
        if (parent is null || !ReferenceEquals(parent, probe) || !ReferenceEquals(beacon.GetComponent<UProbeDerivedComponent>(), probe))
            throw new InvalidOperationException("Component identity differs across module boundaries.");
        if (probe.ProbeSeed != 37 || typeof(UProbeBaseComponent).GetProperty(nameof(UProbeBaseComponent.ProbeSeed)) is not { CanWrite: false })
            throw new InvalidOperationException("Invalid read-only property.");
        if (probe.Counter != visit || probe.Ratio != visit * 0.25f ||
            probe.bLatched != (visit % 2 == 1) || probe.bProbeReady != (visit % 2 == 0))
            throw new InvalidOperationException("Unexpected initial or restored component state.");

        parent.Counter = 0;
        if (parent.Increment(visit + 1) != visit + 1 || probe.IsProbeReady())
            throw new InvalidOperationException("Invalid method dispatch across component modules.");
        parent.bLatched = true;
        probe.bProbeReady = true;
        if (!probe.IsProbeReady() || probe.ScaleProbe("Probe", new FVector(1, 2, 3), 2, true) != new FVector(2, 4, 6) ||
            probe.ScaleProbe("Other", new FVector(1, 2, 3), 2, true) != default ||
            typeof(UProbeDerivedComponent).GetMethod("UnsupportedArray") != null)
            throw new InvalidOperationException("Invalid reflected signature or structure conversion.");
        parent.bLatched = visit % 2 == 0;
        probe.Ratio = 1;
        probe.SetProbeRatio((visit + 1) * 0.25f);
        probe.bProbeReady = visit % 2 == 1;
        Reject(() => probe.Counter = -1);
        Reject(() => probe.Counter = 11);
        Reject(() => probe.Ratio = -0.25f);
        Reject(() => probe.Ratio = 1.25f);
        Reject(() => probe.Ratio = float.NaN);
        if (probe.Counter != visit + 1 || probe.Ratio != (visit + 1) * 0.25f ||
            probe.bLatched != (visit % 2 == 0) || probe.bProbeReady != (visit % 2 == 1))
            throw new InvalidOperationException("Component property round trip failed.");

        probe.PrepareTestAssets();
        var asset = await beacon.World.LoadAsync<UObject>("/Game/Probe/Primary");
        if (asset is not UPrimaryDataAsset || asset.GetClassPath() != "/Script/$name.ProbePrimaryAsset" ||
            !ReferenceEquals(asset, await beacon.World.LoadAsync<UDataAsset>(asset.GetPathName())) ||
            !ReferenceEquals(asset, await beacon.World.LoadAsync<UPrimaryDataAsset>(asset.GetPathName())))
            throw new InvalidOperationException("Primary asset type or proxy mismatch.");
        var rows = await beacon.World.LoadAsync<UDataTable>("/Game/Probe/Rows");
        if (rows.GetClassPath() != "/Script/Engine.DataTable" ||
            !ReferenceEquals(rows, await beacon.World.LoadAsync<UObject>(rows.GetPathName())))
            throw new InvalidOperationException("Data table type or proxy mismatch.");
    }

    private static void Reject(Action assign)
    {
        try { assign(); }
        catch (ArgumentOutOfRangeException) { return; }
        throw new InvalidOperationException("Invalid component property value accepted.");
    }
}
"@ | Set-Content -LiteralPath "$game/Managed/ModuleProbe.cs" -Encoding utf8NoBOM
if ($CreateOnly) { return $game }

& $cli prepare $game -Engine $Engine
if (Test-Path -LiteralPath "$game/Managed/Api.json") { throw 'Expected automatic bindings without Managed/Api.json.' }
$coverage = (Get-Content -LiteralPath "$game/out/Bindings/coverage.json" -Raw | ConvertFrom-Json).methods
foreach ($row in $coverage) {
    if (($row.owner -eq 'USynthComponentMonoWaveTable' -and
         $row.name -in 'RefreshWaveTable','RefreshAllWaveTables','SetCurveTangent','SetCurveValue') -or
        ($row.owner -eq 'UPaperTileMapComponent' -and $row.name -in 'ResizeMap','CreateNewTileMap') -or
        ($row.owner -in 'UWaterBodyComponent','UWaterBodyRiverComponent' -and $row.name -like 'Set*AtSplineInputKey')) {
        if ($row.status -ne 'skipped' -or !$row.reason -or $null -ne $row.slot) {
            throw "Missing precondition guard on $($row.owner).$($row.name)."
        }
    }
}
$test = 'UnrealNet.Editor.PlayReload'
$report = "$game/out/ModuleBindings"
$log = "$report.log"
$flags = @($project, '-unattended', '-nop4', '-nosound', '-NullRHI', '-NoSplash', '-NoAutoSave', '-NoLiveCoding',
    "-ExecCmds=Automation RunTests $test", '-TestExit=Automation Test Queue Empty', "-ReportExportPath=$report",
    '-stdout', '-FullStdOutLogOutput')
& "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" @flags *> $log
if ($LASTEXITCODE -or ![IO.File]::Exists("$report/index.json")) { throw "PIE did not complete. Inspect $log." }
$results = Get-Content -LiteralPath "$report/index.json" -Raw | ConvertFrom-Json
$run = @($results.tests | Where-Object fullTestPath -EQ $test)
$trace = "$game/Binaries/UnrealNet/Win64/Beacon.csv"
if ($run.Count -ne 1 -or $run[0].state -ne 'Success' -or $run[0].errors -or $run[0].warnings) {
    throw "PIE failed. Inspect $trace and $log."
}
$rows = @(Get-Content -LiteralPath $trace | ConvertFrom-Csv -Header PID,Phase,Version,Actor,Class,Start,End,BeforeX,AfterX,Distance)
if ($rows.Count -ne 4 -or ($rows.Distance -join ',') -cne '10,35,45,10' -or ($rows.Version -join ',') -cne '1,2,1,1') {
    throw "Incomplete PIE reload and restart. Inspect $trace."
}
Write-Host "PASS project and plugin components across V1 -> V2 -> V1 and a PIE restart. Report at $report/index.json"
