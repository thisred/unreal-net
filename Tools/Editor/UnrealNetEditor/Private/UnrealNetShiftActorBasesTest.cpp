#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "OrbitManagedActor.h"
#include "OrbitScriptComponent.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftActorBases
{
constexpr TCHAR PanelPath[] = TEXT("/Script/OrbitBridge.ShiftPoweredPanel");
constexpr TCHAR LensPath[] = TEXT("/Script/OrbitBridge.ShiftActorBasesProbe");

bool CheckBridge(AActor& Actor, FName Tag, ETickingGroup Group)
{
    const auto* Bridge = Cast<UOrbitScriptComponent>(Actor.GetDefaultSubobjectByName(TEXT("OrbitActorBridge")));
    return Bridge && Actor.GetClass()->ImplementsInterface(UOrbitManagedOwner::StaticClass()) &&
           Actor.ActorHasTag(Tag) && Actor.PrimaryActorTick.TickGroup == Group &&
           Bridge->PrimaryComponentTick.TickGroup == Group;
}

bool CheckPanel(AStaticMeshActor& Panel)
{
    const auto* Mesh = Panel.GetStaticMeshComponent();
    const auto* Hint = Cast<USceneComponent>(Panel.GetDefaultSubobjectByName(TEXT("PanelHint")));
    return Mesh && Mesh == Panel.GetRootComponent() && Mesh->GetFName() == TEXT("StaticMeshComponent0") &&
           Hint && Hint->GetAttachParent() == Mesh && CheckBridge(Panel, TEXT("Shift.Panel"), TG_PrePhysics);
}

bool CheckLens(ACameraActor& Lens)
{
    const auto* Root = Lens.GetRootComponent();
    const auto* Camera = Lens.GetCameraComponent();
    return Root && Root->GetFName() == TEXT("SceneComponent") && Camera &&
           Camera->GetFName() == TEXT("CameraComponent") && Camera->GetAttachParent() == Root &&
           CheckBridge(Lens, TEXT("Shift.Lens"), TG_PostPhysics);
}

bool Apply(AActor& Actor, UClass* Owner, FName Method, int32 Amount, int32 Expected)
{
    UFunction* Fn = Actor.FindFunction(Method);
    if (!Fn || Fn->GetOuter() != Owner || !Fn->HasAnyFunctionFlags(FUNC_BlueprintCallable))
        return false;
    const auto* Input = FindFProperty<FIntProperty>(Fn, TEXT("Amount"));
    const auto* Result = FindFProperty<FIntProperty>(Fn, TEXT("ReturnValue"));
    if (!Input || !Result)
        return false;
    FStructOnScope Args(Fn);
    void* Data = Args.GetStructMemory();
    Input->SetPropertyValue_InContainer(Data, Amount);
    Actor.ProcessEvent(Fn, Data);
    return Result->GetPropertyValue_InContainer(Data) == Expected;
}

FString Verify(AStaticMeshActor& Panel, ACameraActor& Lens)
{
    UClass* Parent = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftPanel"));
    if (!Parent || Panel.GetClass()->GetSuperClass() != Parent || Parent->GetSuperClass() != AStaticMeshActor::StaticClass() ||
        Lens.GetClass()->GetSuperClass() != ACameraActor::StaticClass())
        return TEXT("The generated actors lost their native or custom parent.");
    if (!CheckPanel(*Parent->GetDefaultObject<AStaticMeshActor>()) ||
        !CheckPanel(*Panel.GetClass()->GetDefaultObject<AStaticMeshActor>()) || !CheckPanel(Panel) ||
        !CheckLens(*Lens.GetClass()->GetDefaultObject<ACameraActor>()) || !CheckLens(Lens))
        return TEXT("A native scene root, component, C# attachment, actor tag or tick group changed.");
    const auto* Mesh = Panel.GetStaticMeshComponent();
    const auto* Level = FindFProperty<FIntProperty>(Panel.GetClass(), TEXT("PanelLevel"));
    const auto* Gain = FindFProperty<FIntProperty>(Panel.GetClass(), TEXT("PanelGain"));
    if (!Mesh->GetStaticMesh() || !Mesh->ComponentHasTag(TEXT("Shift.Panel.Live")) ||
        !Level || Level->GetOwnerClass() != Parent || Level->GetPropertyValue_InContainer(&Panel) != 14 ||
        !Gain || Gain->GetOwnerClass() != Panel.GetClass() || Gain->GetPropertyValue_InContainer(&Panel) != 3)
        return TEXT("The inherited C# BeginPlay did not update the native mesh and its live properties.");
    Level->SetPropertyValue_InContainer(&Panel, 20);
    if (!Apply(Panel, Parent, TEXT("PulsePanel"), 4, 32) || Level->GetPropertyValue_InContainer(&Panel) != 32)
        return TEXT("The parent UFunction did not dispatch to the derived C# mesh actor override.");

    if (!FMath::IsNearlyEqual(Lens.GetLifeSpan(), 17.25f))
        return TEXT("AActor::GetLifeSpan did not reach the managed virtual override.");
    Lens.SetLifeSpan(40.f);
    const auto* Checks = FindFProperty<FIntProperty>(Lens.GetClass(), TEXT("ParentChecks"));
    if (!Checks || Checks->GetPropertyValue_InContainer(&Lens) != 2 || !FMath::IsNearlyEqual(Lens.GetLifeSpan(), 62.25f, .01f))
        return TEXT("Native parent call lost the adjusted argument, return value or single-call guard.");
    Lens.SetLifeSpan(0.f);
    UFunction* Event = Lens.FindFunction(TEXT("ReceiveActorBeginOverlap"));
    const auto* Other = Event ? FindFProperty<FObjectProperty>(Event, TEXT("OtherActor")) : nullptr;
    const auto* Seen = FindFProperty<FIntProperty>(Lens.GetClass(), TEXT("SeenPanel"));
    if (!Seen || !Other || Event->GetOuterUClass() != AActor::StaticClass())
        return TEXT("Missing the inherited actor overlap event.");
    FStructOnScope EventArgs(Event);
    Other->SetObjectPropertyValue_InContainer(EventArgs.GetStructMemory(), &Panel);
    int32 Before = Seen->GetPropertyValue_InContainer(&Lens);
    Lens.ProcessEvent(Event, EventArgs.GetStructMemory());
    if (Seen->GetPropertyValue_InContainer(&Lens) != Before + 1)
        return TEXT("The native Blueprint event lost its Actor argument or fired more than once.");

    const auto* Angle = FindFProperty<FIntProperty>(Lens.GetClass(), TEXT("LensAngle"));
    const auto* Camera = Lens.GetCameraComponent();
    if (!Angle || Angle->GetPropertyValue_InContainer(&Lens) != 80 || !FMath::IsNearlyEqual(Camera->FieldOfView, 80.f) ||
        !Apply(Lens, Lens.GetClass(), TEXT("AdjustLens"), 6, 86) ||
        Angle->GetPropertyValue_InContainer(&Lens) != 86 || !FMath::IsNearlyEqual(Camera->FieldOfView, 86.f))
        return TEXT("The reflected C# camera function did not update the original UCameraComponent.");
    return {};
}

class FCheck final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    bool bStopping = false;
    double Deadline = FPlatformTime::Seconds() + 120.0;

    bool Fail(const FString& Reason)
    {
        Test.AddError(Reason);
        if (GEditor->IsPlaySessionInProgress())
            FEndPlayMapCommand().Update();
        return true;
    }

  public:
    explicit FCheck(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out in the ShiftActorBases PIE test."));
        if (bStopping)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            Test.AddInfo(TEXT("Verified ShiftActorBases Native."));
            return true;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay())
            return false;
        UClass* PanelType = FindObject<UClass>(nullptr, PanelPath);
        UClass* LensType = FindObject<UClass>(nullptr, LensPath);
        if (!PanelType || !LensType)
            return Fail(TEXT("Missing the prepared ShiftActorBases classes."));
        TActorIterator<AStaticMeshActor> Panel(World, PanelType);
        TActorIterator<ACameraActor> Lens(World, LensType);
        const auto* Ready = FindFProperty<FIntProperty>(LensType, TEXT("LensReady"));
        if (!Panel || !Lens || !Ready)
            return Fail(TEXT("Missing the prepared mesh actor or camera in PIE."));
        if (Ready->GetPropertyValue_InContainer(*Lens) == 0)
            return false;
        const FString Error = Verify(**Panel, **Lens);
        if (!Error.IsEmpty())
            return Fail(Error);
        FEndPlayMapCommand().Update();
        bStopping = true;
        return false;
    }
};
} // namespace UnrealNetShiftActorBases

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftActorBasesTest, "UnrealNet.Editor.ShiftActorBases",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftActorBasesTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftActorBases="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftActorBases.ps1 in a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (Mode != TEXT("Native") || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftActorBasesProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftActorBases.ps1 -Prepared in a clean temporary PowerShiftManaged project."));
        return false;
    }
    constexpr TCHAR MapPath[] = TEXT("/Game/PowerShift/Calibration");
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!World || World->GetOutermost()->GetName() != MapPath)
    {
        const FString File = FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
        World = UEditorLoadingAndSavingUtils::LoadMap(File);
    }
    FActorSpawnParameters Params;
    Params.ObjectFlags = RF_Transient | RF_NonPIEDuplicateTransient | RF_Transactional;
    Params.bCreateActorPackage = false;
    UClass* PanelType = FindObject<UClass>(nullptr, UnrealNetShiftActorBases::PanelPath);
    UClass* LensType = FindObject<UClass>(nullptr, UnrealNetShiftActorBases::LensPath);
    if (!World || World->GetOutermost()->GetName() != MapPath || !IsValid(PanelType) || !IsValid(LensType) ||
        !PanelType->HasAnyClassFlags(CLASS_Native) || !PanelType->IsChildOf<AStaticMeshActor>() ||
        !LensType->HasAnyClassFlags(CLASS_Native) || !LensType->IsChildOf<ACameraActor>())
    {
        AddError(TEXT("Missing native Actor bases. Run prepare and rebuild the editor."));
        return false;
    }
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto* Panel = World->SpawnActor<AStaticMeshActor>(PanelType, FVector(4500, 4500, 180), FRotator::ZeroRotator, Params);
    auto* Lens = World->SpawnActor<ACameraActor>(LensType, FVector(4500, 4100, 180), FRotator::ZeroRotator, Params);
    if (!Panel || !Lens || !Cube || !Panel->GetStaticMeshComponent() ||
        !Panel->GetStaticMeshComponent()->SetStaticMesh(Cube))
    {
        AddError(TEXT("Cannot place the temporary mesh and camera actors on Calibration."));
        return false;
    }
    FStartPIECommand(false).Update();
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftActorBases::FCheck(*this));
    return true;
}

#endif
