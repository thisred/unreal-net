#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetReflection.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "UObject/SavePackage.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/DamageEvents.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftProxies
{
UClass* Resolve(bool bNative)
{
    return bNative ? FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftProxiesProbe"))
                   : FUnrealNetReflection::Find(TEXT("PowerShiftManaged.AShiftProxiesProbe"));
}

// A pure Blueprint class exercises a K2-authored member and bytecode, independent of the prepared actors.
UBlueprint* BuildEcho()
{
    using K2 = UEdGraphSchema_K2;
    const FString PackageName = TEXT("/Game/UnrealNet/Tests/BP_ShiftEcho");
    if (FindPackage(nullptr, *PackageName) || FPackageName::DoesPackageExist(PackageName))
        return nullptr;
    UPackage* Package = CreatePackage(*PackageName);
    Package->SetFlags(RF_Transient);
    ON_SCOPE_EXIT { Package->SetDirtyFlag(false); };
    auto* BP = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_ShiftEcho"), BPTYPE_Normal);
    if (!BP)
        return nullptr;
    BP->SetFlags(RF_Transient);
    BP->ClearFlags(RF_Standalone);
    FEdGraphPinType Integer;
    Integer.PinCategory = K2::PC_Int;
    if (!FBlueprintEditorUtils::AddMemberVariable(BP, TEXT("Cells"), Integer, TEXT("0")))
        return nullptr;
    UEdGraph* Graph = FBlueprintEditorUtils::CreateNewGraph(BP, TEXT("EchoPower"), UEdGraph::StaticClass(), K2::StaticClass());
    if (!Graph)
        return nullptr;
    FBlueprintEditorUtils::AddFunctionGraph<UClass>(BP, Graph, true, nullptr);
    TArray<UK2Node_FunctionEntry*> Entries;
    Graph->GetNodesOfClass(Entries);
    if (Entries.Num() != 1)
        return nullptr;
    UK2Node_FunctionEntry* Entry = Entries[0];
    Entry->AddExtraFlags(FUNC_BlueprintCallable | FUNC_Public);
    auto* Result = FBlueprintEditorUtils::FindOrCreateFunctionResultNode(Entry);
    if (!Result)
        return nullptr;
    Result->FunctionReference = Entry->FunctionReference;
    auto* Input = Entry->CreateUserDefinedPin(TEXT("Units"), Integer, EGPD_Output);
    auto* Output = Result->CreateUserDefinedPin(K2::PN_ReturnValue, Integer, EGPD_Input);
    auto* Then = Entry->FindPin(K2::PN_Then, EGPD_Output);
    auto* Execute = Result->FindPin(K2::PN_Execute, EGPD_Input);
    if (!Input || !Output || !Then || !Execute ||
        (!Then->LinkedTo.Contains(Execute) && !Graph->GetSchema()->TryCreateConnection(Then, Execute)) ||
        !Graph->GetSchema()->TryCreateConnection(Input, Output))
        return nullptr;
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP);
    FKismetEditorUtilities::CompileBlueprint(BP, EBlueprintCompileOptions::SkipSave);
    if (BP->Status == BS_Error || !BP->GeneratedClass)
        return nullptr;
    const auto* Method = BP->GeneratedClass->FindFunctionByName(TEXT("EchoPower"));
    const auto* Cells = FindFProperty<FIntProperty>(BP->GeneratedClass, TEXT("Cells"));
    if (!Method || Method->HasAnyFunctionFlags(FUNC_Native) || !Method->HasAnyFunctionFlags(FUNC_BlueprintCallable) ||
        Method->Script.IsEmpty() || !Cells || !Cells->HasAnyPropertyFlags(CPF_BlueprintVisible) ||
        Cells->HasAnyPropertyFlags(CPF_BlueprintReadOnly))
        return nullptr;
    return BP;
}

