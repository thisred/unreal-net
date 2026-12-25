#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"

#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Engine/TargetPoint.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

namespace UnrealNetShiftStress
{
// Resolve exactly the integer pins the harness writes. Reuse the parameter buffer so
// the timed loop exercises ProcessEvent and the bridge without per-call reflection lookup.
struct FCall
{
    UFunction* Method = nullptr;
    const FIntProperty* Sample = nullptr;
    const FIntProperty* Salt = nullptr;
    const FIntProperty* Result = nullptr;
    TUniquePtr<FStructOnScope> Args;

    bool Bind(AActor& Owner, FName Name, bool bFramed = false)
    {
        Method = Owner.FindFunction(Name);
        if (!Method || !Method->HasAllFunctionFlags(FUNC_Native | FUNC_BlueprintCallable))
            return false;
        Sample = FindFProperty<FIntProperty>(Method, TEXT("Sample"));
        Salt = FindFProperty<FIntProperty>(Method, TEXT("Salt"));
        Result = FindFProperty<FIntProperty>(Method, TEXT("ReturnValue"));
        Args = MakeUnique<FStructOnScope>(Method);
        return Sample && Result && (Salt != nullptr) == bFramed && Method->NumParms == (bFramed ? 3 : 2);
    }

    int32 Run(AActor& Owner, int32 Value)
    {
        void* Data = Args->GetStructMemory();
        Sample->SetPropertyValue_InContainer(Data, Value);
        if (Salt)
            Salt->SetPropertyValue_InContainer(Data, Value + 11);
        Result->SetPropertyValue_InContainer(Data, MIN_int32);
        Owner.ProcessEvent(Method, Data);
        return Result->GetPropertyValue_InContainer(Data);
    }
};

// All three paths observe the same target points, in the same order, in one uninterrupted PIE frame.
constexpr int32 PointCount = 128;
constexpr int32 Passes = 512;

FORCENOINLINE int32 NativePositions(const TArray<AActor*>& Points)
{
    FVector Output[PointCount];
    for (int32 J = 0; J < PointCount; ++J) Output[J] = Points[J]->K2_GetActorLocation();
    int32 Sum = 0;
    for (const FVector& P : Output) Sum += int32(P.X + 2 * P.Y + 3 * P.Z);
    return Sum;
}

bool ComparePositions(AActor& Owner, double (&Median)[3])
{
    FCall Work;
    if (!Work.Bind(Owner, TEXT("MeasurePositions")) || Work.Run(Owner, 0) != PointCount) return false;
    TArray<AActor*> Points;
    Points.SetNumZeroed(PointCount);
    for (TActorIterator<ATargetPoint> It(Owner.GetWorld()); It; ++It)
    {
        const FVector P = It->GetActorLocation();
        if (P.Y == 137 && P.Z == 513 && P.X >= 1 && P.X <= PointCount && int32(P.X) == P.X)
        {
            if (Points[int32(P.X) - 1]) return false;
            Points[int32(P.X) - 1] = *It;
        }
    }
    if (Points.Contains(nullptr)) return false;
    const int32 Expected = NativePositions(Points) * Passes;
    TArray<double> Samples[3];
    for (int32 Round = 0; Round < 12; ++Round)
        for (int32 Test = 0; Test < 3; ++Test)
        {
            const int32 Mode = (Round + Test) % 3;
            const double Start = FPlatformTime::Seconds();
            int32 Sum = 0;
            if (Mode == 0)
            {
                for (int32 I = 0; I < Passes; ++I) Sum += NativePositions(Points);
            }
            else Sum = Work.Run(Owner, Mode == 1 ? -Passes : Passes);
            const double Elapsed = FPlatformTime::Seconds() - Start;
            if (Sum != Expected) return false;
            if (Round >= 3) Samples[Mode].Add(Elapsed * 1.e9 / (PointCount * Passes));
        }
    for (int32 Mode = 0; Mode < 3; ++Mode)
    {
        Samples[Mode].Sort();
        Median[Mode] = Samples[Mode][4];
    }
    return true;
}

struct FMeasurement
{
    int32 Calls = 0;
    int64 ManagedBytes = 0;
    double Seconds = 0;

