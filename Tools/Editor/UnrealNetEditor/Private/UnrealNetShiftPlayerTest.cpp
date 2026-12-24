#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetReflection.h"

#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Scene.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/FileManager.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftPlayer
{
constexpr TCHAR ManagedName[] = TEXT("PowerShiftManaged.AShiftPlayerProbe");
constexpr TCHAR ParentPath[] = TEXT("/Game/UnrealNet/Generated/CS_ShiftPlayerProbe");
constexpr TCHAR ChildPath[] = TEXT("/Game/UnrealNet/BP_ShiftPlayerProbe");
constexpr TCHAR MapPath[] = TEXT("/Game/UnrealNet/Tests/ShiftPlayerDefaults");

FString LevelFilename()
{
    return FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
}

UCameraComponent* CameraFor(ACharacter* Character)
{
    const auto* Field = FindFProperty<FObjectProperty>(Character->GetClass(), TEXT("Camera"));
    return Field ? Cast<UCameraComponent>(Field->GetObjectPropertyValue_InContainer(Character)) : nullptr;
}

bool CheckCamera(FAutomationTestBase& Test, const UCameraComponent* Camera, bool bChanged, bool bOverride)
{
    if (!IsValid(Camera))
        return false;
    const FPostProcessSettings& Post = Camera->PostProcessSettings;
    const float Fov = bOverride ? 92.f : (bChanged ? 105.f : 90.f);
    if (Camera->GetRelativeLocation().Equals(FVector(0, 0, bChanged ? 74 : 70)) && Camera->bUsePawnControlRotation &&
        Camera->FieldOfView == Fov && bool(Post.bOverride_AutoExposureMethod) == !bChanged &&
        (bChanged || Post.AutoExposureMethod == AEM_Manual) &&
        Post.bOverride_AutoExposureApplyPhysicalCameraExposure && !Post.AutoExposureApplyPhysicalCameraExposure &&
        Post.bOverride_AutoExposureBias && Post.AutoExposureBias == 0.f &&
        Post.bOverride_MotionBlurAmount && Post.MotionBlurAmount == 0.f &&
        Post.bOverride_BloomIntensity && Post.BloomIntensity == (bChanged ? .5f : .25f))
        return true;
    Test.AddError(FString::Printf(TEXT("%s: unexpected camera Z %.1f, FOV %.1f, exposure mode override %d or bloom %.2f."),
                                 *Camera->GetPathName(), Camera->GetRelativeLocation().Z, Camera->FieldOfView,
                                 int32(Post.bOverride_AutoExposureMethod), Post.BloomIntensity));
    return false;
}

bool CheckCharacter(FAutomationTestBase& Test, ACharacter* Character, bool bChanged, bool bChild)
{
    if (!IsValid(Character))
        return false;
    const bool bInstance = !Character->HasAnyFlags(RF_ClassDefaultObject);
    const auto* Capsule = Character->GetCapsuleComponent();
    auto* Movement = Character->GetCharacterMovement();
    if (!IsValid(Capsule) || !IsValid(Movement) || Character->GetRootComponent() != Capsule)
        return false;
    const auto& Nav = Movement->GetNavAgentPropertiesRef();
    const float Speed = bChild ? (bInstance ? 470.f : 450.f) : (bChanged ? 520.f : 400.f);
    if (Capsule->GetUnscaledCapsuleRadius() != (bChanged ? 44.f : 40.f) ||
        Capsule->GetUnscaledCapsuleHalfHeight() != (bChanged ? 96.f : 90.f) ||
        Character->BaseEyeHeight != (bChanged ? 74.f : 70.f) || bool(Character->bUseControllerRotationYaw) == bChanged ||
        Character->bUseControllerRotationPitch || Character->bUseControllerRotationRoll ||
        Movement->MaxWalkSpeed != Speed || Movement->MaxAcceleration != 3000.f ||
        Movement->BrakingDecelerationWalking != 3000.f || Movement->MaxStepHeight != 15.f ||
        bool(Nav.bCanJump) != bChanged || Nav.bCanCrouch || Movement->bOrientRotationToMovement)
    {
        Test.AddError(FString::Printf(TEXT("%s: unexpected capsule %.1f/%.1f, eye %.1f, yaw %d, speed %.1f or jump %d."),
                                     *Character->GetPathName(), Capsule->GetUnscaledCapsuleRadius(),
                                     Capsule->GetUnscaledCapsuleHalfHeight(), Character->BaseEyeHeight,
                                     int32(Character->bUseControllerRotationYaw), Movement->MaxWalkSpeed,
                                     int32(Nav.bCanJump)));
        return false;
    }
    if (!bInstance)
        return true;
    const auto* Camera = CameraFor(Character);
    return CheckCamera(Test, Camera, bChanged, bChild) && Camera->GetAttachParent() == Capsule &&
           Camera->GetOwner() == Character;
}

bool CheckParent(FAutomationTestBase& Test, UClass* Type, bool bChanged)
{
    auto* Generated = Cast<UBlueprintGeneratedClass>(Type);
    const auto* Asset = Generated ? Cast<UBlueprint>(Generated->ClassGeneratedBy) : nullptr;
    const auto* Script = Asset ? Asset->SimpleConstructionScript.Get() : nullptr;
    const auto* Node = Script ? Script->FindSCSNode(TEXT("Camera")) : nullptr;
    const auto* Camera = Node ? Cast<UCameraComponent>(Node->GetActualComponentTemplate(Generated)) : nullptr;
    return CheckCamera(Test, Camera, bChanged, false) &&
           CheckCharacter(Test, Type->GetDefaultObject<ACharacter>(), bChanged, false);
}

struct FProbe
{
    UClass* Parent = nullptr;
    UBlueprint* Child = nullptr;

    bool Resolve()
    {
        Parent = FUnrealNetReflection::Find(ManagedName);
        Child = LoadObject<UBlueprint>(nullptr, TEXT("/Game/UnrealNet/BP_ShiftPlayerProbe.BP_ShiftPlayerProbe"));
        return IsValid(Parent) && Parent->IsChildOf<ACharacter>() && Parent->GetOutermost()->GetName() == ParentPath && IsValid(Child) &&
               Child->Status != BS_Error && Child->GeneratedClass && Child->ParentClass == Parent &&
               Child->GeneratedClass->GetSuperClass() == Parent;
    }

    bool Place(UWorld* World)
    {
        // Differentiate inherited C# defaults, Blueprint edits and instance-only edits.
        auto* Defaults = Child->GeneratedClass->GetDefaultObject<ACharacter>();
        Defaults->GetCharacterMovement()->Modify();
        Defaults->GetCharacterMovement()->MaxWalkSpeed = 450.f;
        FBlueprintEditorUtils::MarkBlueprintAsModified(Child);
        FKismetEditorUtilities::CompileBlueprint(Child, EBlueprintCompileOptions::SkipSave);
        if (!Resolve())
            return false;
        FActorSpawnParameters Params;
        Params.bCreateActorPackage = false;
        if (!World->SpawnActor<ACharacter>(Parent, FVector::ZeroVector, FRotator::ZeroRotator, Params))
            return false;
        auto* Instance = World->SpawnActor<ACharacter>(Child->GeneratedClass, FVector(200, 0, 0), FRotator::ZeroRotator, Params);
        if (!Instance || !CameraFor(Instance))
            return false;
        Instance->GetCharacterMovement()->MaxWalkSpeed = 470.f;
        CameraFor(Instance)->SetFieldOfView(92.f);
        World->MarkPackageDirty();
        return true;
    }

    bool Check(FAutomationTestBase& Test, UWorld* World, bool bChanged)
    {
        if (!CheckParent(Test, Parent, bChanged) ||
            !CheckCharacter(Test, Child->GeneratedClass->GetDefaultObject<ACharacter>(), bChanged, true))
            return false;
        ACharacter* BaseActor = nullptr;
        ACharacter* DerivedActor = nullptr;
        for (TActorIterator<ACharacter> It(World, Parent); It; ++It)
        {
            if (It->GetClass() == Parent && !BaseActor)
                BaseActor = *It;
            else if (It->GetClass() == Child->GeneratedClass && !DerivedActor)
                DerivedActor = *It;
            else
                return false;
        }
        return CheckCharacter(Test, BaseActor, bChanged, false) && CheckCharacter(Test, DerivedActor, bChanged, true);
    }

    bool Save(UWorld* World)
    {
        FSavePackageArgs Args;
        Args.TopLevelFlags = RF_Public | RF_Standalone;
        const FString File =
            FPackageName::LongPackageNameToFilename(ChildPath, FPackageName::GetAssetPackageExtension());
        return UPackage::SavePackage(Child->GetOutermost(), Child, *File, Args) &&
               IFileManager::Get().MakeDirectory(*FPaths::GetPath(LevelFilename()), true) &&
               UEditorLoadingAndSavingUtils::SaveMap(World, MapPath);
    }
};

class FCheckCharacterDefaults final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    FString Source;
    double Deadline = FPlatformTime::Seconds() + 120.0;
    bool bChanged = false;

    bool Fail(const FString& Error)
    {
        Test.AddError(Error);
        return true;
    }

  public:
    FCheckCharacterDefaults(FAutomationTestBase& InTest, FString InSource) : Test(InTest), Source(MoveTemp(InSource)) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out compiling AShiftPlayerProbe."));
        if (FUnrealNetActions::IsBusy())
            return false;
        UWorld* World = GEditor->GetEditorWorldContext().World();
        if (!World || !FUnrealNetActions::Succeeded())
            return Fail(TEXT("C# compile failed. Check LogUnrealNetEditor."));
        FProbe Probe;
        if (!bChanged)
        {
            UClass* Type = FUnrealNetReflection::Find(ManagedName);
            if (!Type || Type->GetOutermost() != GetTransientPackage() || !CheckParent(Test, Type, false))
                return Fail(TEXT("Expected a dynamic character with the player defaults and camera."));
            FString Error;
            if (!FUnrealNetReflection::Persist(TEXT("AShiftPlayerProbe"), Error))
                return Fail(Error);
            if (!Probe.Resolve() || !Probe.Place(World) || !Probe.Check(Test, World, false))
                return Fail(TEXT("Invalid initial ShiftPlayer defaults or attachments."));
            FString Code;
            if (!FFileHelper::LoadFileToString(Code, *Source))
                return Fail(TEXT("Could not read the player probe."));
            const TCHAR* Edits[][2] = {
                {TEXT("CapsuleRadius = 40"), TEXT("CapsuleRadius = 44")},
                {TEXT("CapsuleHalfHeight = 90"), TEXT("CapsuleHalfHeight = 96")},
                {TEXT("BaseEyeHeight = 70"), TEXT("BaseEyeHeight = 74")},
                {TEXT("UseControllerRotationYaw = true"), TEXT("UseControllerRotationYaw = false")},
                {TEXT("MaxWalkSpeed = 400"), TEXT("MaxWalkSpeed = 520")},
                {TEXT("CanJump = false"), TEXT("CanJump = true")},
                {TEXT("Z = 70"), TEXT("Z = 74")},
                {TEXT("FieldOfView = 90"), TEXT("FieldOfView = 105")},
                {TEXT("ManualExposure = true"), TEXT("ManualExposure = false")},
                {TEXT("BloomIntensity = .25f"), TEXT("BloomIntensity = .5f")}
            };
            for (const auto& Edit : Edits)
                if (Code.ReplaceInline(Edit[0], Edit[1], ESearchCase::CaseSensitive) != 1)
                    return Fail(FString(TEXT("Missing unique player setting: ")) + Edit[0]);
            if (!FFileHelper::SaveStringToFile(Code, *Source, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
                !FUnrealNetActions::Start(TEXT("compile")))
                return Fail(TEXT("Could not change and recompile character defaults."));
            bChanged = true;
            Deadline = FPlatformTime::Seconds() + 120.0;
            return false;
        }
        if (!Probe.Resolve() || !Probe.Check(Test, World, true) || !Probe.Save(World))
            return Fail(TEXT("Failed to update or save ShiftPlayer defaults and overrides."));
        Test.AddInfo(TEXT("Verified ShiftPlayer Character."));
        return true;
    }
};
} // namespace UnrealNetShiftPlayer

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftPlayerTest, "UnrealNet.Editor.ShiftPlayer",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftPlayerTest::RunTest(const FString&)
{
    using namespace UnrealNetShiftPlayer;
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftPlayer="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftPlayer.ps1 with a prepared temporary project."));
        return true;
    }
    const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    const FString Source = Folder / TEXT("Managed/AShiftPlayerProbe.cs");
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (!Folder.Contains(TEXT("/out/")) || FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Source))
    {
        AddError(TEXT("Use a clean temporary out/.../PowerShiftManaged editor with the probe source."));
        return false;
    }
    if (Mode == TEXT("CharacterReopen"))
    {
        UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(LevelFilename());
        FProbe Probe;
        if (!World || World->GetOutermost()->GetName() != MapPath || !Probe.Resolve() || !Probe.Check(*this, World, true))
        {
            AddError(TEXT("Could not restore ShiftPlayer character defaults and overrides."));
            return false;
        }
        AddInfo(TEXT("Verified ShiftPlayer CharacterReopen."));
        return true;
    }
    if (Mode != TEXT("Character") || FPackageName::DoesPackageExist(ParentPath) ||
        FPackageName::DoesPackageExist(ChildPath) || FPaths::FileExists(LevelFilename()) ||
        !FAutomationEditorCommonUtils::CreateNewMap() || GEditor->GetEditorWorldContext().World()->IsPartitionedWorld() ||
        !FUnrealNetActions::Start(TEXT("compile")))
    {
        AddError(TEXT("Cannot start ShiftPlayer character registration. Use unused paths and a non-partitioned map."));
        return false;
    }
    AddCommand(new FCheckCharacterDefaults(*this, Source));
    return true;
}

#endif