bool VerifyContract(AActor& Actor, UClass* Other)
{
    UClass* Owner = Actor.GetClass();
    for (const FImplementedInterface& Implemented : Owner->Interfaces)
    {
        UClass* Meter = Implemented.Class;
        if (!Meter || !Meter->FindFunctionByName(TEXT("MeasureCharge")))
            continue;
        if (!Other || !Other->ImplementsInterface(Meter) || !Owner->ImplementsInterface(Meter))
            return false;
        UFunction* Start = Actor.FindFunction(TEXT("StartMeasuring"));
        if (!Start || !Meter->FindFunctionByName(TEXT("StartMeasuring")))
            return false;
        Actor.ProcessEvent(Start, nullptr);
        UFunction* Measure = Actor.FindFunction(TEXT("MeasureCharge"));
        UFunction* Describe = Actor.FindFunction(TEXT("DescribeCharge"));
        if (!Measure || !Describe || !Meter->FindFunctionByName(TEXT("DescribeCharge")))
            return false;
        FStructOnScope Number(Measure), Message(Describe);
        void* A = Number.GetStructMemory();
        void* B = Message.GetStructMemory();
        auto* Units = FindFProperty<FIntProperty>(Measure, TEXT("Units"));
        auto* Value = FindFProperty<FIntProperty>(Measure, TEXT("ReturnValue"));
        auto* Label = FindFProperty<FStrProperty>(Describe, TEXT("Label"));
        auto* Count = FindFProperty<FIntProperty>(Describe, TEXT("Count"));
        auto* Result = FindFProperty<FStrProperty>(Describe, TEXT("ReturnValue"));
        if (!Units || !Value || !Label || !Count || !Result)
            return false;
        Units->SetPropertyValue_InContainer(A, 7);
        Actor.ProcessEvent(Measure, A);
        Label->SetPropertyValue_InContainer(B, TEXT("Battery"));
        Count->SetPropertyValue_InContainer(B, Value->GetPropertyValue_InContainer(A));
        Actor.ProcessEvent(Describe, B);
        return Result->GetPropertyValue_InContainer(B) == TEXT("Battery=21");
    }
    return false;
}

FString Verify(AActor& Probe, AActor& Lab, AActor& Rules, AActor& Lift, AActor& Echo)
{
    const auto* Flags = FindFProperty<FIntProperty>(Lab.GetClass(), TEXT("Flags"));
    const auto* Reach = FindFProperty<FFloatProperty>(Lab.GetClass(), TEXT("Reach"));
    const auto* Count = FindFProperty<FIntProperty>(Rules.GetClass(), TEXT("ExitCount"));
    const auto* Progress = FindFProperty<FFloatProperty>(Lift.GetClass(), TEXT("Progress"));
    const auto* Cells = FindFProperty<FIntProperty>(Echo.GetClass(), TEXT("Cells"));
    if (!Flags || !Flags->HasAnyPropertyFlags(CPF_BlueprintReadOnly) || !Reach || !Count || !Progress || !Cells)
        return TEXT("Expected the PowerShift fields and the K2 Cells variable.");
    const int32 Before = Flags->GetPropertyValue_InContainer(&Lab);
    // Borrow the existing live objects through the public C# API. No generated test-specific C++ entry point.
    Rules.Tags.Add(TEXT("Shift.Proxies.Rules"));
    Lift.Tags.Add(TEXT("Shift.Proxies.Lift"));
    Echo.Tags.Add(TEXT("Shift.Proxies.Echo"));
    ON_SCOPE_EXIT
    {
        Rules.Tags.Remove(TEXT("Shift.Proxies.Rules"));
        Lift.Tags.Remove(TEXT("Shift.Proxies.Lift"));
        Echo.Tags.Remove(TEXT("Shift.Proxies.Echo"));
    };
    UFunction* Function = Probe.FindFunction(TEXT("VerifyProxies"));
    if (!Function)
        return TEXT("Missing VerifyProxies.");
    const auto* Input = FindFProperty<FIntProperty>(Function, TEXT("Value"));
    const auto* Output = FindFProperty<FIntProperty>(Function, TEXT("ReturnValue"));
    if (!Input || !Output)
        return TEXT("Invalid VerifyProxies signature.");
    FStructOnScope Args(Function);
    void* Data = Args.GetStructMemory();
    Input->SetPropertyValue_InContainer(Data, 37);
    Probe.ProcessEvent(Function, Data);
    if (const int32 Value = Output->GetPropertyValue_InContainer(Data); Value != 38)
        return FString::Printf(TEXT("VerifyProxies returned %d instead of 38."), Value);
    if (Flags->GetPropertyValue_InContainer(&Lab) != Before || Reach->GetPropertyValue_InContainer(&Lab) != 321.f ||
        Count->GetPropertyValue_InContainer(&Rules) != 37 || Cells->GetPropertyValue_InContainer(&Echo) != 38)
        return TEXT("Proxy writes did not reach their actual targets or changed the read-only flags.");
    if (Progress->GetPropertyValue_InContainer(&Lift) != .5f || !FMath::IsNearlyEqual(Lift.GetActorLocation().Z, 134.0))
        return TEXT("Calling Drive did not update the original Lift progress and location.");
    return {};
}

class FCheck final : public IAutomationLatentCommand
{
    enum class EStage { Compile, Play, Stop, FirstSave, SecondSave, Removed };
    EStage Stage = EStage::Compile;
    FAutomationTestBase& Test;
    bool bNative;
    TStrongObjectPtr<UBlueprint> EchoBP;
    TStrongObjectPtr<UBlueprint> Watched;
    FString WatchFile;