    FString Batch(AActor& Owner, FCall& Work, FCall& Meter, int32 Count)
    {
        if (Meter.Run(Owner, 0) != 0)
            return TEXT("Could not start the managed allocation counter.");
        const double Start = FPlatformTime::Seconds();
        for (int32 Index = 0; Index < Count; ++Index)
        {
            ++Calls;
            const int32 Actual = Work.Run(Owner, Calls);
            if (Actual != Calls)
                return FString::Printf(TEXT("%s returned %d instead of %d."), *Work.Method->GetName(), Actual, Calls);
        }
        Seconds += FPlatformTime::Seconds() - Start;
        const int32 Allocated = Meter.Run(Owner, 1);
        if (Allocated < 0)
            return TEXT("Managed allocation counter moved backwards.");
        ManagedBytes += Allocated;
        return {};
    }

    void Write(FJsonObject& Data, const FString& Prefix) const
    {
        Data.SetNumberField(Prefix + TEXT("Calls"), Calls);
        Data.SetNumberField(Prefix + TEXT("ManagedBytes"), double(ManagedBytes));
        Data.SetNumberField(Prefix + TEXT("Seconds"), Seconds);
    }
};

struct FRound
{
    FCall ScalarCall, FrameCall, Meter, Arm, Clear;
    FMeasurement Scalar, Frame;
    double Median[3] = {};
    TWeakObjectPtr<AActor> Probe;
    int32 Collections = 0;
    double GcSeconds = 0;
    double NextCollection = 0;
    double Start = 0;
    double StartMemory = 0;

    bool Bind(AActor& Owner)
    {
        Probe = &Owner;
        if (!ComparePositions(Owner, Median)) return false;
        StartMemory = double(FPlatformMemory::GetStats().UsedPhysical);
        Start = FPlatformTime::Seconds();
        return ScalarCall.Bind(Owner, TEXT("StressScalar")) && FrameCall.Bind(Owner, TEXT("StressFrame"), true) &&
               Meter.Bind(Owner, TEXT("MarkAllocation")) && Arm.Bind(Owner, TEXT("ArmWeak")) &&
               Clear.Bind(Owner, TEXT("ClearWeak"));
    }

    bool CheckContainers(AActor& Owner) const
    {
        UClass* Type = Owner.GetClass();
        const auto* Pulses = FindFProperty<FIntProperty>(Type, TEXT("ScalarPulses"));
        const auto* Items = FindFProperty<FArrayProperty>(Type, TEXT("StressItems"));
        const auto* Map = FindFProperty<FMapProperty>(Type, TEXT("StressMap"));
        const auto* Flags = FindFProperty<FSetProperty>(Type, TEXT("StressFlags"));
        if (!Pulses || Pulses->GetPropertyValue_InContainer(&Owner) != Scalar.Calls ||
            !Items || !CastField<FIntProperty>(Items->Inner) || !Map || !CastField<FIntProperty>(Map->KeyProp) ||
            !CastField<FIntProperty>(Map->ValueProp) || !Flags || !CastField<FIntProperty>(Flags->ElementProp))
            return false;
        const auto& Values = *Items->ContainerPtrToValuePtr<TArray<int32>>(&Owner);
        const auto& Entries = *Map->ContainerPtrToValuePtr<TMap<int32, int32>>(&Owner);
        const auto& Tags = *Flags->ContainerPtrToValuePtr<TSet<int32>>(&Owner);
        const int32 Sample = Frame.Calls;
        const int32 Salt = Sample + 11;
        const int32 Proof = Sample + Salt;
        return Values.Num() == 3 && Values[0] == Salt && Values[1] == Sample && Values[2] == Proof &&
               Entries.Num() == 1 && Entries.FindRef(Sample) == Proof &&
               Tags.Num() == 2 && Tags.Contains(Sample) && Tags.Contains(Salt);
    }

