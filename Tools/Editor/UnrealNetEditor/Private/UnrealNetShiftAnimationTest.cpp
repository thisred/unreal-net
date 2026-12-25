#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "GameFramework/Character.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StructOnScope.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftAnimation
{
static UAnimMontage* MakePulse(USkeletalMeshComponent& Mesh, UClass* NotifyClass)
{
    auto* Asset = Mesh.GetSkeletalMeshAsset();
    if (!Asset || !Asset->GetSkeleton()) return nullptr;
    UAnimSequence* Sequence = NewObject<UAnimSequence>(GetTransientPackage(), NAME_None, RF_Transient);
    Sequence->SetSkeleton(Asset->GetSkeleton());
    auto& Controller = Sequence->GetController();
    Controller.InitializeModel();
    Controller.SetFrameRate(FFrameRate(30, 1), false);
    Controller.SetNumberOfFrames(FFrameNumber(30), false);
    Controller.NotifyPopulated();
    UAnimMontage* Montage = UAnimMontage::CreateSlotAnimationAsDynamicMontage(Sequence, TEXT("DefaultSlot"), 0.f, 0.f);
    if (!Montage) return nullptr;
    auto& Pulse = Montage->Notifies.AddDefaulted_GetRef();
    Pulse.Notify = NewObject<UAnimNotify>(Montage, NotifyClass, NAME_None, RF_Transient);
    Pulse.NotifyName = TEXT("ShiftPulse");
    Pulse.Link(Montage, .1f);
    UClass* State = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftPulseWindow"));
    if (!State || !State->IsChildOf<UAnimNotifyState>()) return nullptr;
    auto& Window = Montage->Notifies.AddDefaulted_GetRef();
    Window.NotifyStateClass = NewObject<UAnimNotifyState>(Montage, State, NAME_None, RF_Transient);
    Window.NotifyName = TEXT("ShiftPulseWindow");
    Window.Link(Montage, .24f);
    Window.EndLink.Link(Montage, .68f);
    Window.SetDuration(.44f);
    return Montage;
}

static bool Play(AActor& Owner, UAnimMontage* Montage)
{
    UFunction* Method = Owner.FindFunction(TEXT("PlayPulse"));
    if (!Method) return false;
    const auto* Pin = FindFProperty<FObjectProperty>(Method, TEXT("Sequence"));
    const auto* Result = CastField<FBoolProperty>(Method->GetReturnProperty());
    if (!Pin || !Result) return false;
    FStructOnScope Frame(Method);
    Pin->SetObjectPropertyValue_InContainer(Frame.GetStructMemory(), Montage);
    Owner.ProcessEvent(Method, Frame.GetStructMemory());
    return Result->GetPropertyValue_InContainer(Frame.GetStructMemory());
}

class FCheck final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    TWeakObjectPtr<ACharacter> Sentinel;
    TStrongObjectPtr<UAnimMontage> Montage;
    double Deadline = FPlatformTime::Seconds() + 90;
    bool bStopping = false;
    float Start = 0;
    bool bInterrupted = false;

    bool Fail(const FString& Reason)
    {
        Test.AddError(Reason);
        if (GEditor->IsPlaySessionInProgress()) FEndPlayMapCommand().Update();
        return true;
    }
  public:
    explicit FCheck(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline) return Fail(TEXT("Timed out waiting for the animation probe."));
        if (bStopping)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld) return false;
            Test.AddInfo(TEXT("Verified ShiftAnimation Native."));
            return true;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay()) return false;
        UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftSentinel"));
        UClass* Notify = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftPulseNotify"));
        if (!Type || !Notify || !Type->IsChildOf<ACharacter>() || !Notify->IsChildOf<UAnimNotify>())
            return Fail(TEXT("Missing the prepared PowerShift sentinel or notify."));
        if (!Sentinel.IsValid())
        {
            FActorSpawnParameters Spawn;
            Spawn.ObjectFlags = RF_Transient;
            Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            Sentinel = World->SpawnActor<ACharacter>(Type, FVector(440, 250, 96), FRotator::ZeroRotator, Spawn);
            if (!Sentinel.IsValid()) return Fail(TEXT("Could not spawn the sentinel."));
            Sentinel->GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            return false;
        }
        USkeletalMeshComponent* Mesh = Sentinel->GetMesh();
        UAnimInstance* Anim = Mesh->GetAnimInstance();
        const auto* Scanner = FindFProperty<FObjectProperty>(Type, TEXT("Scanner"));
        const auto* Count = FindFProperty<FIntProperty>(Type, TEXT("PulseCount"));
        if (!Anim || Anim->GetOwningActor() != Sentinel.Get() || !Scanner || !Count ||
            Scanner->GetObjectPropertyValue_InContainer(Sentinel.Get()) != Anim)
            return Fail(TEXT("C# did not bind the live animation instance to its owner."));
        const auto* Starts = FindFProperty<FIntProperty>(Anim->GetClass(), TEXT("Starts"));
        const auto* Phase = FindFProperty<FFloatProperty>(Anim->GetClass(), TEXT("Phase"));
        if (!Starts || !Phase || Starts->GetPropertyValue_InContainer(Anim) != 1)
            return Fail(TEXT("Expected exactly one managed initialization on the animation instance."));
        if (!Montage.IsValid())
        {
            Start = Phase->GetPropertyValue_InContainer(Anim);
            Montage.Reset(MakePulse(*Mesh, Notify));
            if (!Montage.IsValid() || Play(*Sentinel.Get(), nullptr) || !Play(*Sentinel.Get(), Montage.Get()) ||
                !Anim->Montage_IsPlaying(Montage.Get())) return Fail(TEXT("Could not start the in-memory montage through C#."));
            return false;
        }
        if (Anim->Montage_IsPlaying(Montage.Get())) return false;
        const auto Read = [](UObject* Object, FName Name)
        {
            const auto* Value = FindFProperty<FIntProperty>(Object->GetClass(), Name);
            return Value ? Value->GetPropertyValue_InContainer(Object) : 0;
        };
        const int32 Ended = Read(Anim, TEXT("Finishes"));
        const int32 Interrupted = Read(Anim, TEXT("Interruptions"));
        const int32 Window = Read(Sentinel.Get(), TEXT("PulseWindow"));
        const int32 Evaluated = Read(Anim, TEXT("Evaluations"));
        if (Ended != 1 || Evaluated < 1 || Window > -2 || Interrupted != int32(bInterrupted))
            return Fail(FString::Printf(TEXT("Animation state mismatch. Ended %d, interrupts %d, window %d, evaluations %d."),
                Ended, Interrupted, Window, Evaluated));
        if (!bInterrupted)
        {
            if (!Play(*Sentinel.Get(), Montage.Get())) return Fail(TEXT("Could not replay the montage."));
            bInterrupted = true;
            Anim->Montage_Stop(0.f, Montage.Get());
            return false;
        }
        const int32 Pulses = Count->GetPropertyValue_InContainer(Sentinel.Get());
        const float End = Phase->GetPropertyValue_InContainer(Anim);
        if (Pulses != 1 || !FMath::IsFinite(End) || FMath::IsNearlyEqual(Start, End))
            return Fail(FString::Printf(TEXT("Expected live animation updates and one notify. Phase %f to %f, pulses %d."), Start, End, Pulses));
        Montage.Reset();
        Sentinel->Destroy();
        FEndPlayMapCommand().Update();
        bStopping = true;
        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftAnimationTest, "UnrealNet.Editor.ShiftAnimation",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftAnimationTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftAnimation="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftAnimation.ps1 in a prepared PowerShift copy."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    if (Mode != TEXT("Native") || GEditor->IsPlaySessionInProgress() || !Project.Contains(TEXT("/out/")) ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftSentinel.cs"))) return false;
    const FString File = FPackageName::LongPackageNameToFilename(TEXT("/Game/PowerShift/Calibration"),
        FPackageName::GetMapPackageExtension());
    if (!UEditorLoadingAndSavingUtils::LoadMap(File)) return false;
    FStartPIECommand(false).Update();
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftAnimation::FCheck(*this));
    return true;
}
#endif
