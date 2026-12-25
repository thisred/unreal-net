#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"

#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"
#include "Misc/ScopeExit.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftModules
{
bool HasScore(UObject* Target, int32 Expected)
{
    auto* Field = Target ? FindFProperty<FIntProperty>(Target->GetClass(), TEXT("Score")) : nullptr;
    return Field && Field->GetOwnerClass() == Target->GetClass() &&
           Field->HasAnyPropertyFlags(CPF_BlueprintVisible) && !Field->HasAnyPropertyFlags(CPF_BlueprintReadOnly) &&
           Field->GetPropertyValue_InContainer(Target) == Expected;
}

FString Verify(AActor& Holder)
{
    // Resolve by script path. The editor plugin must still build in projects that have neither test module.
    // The original map redirects the historic game script package to OrbitBridge.
    UPackage* Game = FindObjectFast<UPackage>(nullptr, FName(TEXT("/Script/PowerShiftManaged")));
    UPackage* Plugin = FindObjectFast<UPackage>(nullptr, FName(TEXT("/Script/ShiftPlugin")));
    UClass* ReceiverType = Game ? FindObjectFast<UClass>(Game, TEXT("ShiftReceiver")) : nullptr;
    UClass* BeaconType = Plugin ? FindObjectFast<UClass>(Plugin, TEXT("ShiftBeacon")) : nullptr;
    UClass* RecordType = Game ? FindObjectFast<UClass>(Game, TEXT("ShiftProbeRecord")) : nullptr;
    if (!ReceiverType || !ReceiverType->HasAnyClassFlags(CLASS_Native) || ReceiverType->GetSuperClass() != AActor::StaticClass() ||
        !BeaconType || !BeaconType->HasAnyClassFlags(CLASS_Native) || BeaconType->GetSuperClass() != AActor::StaticClass() ||
        !RecordType || !RecordType->HasAnyClassFlags(CLASS_Native) || RecordType->GetSuperClass() != UObject::StaticClass())
        return FString::Printf(TEXT("Unexpected native classes for project, plugin, object: %s, %s, %s"),
                               *GetPathNameSafe(ReceiverType), *GetPathNameSafe(BeaconType), *GetPathNameSafe(RecordType));

    FActorSpawnParameters Params;
    Params.ObjectFlags = RF_Transient;
    UWorld* World = Holder.GetWorld();
    auto* Receiver = World->SpawnActor<AActor>(ReceiverType, FVector::ZeroVector, FRotator::ZeroRotator, Params);
    auto* Beacon = World->SpawnActor<AActor>(BeaconType, FVector::ZeroVector, FRotator::ZeroRotator, Params);
    ON_SCOPE_EXIT
    {
        if (IsValid(Receiver))
            Receiver->Destroy();
        if (IsValid(Beacon))
            Beacon->Destroy();
    };
    if (!HasScore(Receiver, 0) || !HasScore(Beacon, 0))
        return TEXT("The project and plugin actors did not start with distinct native Score properties.");
    auto* Root = NewObject<USceneComponent>(Receiver, NAME_None, RF_Transient);
    if (!Root || !Receiver->SetRootComponent(Root))
        return TEXT("Could not create a scene root for the Engine proxy target.");
    Root->RegisterComponent();
    if (!Receiver->SetActorLocation(FVector(19, -4, 65)))
        return TEXT("Could not move the Engine proxy target.");
    Receiver->Tags.Add(TEXT("Shift.Modules.Receiver"));
    Beacon->Tags.Add(TEXT("Shift.Modules.Beacon"));

    UFunction* Borrow = Holder.FindFunction(TEXT("BorrowTargets"));
    UFunction* VerifyFn = Holder.FindFunction(TEXT("VerifyModules"));
    if (!Borrow || !VerifyFn)
        return TEXT("The C# probe methods are not registered.");
    const auto* Value = FindFProperty<FIntProperty>(Borrow, TEXT("Value"));
    const auto* Borrowed = FindFProperty<FIntProperty>(Borrow, TEXT("ReturnValue"));
    const auto* First = FindFProperty<FObjectProperty>(VerifyFn, TEXT("Receiver"));
    const auto* Second = FindFProperty<FObjectProperty>(VerifyFn, TEXT("Beacon"));
    const auto* Result = FindFProperty<FIntProperty>(VerifyFn, TEXT("ReturnValue"));
    const auto* Stage = FindFProperty<FIntProperty>(Holder.GetClass(), TEXT("ModuleStage"));
    if (!Value || !Borrowed || !Result || !Stage || !First || First->PropertyClass != AActor::StaticClass() ||
        !Second || Second->PropertyClass != AActor::StaticClass())
        return TEXT("The C# probe signatures are incorrect.");

    FStructOnScope Lookup(Borrow);
    Value->SetPropertyValue_InContainer(Lookup.GetStructMemory(), 73);
    Holder.ProcessEvent(Borrow, Lookup.GetStructMemory());
    if (Borrowed->GetPropertyValue_InContainer(Lookup.GetStructMemory()) != 73)
        return TEXT("C# could not borrow the native actors in the current PIE world.");

    FStructOnScope Args(VerifyFn);
    void* Data = Args.GetStructMemory();
    First->SetObjectPropertyValue_InContainer(Data, Receiver);
    Second->SetObjectPropertyValue_InContainer(Data, Beacon);
    Holder.ProcessEvent(VerifyFn, Data);
    const int32 Total = Result->GetPropertyValue_InContainer(Data);
    const int32 Step = Stage->GetPropertyValue_InContainer(&Holder);
    if (Total != 102 || Step != 5)
        return FString::Printf(TEXT("VerifyModules failed at managed stage %d with result %d."), Step, Total);
    if (!HasScore(Receiver, 17) || !HasScore(Beacon, 34))
        return TEXT("The native project and plugin instances did not receive independent C# writes and calls.");
    const auto* RecordField = FindFProperty<FObjectProperty>(ReceiverType, TEXT("Record"));
    auto* Record = RecordField ? RecordField->GetObjectPropertyValue_InContainer(Receiver) : nullptr;
    const auto* Calls = FindFProperty<FIntProperty>(RecordType, TEXT("Calls"));
    if (!Record || Record->GetClass() != RecordType || Record->GetOuter() != Receiver || !HasScore(Record, 51) ||
        !Calls || !Calls->HasAnyPropertyFlags(CPF_BlueprintReadOnly) || Calls->GetPropertyValue_InContainer(Record) != 1)
        return TEXT("The UObject proxy did not update the receiver's real record or read its read-only call count.");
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
            return Fail(TEXT("Timed out in the ShiftModules PIE test."));
        if (bStopping)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            Test.AddInfo(TEXT("Verified ShiftModules Native."));
            return true;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay())
            return false;
        UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftModulesProbe"));
        if (!Type)
            return Fail(TEXT("Missing the prepared ShiftModules actor class."));
        TActorIterator<AActor> It(World, Type);
        const auto* Marker = FindFProperty<FIntProperty>(Type, TEXT("ModuleStage"));
        if (!It || !Marker)
            return Fail(TEXT("Missing the ShiftModules actor or stage in PIE."));
        const int32 Stage = Marker->GetPropertyValue_InContainer(*It);
        if (Stage == 0)
            return false;
        if (Stage != 1)
            return Fail(TEXT("The C# modules probe did not enter BeginPlay."));
        const FString Error = Verify(**It);
        if (!Error.IsEmpty())
            return Fail(Error);
        FEndPlayMapCommand().Update();
        bStopping = true;
        return false;
    }
};
} // namespace UnrealNetShiftModules

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftModulesTest, "UnrealNet.Editor.ShiftModules",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftModulesTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftModules="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftModules.ps1 in a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (Mode != TEXT("Native") || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftModulesProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftModules.ps1 -Prepared in a clean temporary PowerShiftManaged project."));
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
    UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftModulesProbe"));
    if (!World || World->GetOutermost()->GetName() != MapPath || !IsValid(Type) ||
        !Type->HasAnyClassFlags(CLASS_Native) || !Type->IsChildOf<AActor>() ||
        !World->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params))
    {
        AddError(TEXT("Cannot place the ShiftModules actor. Run prepare and rebuild the editor."));
        return false;
    }
    FStartPIECommand(false).Update();
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftModules::FCheck(*this));
    return true;
}

#endif