    FString Collect(AActor& Owner)
    {
        const auto* Ref = FindFProperty<FWeakObjectProperty>(Owner.GetClass(), TEXT("StressRef"));
        ++Collections;
        if (!Ref || Ref->PropertyClass != UObject::StaticClass() || Arm.Run(Owner, Collections) != Collections)
            return TEXT("Managed weak handle could not be armed or a retired handle was reused.");
        const FWeakObjectPtr Token = Ref->GetPropertyValue_InContainer(&Owner);
        const auto* Generation = Token.IsValid() ? FindFProperty<FIntProperty>(Token.Get()->GetClass(), TEXT("Generation")) : nullptr;
        if (!Generation || Generation->GetPropertyValue_InContainer(Token.Get()) != Collections)
            return TEXT("Native weak reference resolved to the wrong temporary object.");
        const double Before = FPlatformTime::Seconds();
        CollectGarbage(RF_NoFlags, true);
        GcSeconds += FPlatformTime::Seconds() - Before;
        if (!Probe.IsValid() || !Token.IsStale() || Ref->GetPropertyValue_InContainer(&Owner).IsValid() ||
            Clear.Run(Owner, Collections) != Collections || !Ref->GetPropertyValue_InContainer(&Owner).IsExplicitlyNull())
            return TEXT("Native or managed weak reference failed the collection/clear cycle.");
        NextCollection = FPlatformTime::Seconds() + 2.0;
        return {};
    }

    bool Report(FAutomationTestBase& Test, int32 Number) const
    {
        auto Data = MakeShared<FJsonObject>();
        Data->SetNumberField(TEXT("round"), Number);
        Data->SetNumberField(TEXT("elapsedSeconds"), FPlatformTime::Seconds() - Start);
        Data->SetNumberField(TEXT("weakCollections"), Collections);
        Data->SetNumberField(TEXT("ueGcSeconds"), GcSeconds);
        Data->SetNumberField(TEXT("processStartBytes"), StartMemory);
        Data->SetNumberField(TEXT("processEndBytes"), double(FPlatformMemory::GetStats().UsedPhysical));
        Data->SetNumberField(TEXT("nativePositionNs"), Median[0]);
        Data->SetNumberField(TEXT("scalarPositionNs"), Median[1]);
        Data->SetNumberField(TEXT("batchPositionNs"), Median[2]);
        Scalar.Write(*Data, TEXT("scalar"));
        Frame.Write(*Data, TEXT("frame"));
        FString Json;
        if (!FJsonSerializer::Serialize(Data, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json)))
            return false;
        Test.AddInfo(FString(TEXT("ShiftStressMetrics ")) + Json);
        return true;
    }
};

class FCheck final : public IAutomationLatentCommand
{
    enum class EStage { Start, Bind, Exercise, Stop };
    EStage Stage = EStage::Start;
    FAutomationTestBase& Test;
    const int32 Rounds;
    const double Duration;
    int32 Number = 1;
    FRound Current;
    double Deadline = FPlatformTime::Seconds() + 120.0;

    bool Fail(const FString& Reason)
    {
        Test.AddError(FString::Printf(TEXT("ShiftStress round %d stage %d: %s"), Number, int32(Stage), *Reason));
        if (GEditor->IsPlaySessionInProgress())
            FEndPlayMapCommand().Update();
        return true;
    }

