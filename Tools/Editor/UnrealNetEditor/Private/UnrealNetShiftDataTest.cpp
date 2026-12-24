#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"

#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
#include "Engine/DataAsset.h"
#include "Engine/DataTable.h"
#include "Misc/ScopeExit.h"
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

namespace UnrealNetShiftData
{
constexpr TCHAR ConfigPackage[] = TEXT("/Game/UnrealNet/Tests/DA_ShiftConfig");
constexpr TCHAR PricesPackage[] = TEXT("/Game/UnrealNet/Tests/DT_ShiftPrices");

FString Verify(AActor& Holder)
{
    UClass* ConfigClass = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftConfig"));
    auto* Price = FindObject<UScriptStruct>(nullptr, TEXT("/Script/OrbitBridge.ShiftPrice"));
    auto* Other = FindObject<UScriptStruct>(nullptr, TEXT("/Script/OrbitBridge.ShiftOtherPrice"));
    if (!ConfigClass || !ConfigClass->HasAnyClassFlags(CLASS_Native) ||
        ConfigClass->GetSuperClass() != UPrimaryDataAsset::StaticClass() ||
        !Price || !Other || Price == Other || Price->GetSuperStruct() != FTableRowBase::StaticStruct() ||
        Other->GetSuperStruct() != FTableRowBase::StaticStruct())
        return TEXT("Missing the prepared UPrimaryDataAsset or native FTableRowBase types.");

    const auto* Baseline = FindFProperty<FIntProperty>(ConfigClass, TEXT("Baseline"));
    const auto* ItemCode = FindFProperty<FNameProperty>(ConfigClass, TEXT("ItemCode"));
    const auto* Amount = FindFProperty<FIntProperty>(Price, TEXT("Amount"));
    const auto* Label = FindFProperty<FStrProperty>(Price, TEXT("Label"));
    const auto* ConfigField = FindFProperty<FObjectProperty>(Holder.GetClass(), TEXT("ActiveConfig"));
    const auto* Stage = FindFProperty<FIntProperty>(Holder.GetClass(), TEXT("DataStage"));
    UFunction* Read = Holder.FindFunction(TEXT("ReadPrices"));
    if (!Read || !Stage || !Baseline || !ItemCode || !Amount || !Label || !ConfigField ||
        ConfigField->PropertyClass != ConfigClass || ConfigField->GetObjectPropertyValue_InContainer(&Holder))
        return TEXT("Missing or mistyped data fields, probe reference or method.");
    const auto* Expected = FindFProperty<FIntProperty>(Read, TEXT("Expected"));
    const auto* Result = FindFProperty<FIntProperty>(Read, TEXT("ReturnValue"));
    if (!Expected || !Result)
        return TEXT("Invalid ReadPrices signature.");

    for (const TCHAR* Name : {ConfigPackage, PricesPackage})
        if (FindPackage(nullptr, Name) || FPackageName::DoesPackageExist(Name))
            return FString::Printf(TEXT("Test package already exists. Refusing to touch %s."), Name);

    // IsAsset requires public objects in non-transient packages. Never save or register these packages.
    UPackage* ConfigOuter = CreatePackage(ConfigPackage);
    UPackage* PricesOuter = CreatePackage(PricesPackage);
    UObject* Config = NewObject<UObject>(ConfigOuter, ConfigClass, TEXT("DA_ShiftConfig"), RF_Public | RF_Standalone);
    auto* Table = NewObject<UDataTable>(PricesOuter, TEXT("DT_ShiftPrices"), RF_Public | RF_Standalone);
    ON_SCOPE_EXIT
    {
        ConfigField->SetObjectPropertyValue_InContainer(&Holder, nullptr);
        for (UObject* Asset : {Config, static_cast<UObject*>(Table)})
            if (Asset)
            {
                Asset->ClearFlags(RF_Public | RF_Standalone);
                Asset->SetFlags(RF_Transient);
            }
        for (UPackage* Outer : {ConfigOuter, PricesOuter})
        {
            Outer->SetDirtyFlag(false);
            Outer->SetFlags(RF_Transient);
        }
    };
    if (!Config || !Table || !Config->IsAsset() || !Table->IsAsset())
        return TEXT("Cannot create the temporary UPrimaryDataAsset and UDataTable.");
    ItemCode->SetPropertyValue_InContainer(Config, FName(TEXT("Boost")));
    Table->RowStruct = Price;
    const auto AddRow = [&](FName Name, int32 Cost, const FString& Caption)
    {
        FStructOnScope Row(Price);
        uint8* Data = Row.GetStructMemory();
        Amount->SetPropertyValue_InContainer(Data, Cost);
        Label->SetPropertyValue_InContainer(Data, Caption);
        Table->AddRow(Name, Data, Price);
    };
    AddRow(TEXT("Coolant"), -9, TEXT("Tank"));
    // Change both the asset and the row in place to catch stale snapshots or value caching.
    for (int32 Index = 0; Index < 2; ++Index)
    {
        const int32 Cost = Index ? 53 : 37;
        const int32 Bonus = Index ? 19 : 11;
        Baseline->SetPropertyValue_InContainer(Config, Bonus);
        AddRow(TEXT("Boost"), Cost, TEXT("Power \u52a0\u901f"));
        FStructOnScope Args(Read);
        void* Data = Args.GetStructMemory();
        Expected->SetPropertyValue_InContainer(Data, Cost);
        Holder.ProcessEvent(Read, Data);
        const int32 Value = Result->GetPropertyValue_InContainer(Data);
        const int32 Step = Stage->GetPropertyValue_InContainer(&Holder);
        if (Value != Cost + Bonus || Step != 6 || ConfigField->GetObjectPropertyValue_InContainer(&Holder) != Config)
            return FString::Printf(TEXT("ReadPrices pass %d failed at managed stage %d with result %d."), Index + 1, Step, Value);
    }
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
            return Fail(TEXT("Timed out in the ShiftData PIE test."));
        if (bStopping)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            CollectGarbage(RF_NoFlags, true);
            if (FindObject<UObject>(nullptr, TEXT("/Game/UnrealNet/Tests/DA_ShiftConfig.DA_ShiftConfig")) ||
                FindObject<UObject>(nullptr, TEXT("/Game/UnrealNet/Tests/DT_ShiftPrices.DT_ShiftPrices")))
                return Fail(TEXT("A temporary data asset survived PIE teardown and garbage collection."));
            Test.AddInfo(TEXT("Verified ShiftData Native."));
            return true;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay())
            return false;
        UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftDataProbe"));
        if (!Type)
            return Fail(TEXT("Missing the prepared ShiftData actor class."));
        TActorIterator<AActor> It(World, Type);
        const auto* Marker = FindFProperty<FIntProperty>(Type, TEXT("DataStage"));
        if (!It || !Marker)
            return Fail(TEXT("Missing the ShiftData actor or stage in PIE."));
        const int32 Stage = Marker->GetPropertyValue_InContainer(*It);
        if (Stage == 0)
            return false;
        if (Stage != 1)
            return Fail(TEXT("C# did not start with an empty config reference."));
        const FString Error = Verify(**It);
        if (!Error.IsEmpty())
            return Fail(Error);
        FEndPlayMapCommand().Update();
        bStopping = true;
        return false;
    }
};
} // namespace UnrealNetShiftData

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftDataTest, "UnrealNet.Editor.ShiftData",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftDataTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftData="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftData.ps1 in a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (Mode != TEXT("Native") || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftDataProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftData.ps1 -Prepared in a clean temporary PowerShiftManaged project."));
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
    UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftDataProbe"));
    if (!World || World->GetOutermost()->GetName() != MapPath || !IsValid(Type) ||
        !Type->HasAnyClassFlags(CLASS_Native) || !Type->IsChildOf<AActor>() ||
        !World->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params))
    {
        AddError(TEXT("Cannot place the ShiftData actor. Run prepare and rebuild the editor."));
        return false;
    }
    FStartPIECommand(false).Update();
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftData::FCheck(*this));
    return true;
}

#endif
