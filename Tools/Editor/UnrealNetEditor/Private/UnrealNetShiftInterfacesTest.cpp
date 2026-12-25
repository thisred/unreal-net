#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"

#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "OrbitScriptTypes.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/ScriptInterface.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

// Other projects compile this test without the temporary interface. Only the prepared probe has the UHT thunk.
class ORBITBRIDGE_API IShiftPower;

namespace UnrealNetShiftInterfaces
{
template <typename T>
bool ExecuteNative(AActor& Relay, AActor& Booster)
{
    if constexpr (requires { T::Execute_Charge(&Relay, 4); })
        return T::Execute_Charge(&Relay, 4) == 14 && T::Execute_Charge(&Booster, 5) == 35;
    else
        return false;
}

bool Call(AActor& Holder, FName Method, int32 Amount, int32 Expected, AActor* Source = nullptr)
{
    UFunction* Fn = Holder.FindFunction(Method);
    if (!Fn)
        return false;
    const auto* Input = FindFProperty<FIntProperty>(Fn, TEXT("Amount"));
    const auto* Result = FindFProperty<FIntProperty>(Fn, TEXT("ReturnValue"));
    if (!Input || !Result)
        return false;
    FStructOnScope Args(Fn);
    void* Data = Args.GetStructMemory();
    if (Method == TEXT("RouteCharge"))
    {
        const auto* Actor = FindFProperty<FObjectProperty>(Fn, TEXT("Source"));
        if (!Actor || Actor->PropertyClass != AActor::StaticClass())
            return false;
        Actor->SetObjectPropertyValue_InContainer(Data, Source);
    }
    Input->SetPropertyValue_InContainer(Data, Amount);
    Holder.ProcessEvent(Fn, Data);
    const int32 Actual = Result->GetPropertyValue_InContainer(Data);
    if (Actual != Expected)
        UE_LOG(LogTemp, Error, TEXT("ShiftInterfaces %s returned %d, expected %d"), *Method.ToString(), Actual, Expected);
    return Actual == Expected;
}

int32 Read(AActor& Actor, FName Name)
{
    const auto* Field = FindFProperty<FIntProperty>(Actor.GetClass(), Name);
    return Field ? Field->GetPropertyValue_InContainer(&Actor) : -1;
}

FString Verify(AActor& Holder, AActor& Relay, AActor& Booster)
{
    UClass* Contract = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftPower"));
    UFunction* Charge = Contract ? Contract->FindFunctionByName(TEXT("Charge")) : nullptr;
    if (!Contract || !Contract->HasAllClassFlags(CLASS_Interface | CLASS_Native) || !Charge ||
        !Charge->HasAnyFunctionFlags(FUNC_BlueprintEvent) || !FindFProperty<FIntProperty>(Charge, TEXT("Units")) ||
        !CastField<FIntProperty>(Charge->GetReturnProperty()) || Holder.GetClass()->ImplementsInterface(Contract) ||
        !Relay.GetClass()->ImplementsInterface(Contract) || !Booster.GetClass()->ImplementsInterface(Contract) ||
        !Relay.GetNativeInterfaceAddress(Contract) || !Booster.GetNativeInterfaceAddress(Contract))
        return TEXT("Missing native IShiftPower, its reflected Charge method or the two implementations.");
    const auto* Field = FindFProperty<FInterfaceProperty>(Holder.GetClass(), TEXT("Target"));
    if (!Field || Field->InterfaceClass != Contract || !Field->HasAllPropertyFlags(CPF_BlueprintVisible) ||
        Field->HasAnyPropertyFlags(CPF_BlueprintReadOnly) ||
        Field->GetPropertyValue_InContainer(Holder.GetClass()->GetDefaultObject()).GetObject() ||
        Field->GetPropertyValue_InContainer(&Holder).GetObject() || Read(Holder, TEXT("InterfacesStage")) != 1)
        return TEXT("The reflected TScriptInterface<IShiftPower> property is missing or non-empty.");

    const auto Matches = [&](AActor* Expected)
    {
        const FScriptInterface& Value = Field->GetPropertyValue_InContainer(&Holder);
        return Value.GetObject() == Expected &&
               Value.GetInterface() == (Expected ? Expected->GetNativeInterfaceAddress(Contract) : nullptr);
    };
    if (!ExecuteNative<IShiftPower>(Relay, Booster) || Read(Relay, TEXT("StoredCharge")) != 14 ||
        Read(Booster, TEXT("StoredCharge")) != 35)
        return TEXT("The generated IShiftPower::Execute_Charge thunk did not dispatch to both C# implementations.");
    if (!Call(Holder, TEXT("RouteCharge"), 3, 17, &Relay) || !Matches(&Relay) ||
        !Call(Holder, TEXT("RouteCharge"), 19, -2, &Holder) || !Matches(&Relay))
        return TEXT("C# did not publish or retain the expected UE interface reference.");

    FScriptInterface Native;
    Native.SetObject(&Booster);
    Native.SetInterface(Booster.GetNativeInterfaceAddress(Contract));
    Field->SetPropertyValue_InContainer(&Holder, Native);
    if (!Call(Holder, TEXT("ApplyCharge"), 2, 41) || !Matches(&Booster) ||
        !Call(Holder, TEXT("RouteCharge"), 1, 44, &Booster) || !Matches(&Booster) ||
        Read(Relay, TEXT("StoredCharge")) != 17 || Read(Booster, TEXT("StoredCharge")) != 44)
        return TEXT("C# did not resolve the native interface assignment to the second implementation.");
    if (!Call(Holder, TEXT("RouteCharge"), 0, 0) || !Matches(nullptr) ||
        !Call(Holder, TEXT("ApplyCharge"), 1, -1))
        return TEXT("Clearing the interface left an object or stale implementation.");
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
            return Fail(TEXT("Timed out in the ShiftInterfaces PIE test."));
        if (bStopping)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            Test.AddInfo(TEXT("Verified ShiftInterfaces Native."));
            return true;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay())
            return false;
        auto FindActor = [World](const TCHAR* Path) -> AActor*
        {
            if (auto* Class = FindObject<UClass>(nullptr, Path))
                for (TActorIterator<AActor> It(World, Class); It; ++It)
                    return *It;
            return nullptr;
        };
        AActor* Holder = FindActor(TEXT("/Script/OrbitBridge.ShiftInterfacesProbe"));
        AActor* Relay = FindActor(TEXT("/Script/OrbitBridge.ShiftRelay"));
        AActor* Booster = FindActor(TEXT("/Script/OrbitBridge.ShiftBooster"));
        if (!Holder || !Relay || !Booster)
            return Fail(TEXT("The prepared ShiftInterfaces actors did not enter PIE."));
        if (Read(*Holder, TEXT("InterfacesStage")) == 0 || Read(*Relay, TEXT("StoredCharge")) == 0 ||
            Read(*Booster, TEXT("StoredCharge")) == 0)
            return false;
        const FString Error = Verify(*Holder, *Relay, *Booster);
        if (!Error.IsEmpty())
            return Fail(Error);
        FEndPlayMapCommand().Update();
        bStopping = true;
        return false;
    }
};
} // namespace UnrealNetShiftInterfaces

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftInterfacesTest, "UnrealNet.Editor.ShiftInterfaces",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftInterfacesTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftInterfaces="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftInterfaces.ps1 in a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (Mode != TEXT("Native") || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftInterfacesProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftInterfaces.ps1 -Prepared in a clean temporary PowerShiftManaged project."));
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
    for (const TCHAR* Path : {TEXT("/Script/OrbitBridge.ShiftInterfacesProbe"), TEXT("/Script/OrbitBridge.ShiftRelay"),
                              TEXT("/Script/OrbitBridge.ShiftBooster")})
    {
        UClass* Type = FindObject<UClass>(nullptr, Path);
        if (!World || World->GetOutermost()->GetName() != MapPath || !IsValid(Type) ||
            !Type->HasAnyClassFlags(CLASS_Native) || !Type->IsChildOf<AActor>() ||
            !World->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params))
        {
            AddError(FString::Printf(TEXT("Cannot place %s. Run prepare and rebuild the editor."), Path));
            return false;
        }
    }
    FStartPIECommand(false).Update();
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftInterfaces::FCheck(*this));
    return true;
}

#endif