  public:
    FCheck(FAutomationTestBase& InTest, int32 InSeconds, int32 InRounds)
        : Test(InTest), Rounds(InRounds), Duration(double(InSeconds) / InRounds) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out waiting for PIE."));
        if (Stage == EStage::Stop)
        {
            if (GEditor->PlayWorld || GEditor->IsPlaySessionInProgress())
                return false;
            if (Current.Probe.IsValid())
                return Fail(TEXT("A previous session retained the probe."));
            if (Number == Rounds)
            {
                Test.AddInfo(TEXT("Verified ShiftStress Native."));
                return true;
            }
            ++Number;
            Current = FRound{};
            Deadline = FPlatformTime::Seconds() + 120.0;
            FStartPIECommand(false).Update();
            Stage = EStage::Start;
            return false;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay())
            return Stage == EStage::Start ? false : Fail(TEXT("Lost the active PIE world."));
        if (Stage == EStage::Start)
        {
            UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftStressProbe"));
            if (!Type || !Type->IsChildOf<AActor>() || !Type->HasAnyClassFlags(CLASS_Native))
                return Fail(TEXT("Missing prepared AShiftStressProbe."));
            FActorSpawnParameters Params;
            Params.ObjectFlags = RF_Transient;
            Current.Probe = World->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params);
            Stage = EStage::Bind;
            return false;
        }
        auto* Owner = Current.Probe.Get();
        if (!Owner || Owner->GetWorld() != World)
            return Fail(TEXT("Could not keep the transient probe in the current PIE session."));
        if (Stage == EStage::Bind)
        {
            const auto* Ready = FindFProperty<FIntProperty>(Owner->GetClass(), TEXT("StressStage"));
            if (Ready && Ready->GetPropertyValue_InContainer(Owner) == 0)
                return false;
            if (!Ready || Ready->GetPropertyValue_InContainer(Owner) != 1 || !Current.Bind(*Owner))
                return Fail(TEXT("Wrong managed startup state or reflected signature."));
            Stage = EStage::Exercise;
            Deadline = Current.Start + Duration + 120.0;
        }

        // Yield between bounded batches. UE keeps ticking, pumping assets and sweeping dead handles.
        FString Error = Current.Scalar.Batch(*Owner, Current.ScalarCall, Current.Meter, 512);
        if (Error.IsEmpty())
            Error = Current.Frame.Batch(*Owner, Current.FrameCall, Current.Meter, 32);
        if (!Error.IsEmpty())
            return Fail(Error);
        if (!Current.CheckContainers(*Owner))
            return Fail(TEXT("UE property storage differs from the managed frame result."));
        const double Now = FPlatformTime::Seconds();
        const bool bDone = Now - Current.Start >= Duration;
        if (Now >= Current.NextCollection || bDone)
        {
            Error = Current.Collect(*Owner);
            if (!Error.IsEmpty())
                return Fail(Error);
        }
        if (!bDone || Current.Collections < 2)
            return false;
        if (!Current.Report(Test, Number))
            return Fail(TEXT("Could not serialize timing data."));
        FEndPlayMapCommand().Update();
        Deadline = FPlatformTime::Seconds() + 120.0;
        Stage = EStage::Stop;
        return false;
    }
};
} // namespace UnrealNetShiftStress

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftStressTest, "UnrealNet.Editor.ShiftStress",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftStressTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftStress="), Mode))
    {
        AddInfo(TEXT("Skipped. Run Test-ShiftStress.ps1 with a temporary PowerShiftManaged project."));
        return true;
    }
    const int32 Seconds = FCString::Atoi(*FPlatformMisc::GetEnvironmentVariable(TEXT("UNREALNET_STRESS_SECONDS")));
    const int32 Rounds = FCString::Atoi(*FPlatformMisc::GetEnvironmentVariable(TEXT("UNREALNET_STRESS_ROUNDS")));
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (Mode != TEXT("Native") || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftStressProbe.cs")) ||
        Rounds < 2 || Rounds > 20 || Seconds < 2 * Rounds || Seconds > 1800 ||
        FPlatformMisc::GetEnvironmentVariable(TEXT("UNREALNET_STRESS_TRACE")).IsEmpty())
    {
        AddError(TEXT("Start Test-ShiftStress.ps1 -Prepared in a clean temporary PowerShiftManaged project."));
        return false;
    }
    constexpr TCHAR MapPath[] = TEXT("/Game/PowerShift/Calibration");
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!World || World->GetOutermost()->GetName() != MapPath)
    {
        const FString File = FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
        World = UEditorLoadingAndSavingUtils::LoadMap(File);
    }
    if (!World || World->GetOutermost()->GetName() != MapPath)
    {
        AddError(TEXT("Could not open the original PowerShift Calibration map."));
        return false;
    }
    FStartPIECommand(false).Update();
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftStress::FCheck(*this, Seconds, Rounds));
    return true;
}

#endif