    bool SaveWatch(FName Name)
    {
        FEdGraphPinType Integer;
        Integer.PinCategory = UEdGraphSchema_K2::PC_Int;
        if (!Watched.IsValid() || !FBlueprintEditorUtils::AddMemberVariable(Watched.Get(), Name, Integer, TEXT("0")))
            return false;
        FKismetEditorUtilities::CompileBlueprint(Watched.Get(), EBlueprintCompileOptions::SkipSave);
        FSavePackageArgs Args;
        Args.TopLevelFlags = RF_Public | RF_Standalone;
        Args.SaveFlags = SAVE_NoError;
        return Watched->Status != BS_Error &&
            UPackage::SavePackage(Watched->GetOutermost(), Watched.Get(), *WatchFile, Args);
    }
    double Deadline = FPlatformTime::Seconds() + 120.0;

    bool Fail(const FString& Reason)
    {
        Test.AddError(Reason);
        if (GEditor->IsPlaySessionInProgress())
            FEndPlayMapCommand().Update();
        return true;
    }

  public:
    FCheck(FAutomationTestBase& InTest, bool bInNative) : Test(InTest), bNative(bInNative) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(FString::Printf(TEXT("Timed out in ShiftProxies stage %d."), int32(Stage)));
        if (FUnrealNetActions::IsBusy())
            return false;
        if (Stage == EStage::Stop && FParse::Param(FCommandLine::Get(), TEXT("OrbitWatchTest")))
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            const FString Path = TEXT("/Game/UnrealNet/Tests/BP_OrbitWatchProbe");
            WatchFile = FPackageName::LongPackageNameToFilename(Path, FPackageName::GetAssetPackageExtension());
            if (FindPackage(nullptr, *Path) || FPaths::FileExists(WatchFile))
                return Fail(TEXT("An unrelated Blueprint occupies the watcher probe path."));
            Watched.Reset(FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), CreatePackage(*Path),
                TEXT("BP_OrbitWatchProbe"), BPTYPE_Normal));
            if (!Watched.IsValid())
                return Fail(TEXT("Cannot create the watcher Blueprint."));
            FAssetRegistryModule::AssetCreated(Watched.Get());
            if (!SaveWatch(TEXT("ObservedFirst")))
                return Fail(TEXT("Cannot save the watcher Blueprint."));
            Stage = EStage::FirstSave;
            return false;
        }
        if (Stage >= EStage::FirstSave)
        {
            FString Code;
            if (!FFileHelper::LoadFileToString(Code, *(FPaths::ProjectDir() / TEXT("Managed/UnrealNetBlueprints.g.cs"))) ||
                !Code.Contains(TEXT("BP_CalibrationProxy")))
                return false;
            if (Stage == EStage::FirstSave)
            {
                if (!Code.Contains(TEXT("@ObservedFirst")))
                    return false;
                if (!SaveWatch(TEXT("ObservedSecond")))
                    return Fail(TEXT("Cannot resave the watcher Blueprint."));
                Stage = EStage::SecondSave;
                return false;
            }
            if (Stage == EStage::SecondSave)
            {
                if (!Code.Contains(TEXT("@ObservedSecond")) || !Code.Contains(TEXT("@ObservedFirst")))
                    return false;
                if (!IFileManager::Get().Delete(*WatchFile, true))
                    return Fail(TEXT("Cannot remove the watcher fixture."));
                FAssetRegistryModule::AssetDeleted(Watched.Get());
                Stage = EStage::Removed;
                return false;
            }
            if (Code.Contains(TEXT("BP_OrbitWatchProbe")))
                return false;
            Test.AddInfo(TEXT("Verified Blueprint creation, incremental member sync and removal."));
        }
        if (Stage == EStage::Stop || Stage == EStage::Removed)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            Test.AddInfo(bNative ? TEXT("Verified ShiftProxies Native.") : TEXT("Verified ShiftProxies Dynamic."));
            return true;
        }
        UClass* Type = Resolve(bNative);
        if (!IsValid(Type) || Type->HasAnyClassFlags(CLASS_Native) != bNative || !Type->IsChildOf<AActor>())
            return Fail(TEXT("Expected the selected native or dynamic ShiftProxies actor."));
        if (Stage == EStage::Compile)
        {
            if (!bNative && !FUnrealNetActions::Succeeded())
                return Fail(TEXT("Failed to compile the dynamic Blueprint proxy actor."));
            EchoBP.Reset(BuildEcho());
            if (!EchoBP.IsValid())
                return Fail(TEXT("Could not compile a temporary Blueprint with a Cells variable and EchoPower function."));
            UWorld* World = GEditor->GetEditorWorldContext().World();
            FActorSpawnParameters Params;
            Params.ObjectFlags = RF_Transient | RF_NonPIEDuplicateTransient | RF_Transactional;
            Params.bCreateActorPackage = false;
            if (!World || !World->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params))
                return Fail(TEXT("Could not place the ShiftProxies actor."));
            FStartPIECommand(false).Update();
            Stage = EStage::Play;
            return false;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay() || World->GetTimeSeconds() < .1f)
            return false;
        TActorIterator<AActor> It(World, Type);
        const auto* Marker = FindFProperty<FIntProperty>(Type, TEXT("ProxyStage"));
        if (!It || !Marker)
            return Fail(TEXT("Missing the proxy actor or marker in PIE."));
        if (Marker->GetPropertyValue_InContainer(*It) == 0)
            return false;
        UClass* Other = bNative ? FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftSecondMeter"))
                               : FUnrealNetReflection::Find(TEXT("PowerShiftManaged.AShiftSecondMeter"));
        if (!VerifyContract(**It, Other))
            return Fail(TEXT("Shared managed interface or multi-pin dispatch failed."));
        AActor* Lab = nullptr;
        AActor* Lift = nullptr;
        for (TActorIterator<AActor> Actor(World); Actor; ++Actor)
        {
            const FString Path = Actor->GetClass()->GetPathName();
            if (Path == TEXT("/Game/PowerShift/Blueprints/BP_Calibration.BP_Calibration_C"))
                Lab = *Actor;
            else if (Path == TEXT("/Game/PowerShift/Blueprints/BP_Lift.BP_Lift_C"))
                Lift = *Actor;
        }
        if (!Lab || !Lift)
            return World->GetTimeSeconds() < 5.f ? false : Fail(TEXT("PowerShift did not start the original lab and lifts."));
        const auto* Logic = FindFProperty<FObjectProperty>(Lab->GetClass(), TEXT("Logic"));
        auto* Rules = Logic ? Cast<AActor>(Logic->GetObjectPropertyValue_InContainer(Lab)) : nullptr;
        if (!Rules || Rules->GetClass()->GetPathName() != TEXT("/Game/PowerShift/Blueprints/BP_Rules.BP_Rules_C"))
            return Fail(TEXT("The lab did not create BP_Rules."));
        FActorSpawnParameters Params;
        Params.ObjectFlags = RF_Transient;
        auto* Echo = World->SpawnActor<AActor>(EchoBP->GeneratedClass, FVector::ZeroVector, FRotator::ZeroRotator, Params);
        if (!Echo)
            return Fail(TEXT("Could not create the temporary Blueprint actor in PIE."));
        const FIntProperty* Hits = FindFProperty<FIntProperty>(Type, TEXT("HitCount"));
        if (!Hits || Hits->GetPropertyValue_InContainer(*It) != 0 ||
            It->TakeDamage(10.f, FDamageEvent(), nullptr, Lab) != 6.25f ||
            It->TakeDamage(4.f, FDamageEvent(), nullptr, Lab) != 3.25f ||
            Hits->GetPropertyValue_InContainer(*It) != 2)
            return Fail(TEXT("Expected exactly one inherited C# damage handler and one UE parent call per hit."));
        const FString Error = Verify(**It, *Lab, *Rules, *Lift, *Echo);
        Echo->Destroy();
        if (!Error.IsEmpty() || Marker->GetPropertyValue_InContainer(*It) != 7)
            return Fail(FString::Printf(TEXT("Proxy failure at managed stage %d. %s"),
                                        Marker->GetPropertyValue_InContainer(*It), *Error));
        FEndPlayMapCommand().Update();
        Stage = EStage::Stop;
        return false;
    }
};
} // namespace UnrealNetShiftProxies

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftProxiesTest, "UnrealNet.Editor.ShiftProxies",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftProxiesTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftProxies="), Mode))
    {
        AddInfo(TEXT("Skipped. Run Test-ShiftProxies.ps1 with a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    const bool bNative = Mode == TEXT("Native");
    if ((!bNative && Mode != TEXT("Dynamic")) || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftProxiesProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftProxies.ps1 in a clean temporary PowerShiftManaged project."));
        return false;
    }
    constexpr TCHAR MapPath[] = TEXT("/Game/PowerShift/Calibration");
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!World || World->GetOutermost()->GetName() != MapPath)
    {
        const FString File = FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
        World = UEditorLoadingAndSavingUtils::LoadMap(File);
    }
    if (!World || World->GetOutermost()->GetName() != MapPath ||
        (!bNative && !FUnrealNetActions::Start(TEXT("compile"))))
    {
        AddError(TEXT("Cannot load Calibration or start the ShiftProxies compile."));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftProxies::FCheck(*this, bNative));
    return true;
}

#endif
