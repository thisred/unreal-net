#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetReflection.h"

#include "Editor.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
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
#include "UObject/WeakObjectPtr.h"

namespace UnrealNetShiftWeak
{
UClass* Resolve(bool bNative)
{
    return bNative ? FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftWeakProbe"))
                   : FUnrealNetReflection::Find(TEXT("PowerShiftManaged.AShiftWeakProbe"));
}

const FWeakObjectProperty* WeakField(UClass* Owner, FName Name, UClass* Target)
{
    const auto* Field = FindFProperty<FWeakObjectProperty>(Owner, Name);
    return Field && Field->PropertyClass == Target && Field->HasAllPropertyFlags(CPF_BlueprintVisible) &&
                   !Field->HasAnyPropertyFlags(CPF_BlueprintReadOnly)
               ? Field : nullptr;
}

FString Verify(AActor& Observer, AActor& Subject)
{
    UClass* Type = Observer.GetClass();
    const auto* Actor = WeakField(Type, TEXT("WatchedActor"), AActor::StaticClass());
    const auto* Peer = WeakField(Type, TEXT("WatchedPeer"), Type);
    const auto* Part = WeakField(Type, TEXT("WatchedPart"), UActorComponent::StaticClass());
    const auto* Object = WeakField(Type, TEXT("WatchedObject"), UObject::StaticClass());
    const FWeakObjectProperty* Fields[] = {Actor, Peer, Part, Object};
    for (const auto* Field : Fields)
        if (!Field || !Field->GetPropertyValue_InContainer(&Observer).IsExplicitlyNull() ||
            !Field->GetPropertyValue_InContainer(Type->GetDefaultObject()).IsExplicitlyNull())
            return TEXT("Expected four empty, writable FWeakObjectProperty members with exact target classes.");

    auto* Watch = Type->FindFunctionByName(TEXT("WatchPeer"));
    auto* Clear = Type->FindFunctionByName(TEXT("ClearExpired"));
    const auto* Input = Watch ? FindFProperty<FObjectProperty>(Watch, TEXT("Subject")) : nullptr;
    const auto* Started = Watch ? FindFProperty<FIntProperty>(Watch, TEXT("ReturnValue")) : nullptr;
    const auto* Finished = Clear ? FindFProperty<FIntProperty>(Clear, TEXT("ReturnValue")) : nullptr;
    if (!Input || Input->PropertyClass != Type || !Started || !Finished || !Subject.GetRootComponent())
        return TEXT("Missing ShiftWeak reflected calls or target scene root.");
    {
        // The strong input exists only for this call. No reflected function exposes weak parameters.
        FStructOnScope Args(Watch);
        void* Data = Args.GetStructMemory();
        Input->SetObjectPropertyValue_InContainer(Data, &Subject);
        Observer.ProcessEvent(Watch, Data);
        const int32 Code = Started->GetPropertyValue_InContainer(Data);
        if (Code != 2)
            return FString::Printf(TEXT("Managed weak assignment or lookup failed (%d)."), Code);
    }
    const FWeakObjectPtr Victim = Actor->GetPropertyValue_InContainer(&Observer);
    const FWeakObjectPtr Root = Part->GetPropertyValue_InContainer(&Observer);
    const FWeakObjectPtr Entry = Object->GetPropertyValue_InContainer(&Observer);
    if (Victim.Get() != &Subject || Peer->GetPropertyValue_InContainer(&Observer).Get() != &Subject ||
        Root.Get() != Subject.GetRootComponent() || !Entry.IsValid() ||
        !Entry.Get()->GetClass()->GetName().Contains(TEXT("ShiftWeakRecord")))
        return TEXT("The native weak references do not point to the actor, root and transient record.");

    // The record is never explicitly destroyed. Keeping a strong UE reference to it would fail this collection.
    if (!Subject.Destroy() || Victim.IsValid())
        return TEXT("The weak target remained valid after Destroy.");
    CollectGarbage(RF_NoFlags, true);
    if (!Victim.IsStale() || !Root.IsStale() || !Entry.IsStale())
        return TEXT("A retained weak handle kept the actor, component or transient record alive.");
    for (const auto* Field : Fields)
        if (Field->GetPropertyValue_InContainer(&Observer).IsValid())
            return TEXT("A reflected weak reference remained valid after UE garbage collection.");

    FStructOnScope Args(Clear);
    Observer.ProcessEvent(Clear, Args.GetStructMemory());
    const int32 Code = Finished->GetPropertyValue_InContainer(Args.GetStructMemory());
    if (Code != 3)
        return FString::Printf(TEXT("Managed cached or reflected weak references were not invalidated or cleared (%d)."), Code);
    for (const auto* Field : Fields)
        if (!Field->GetPropertyValue_InContainer(&Observer).IsExplicitlyNull())
            return TEXT("Writing default did not clear a stale UE weak pointer.");
    return {};
}

class FCheck final : public IAutomationLatentCommand
{
    enum class EStage { Compile, Play, Stop };
    EStage Stage = EStage::Compile;
    FAutomationTestBase& Test;
    bool bNative;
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
            return Fail(FString::Printf(TEXT("Timed out in ShiftWeak stage %d."), int32(Stage)));
        if (FUnrealNetActions::IsBusy())
            return false;
        if (Stage == EStage::Stop)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            Test.AddInfo(bNative ? TEXT("Verified ShiftWeak Native.") : TEXT("Verified ShiftWeak Dynamic."));
            return true;
        }
        UClass* Type = Resolve(bNative);
        if (!IsValid(Type) || Type->HasAnyClassFlags(CLASS_Native) != bNative || !Type->IsChildOf<AActor>())
            return Fail(TEXT("Expected the selected native or dynamic ShiftWeak actor."));
        if (Stage == EStage::Compile)
        {
            if (!bNative && !FUnrealNetActions::Succeeded())
                return Fail(TEXT("Failed to compile the dynamic weak reference actor."));
            UWorld* World = GEditor->GetEditorWorldContext().World();
            FActorSpawnParameters Params;
            Params.ObjectFlags = RF_Transient | RF_NonPIEDuplicateTransient | RF_Transactional;
            Params.bCreateActorPackage = false;
            if (!World || !World->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params) ||
                !World->SpawnActor<AActor>(Type, FVector(0, 0, 25), FRotator::ZeroRotator, Params))
                return Fail(TEXT("Could not place the ShiftWeak observer and target."));
            FStartPIECommand(false).Update();
            Stage = EStage::Play;
            return false;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay())
            return false;
        AActor* Observer = nullptr;
        AActor* Subject = nullptr;
        for (TActorIterator<AActor> It(World, Type); It; ++It)
        {
            if (!Observer)
                Observer = *It;
            else if (!Subject)
                Subject = *It;
            else
                return Fail(TEXT("Expected exactly two temporary ShiftWeak actors in PIE."));
        }
        const auto* Marker = FindFProperty<FIntProperty>(Type, TEXT("WeakStage"));
        if (!Observer || !Subject || !Marker)
            return Fail(TEXT("Missing ShiftWeak actors or marker in PIE."));
        if (Marker->GetPropertyValue_InContainer(Observer) == 0 || Marker->GetPropertyValue_InContainer(Subject) == 0)
            return false;
        const FString Error = Verify(*Observer, *Subject);
        if (!Error.IsEmpty())
            return Fail(Error);
        FEndPlayMapCommand().Update();
        Stage = EStage::Stop;
        return false;
    }
};
} // namespace UnrealNetShiftWeak

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftWeakTest, "UnrealNet.Editor.ShiftWeak",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftWeakTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftWeak="), Mode))
    {
        AddInfo(TEXT("Skipped. Run Test-ShiftWeak.ps1 with a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    const bool bNative = Mode == TEXT("Native");
    if ((!bNative && Mode != TEXT("Dynamic")) || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftWeakProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftWeak.ps1 in a clean temporary PowerShiftManaged project."));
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
        AddError(TEXT("Cannot load Calibration or start the ShiftWeak compile."));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftWeak::FCheck(*this, bNative));
    return true;
}

#endif
