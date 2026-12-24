#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"

#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/SaveGame.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/GarbageCollection.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftBases
{
const FObjectProperty* TypedField(UStruct* Owner, FName Name, UClass* Expected)
{
    const auto* Field = FindFProperty<FObjectProperty>(Owner, Name);
    return Field && Field->PropertyClass == Expected ? Field : nullptr;
}

bool Apply(UObject& Save, UFunction* Method, FName InputName, int32 Input, int32 Expected, int32 Second = 0)
{
    if (!Method)
        return false;
    const auto* First = FindFProperty<FIntProperty>(Method, InputName);
    const auto* Result = FindFProperty<FIntProperty>(Method, TEXT("ReturnValue"));
    if (!First || !Result)
        return false;
    FStructOnScope Args(Method);
    void* Data = Args.GetStructMemory();
    First->SetPropertyValue_InContainer(Data, Input);
    if (Second)
    {
        const auto* Other = FindFProperty<FIntProperty>(Method, TEXT("Second"));
        if (!Other)
            return false;
        Other->SetPropertyValue_InContainer(Data, Second);
    }
    Save.ProcessEvent(Method, Data);
    return Result->GetPropertyValue_InContainer(Data) == Expected;
}

FString Verify(AActor& Holder)
{
    UClass* Parent = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftSave"));
    UClass* Child = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftSaveChild"));
    if (!Parent || !Child || !Parent->HasAnyClassFlags(CLASS_Native) || !Child->HasAnyClassFlags(CLASS_Native) ||
        !Parent->IsChildOf<USaveGame>() || Child->GetSuperClass() != Parent)
        return TEXT("Expected the UShiftSaveChild -> UShiftSave -> USaveGame hierarchy.");
    const auto* Broad = TypedField(Holder.GetClass(), TEXT("BaseSave"), Parent);
    const auto* Narrow = TypedField(Holder.GetClass(), TEXT("ActiveSave"), Child);
    const auto* Points = FindFProperty<FIntProperty>(Child, TEXT("SavePoints"));
    const auto* Scale = FindFProperty<FIntProperty>(Child, TEXT("AwardScale"));
    if (!Broad || !Narrow || !Points || !Scale || Points->GetOwnerClass() != Parent || Scale->GetOwnerClass() != Child)
        return TEXT("The native fields lost their declared types or owning classes.");
    TWeakObjectPtr<UObject> Entry = Narrow->GetObjectPropertyValue_InContainer(&Holder);
    if (!Entry.IsValid() || Entry->GetClass() != Child || !Entry->IsA<USaveGame>() ||
        Broad->GetObjectPropertyValue_InContainer(&Holder) != Entry.Get() ||
        Points->GetPropertyValue_InContainer(Entry.Get()) != 23 || Scale->GetPropertyValue_InContainer(Entry.Get()) != 3)
        return TEXT("C# did not create a derived save or dispatch the first call through its base reference.");

    // Only the Actor's reflected references retain this in-memory instance. No save slot is opened.
    CollectGarbage(RF_NoFlags, true);
    if (!Entry.IsValid() || Broad->GetObjectPropertyValue_InContainer(&Holder) != Entry.Get() ||
        Narrow->GetObjectPropertyValue_InContainer(&Holder) != Entry.Get())
        return TEXT("A typed UPROPERTY failed to retain the in-memory save across UE garbage collection.");
    UFunction* Award = Child->FindFunctionByName(TEXT("Award"));
    UFunction* Pair = Child->FindFunctionByName(TEXT("UpdatePair"));
    if (!Award || Award->GetOuter() != Parent || !Apply(*Entry.Get(), Award, TEXT("Points"), 4, 35) ||
        Points->GetPropertyValue_InContainer(Entry.Get()) != 35)
        return TEXT("ProcessEvent on the inherited Award function did not reach its C# override.");
    Scale->SetPropertyValue_InContainer(Entry.Get(), 2);
    if (!Pair || Pair->GetOuter() != Child || !Apply(*Entry.Get(), Pair, TEXT("First"), 3, 45, 2) ||
        Points->GetPropertyValue_InContainer(Entry.Get()) != 45)
        return TEXT("The derived function did not see the scale written through UE reflection.");

    UFunction* Reuse = Holder.FindFunction(TEXT("ReuseSave"));
    if (!Reuse)
        return TEXT("Missing ReuseSave.");
    const auto* Candidate = TypedField(Reuse, TEXT("Candidate"), Parent);
    const auto* Bonus = FindFProperty<FIntProperty>(Reuse, TEXT("Bonus"));
    const auto* Output = FindFProperty<FIntProperty>(Reuse, TEXT("Result"));
    const auto* Returned = TypedField(Reuse, TEXT("ReturnValue"), Child);
    if (!Candidate || !Bonus || !Output || !Output->HasAnyPropertyFlags(CPF_OutParm) || !Returned)
        return TEXT("ReuseSave did not expose the base input, out value and derived return type.");
    FStructOnScope Args(Reuse);
    void* Data = Args.GetStructMemory();
    Candidate->SetObjectPropertyValue_InContainer(Data, Entry.Get());
    Bonus->SetPropertyValue_InContainer(Data, 7);
    Holder.ProcessEvent(Reuse, Data);
    if (Returned->GetObjectPropertyValue_InContainer(Data) != Entry.Get() ||
        Output->GetPropertyValue_InContainer(Data) != 59 || Points->GetPropertyValue_InContainer(Entry.Get()) != 59)
        return TEXT("Passing a derived save through the base parameter lost its identity, state or override.");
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
            return Fail(TEXT("Timed out in the ShiftBases PIE test."));
        if (bStopping)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            Test.AddInfo(TEXT("Verified ShiftBases Native."));
            return true;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay())
            return false;
        UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftBasesProbe"));
        if (!Type)
            return Fail(TEXT("Missing the prepared ShiftBases actor class."));
        TActorIterator<AActor> It(World, Type);
        const auto* Marker = FindFProperty<FIntProperty>(Type, TEXT("BasesStage"));
        if (!It || !Marker)
            return Fail(TEXT("Missing the ShiftBases actor or stage in PIE."));
        const int32 Stage = Marker->GetPropertyValue_InContainer(*It);
        if (Stage == 0)
            return false;
        if (Stage != 1)
            return Fail(TEXT("C# did not initialize the USaveGame instance or its typed references."));
        const FString Error = Verify(**It);
        if (!Error.IsEmpty())
            return Fail(Error);
        FEndPlayMapCommand().Update();
        bStopping = true;
        return false;
    }
};
} // namespace UnrealNetShiftBases

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftBasesTest, "UnrealNet.Editor.ShiftBases",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftBasesTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftBases="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftBases.ps1 in a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (Mode != TEXT("Native") || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftBasesProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftBases.ps1 -Prepared in a clean temporary PowerShiftManaged project."));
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
    UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftBasesProbe"));
    if (!World || World->GetOutermost()->GetName() != MapPath || !IsValid(Type) ||
        !Type->HasAnyClassFlags(CLASS_Native) || !Type->IsChildOf<AActor>() ||
        !World->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params))
    {
        AddError(TEXT("Cannot place the ShiftBases actor. Run prepare and rebuild the editor."));
        return false;
    }
    FStartPIECommand(false).Update();
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftBases::FCheck(*this));
    return true;
}

#endif
