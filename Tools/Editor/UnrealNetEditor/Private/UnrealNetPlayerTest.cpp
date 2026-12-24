#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetClassSpec.h"
#include "UnrealNetDynamicActor.h"
#include "UnrealNetReflection.h"

#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "OrbitManagedActor.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetPlayerFixture
{
const TCHAR* const Names[] = {TEXT("APlScout"), TEXT("APlHero"), TEXT("APlPilot")};

UClass* Lookup(const FString& Name)
{
    return FUnrealNetReflection::Find(FString(FApp::GetProjectName()) + TEXT(".") + Name);
}

bool SavedPair(UClass* Type, const FString& Name)
{
    FUnrealNetClassSpec Spec;
    Spec.NativeName = Name;
    const FString Path = UnrealNetAssets::ParentPath(Spec);
    return Type->GetOutermost()->GetName() == Path && FPackageName::DoesPackageExist(Path) &&
           FPaths::FileExists(UnrealNetAssets::DescriptionPath(Spec));
}

bool CheckSignal(AActor* Actor, const TCHAR* Name, int32 Revision, int32 Visit)
{
    UClass* Class = Lookup(Name);
    if (!IsValid(Actor) || Actor->GetClass() != Class)
        return false;
    UFunction* Function = Class->FindFunctionByName(TEXT("PlayerSignal"));
    const auto* Amount = Function ? FindFProperty<FIntProperty>(Function, TEXT("Amount")) : nullptr;
    const auto* Result = Function ? CastField<FIntProperty>(Function->GetReturnProperty()) : nullptr;
    const auto* Visits = FindFProperty<FIntProperty>(Class, TEXT("ProbeVisits"));
    if (!Amount || !Result || Function->NumParms != 2 || Function->GetOuter() != Class->GetSuperClass() ||
        !Visits || Visits->GetPropertyValue_InContainer(Actor) != 17 + Visit)
        return false;
    FStructOnScope Args(Function);
    Amount->SetPropertyValue_InContainer(Args.GetStructMemory(), 2);
    Actor->ProcessEvent(Function, Args.GetStructMemory());
    return Result->GetPropertyValue_InContainer(Args.GetStructMemory()) == 17 + Visit + 2 + 5 + 100 * Revision;
}
} // namespace UnrealNetPlayerFixture

FString CheckPlayerLayouts(bool bUpdated, bool bSaved)
{
    using namespace UnrealNetPlayerFixture;
    for (const TCHAR* Token : Names)
    {
        const FString Name(Token);
        UClass* Parent = Lookup(Name + TEXT("Base"));
        UClass* Leaf = Lookup(Name);
        UClass* Root = Name == TEXT("APlPilot") ? AOrbitBlueprintPlayerController::StaticClass() :
                       Name == TEXT("APlHero") ? AOrbitBlueprintCharacter::StaticClass() : AOrbitBlueprintPawn::StaticClass();
        if (!IsValid(Parent) || Parent->GetSuperClass() != Root || !Parent->HasAnyClassFlags(CLASS_Abstract) ||
            !IsValid(Leaf) || Leaf->GetSuperClass() != Parent || Leaf->HasAnyClassFlags(CLASS_Abstract))
            return TEXT("Invalid player hierarchy for ") + Name;
        const auto* Visits = FindFProperty<FIntProperty>(Leaf, TEXT("ProbeVisits"));
        const auto* Multiplier = FindFProperty<FIntProperty>(Leaf, TEXT("Multiplier"));
        const auto* Capacity = FindFProperty<FIntProperty>(Leaf, TEXT("Capacity"));
        const UObject* Defaults = Leaf->GetDefaultObject();
        if (!Visits || Visits->GetOwnerClass() != Parent || Visits->GetPropertyValue_InContainer(Defaults) != 17 ||
            !Multiplier || Multiplier->GetOwnerClass() != Leaf || Multiplier->GetPropertyValue_InContainer(Defaults) != 5 ||
            bUpdated != (Capacity != nullptr) ||
            (Capacity && (Capacity->GetOwnerClass() != Parent || Capacity->GetPropertyValue_InContainer(Defaults) != 30)))
            return TEXT("Missing inherited or local player properties on ") + Name;
        if (bSaved)
        {
            if (!SavedPair(Parent, Name + TEXT("Base")) || !SavedPair(Leaf, Name))
                return TEXT("Missing saved player hierarchy for ") + Name;
        }
        else if (Parent->GetOutermost() != GetTransientPackage() || Leaf->GetOutermost() != GetTransientPackage())
            return TEXT("Expected transient player Blueprints for ") + Name;
    }
    return {};
}

FString CheckDynamicPlayers(UWorld* World, int32 Revision, int32 Visit)
{
    using namespace UnrealNetPlayerFixture;
    const auto* Mode = World->GetAuthGameMode();
    auto* Pilot = World->GetFirstPlayerController();
    if (!Mode || Mode->GetClass()->GetPathName() != TEXT("/Script/OrbitBridge.OrbitPlayerGameMode") ||
        !IsValid(Pilot) || !Pilot->IsLocalController() || !CheckSignal(Pilot, TEXT("APlPilot"), Revision, Visit))
        return TEXT("GameMode did not create the registered local controller with a working inherited function.");
    APawn* Hero = Pilot->GetPawn();
    const auto* Spare = FindFProperty<FObjectProperty>(Pilot->GetClass(), TEXT("SparePawn"));
    auto* Scout = Spare ? Cast<APawn>(Spare->GetObjectPropertyValue_InContainer(Pilot)) : nullptr;
    if (!CheckSignal(Hero, TEXT("APlHero"), Revision, Visit) || Hero->GetController() != Pilot ||
        !CheckSignal(Scout, TEXT("APlScout"), Revision, Visit) || Scout->GetController())
        return TEXT("Incorrect player possession, dynamic Pawn class or active script dispatch.");
    return {};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetSavedPlayersTest, "UnrealNet.Editor.SavedPlayers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetSavedPlayersTest::RunTest(const FString&)
{
    using namespace UnrealNetPlayerFixture;
    if (!FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicPlayers")))
    {
        AddInfo(TEXT("Skipped. Supply -UnrealNetDynamicPlayers on the temporary player fixture."));
        return true;
    }
    FString Error;
    if (!FParse::Param(FCommandLine::Get(), TEXT("UnrealNetReopenPlayers")))
    {
        for (const TCHAR* Name : Names)
        {
            if (!FUnrealNetReflection::Persist(Name, Error))
            {
                AddError(Error);
                return false;
            }
        }
    }
    Error = CheckPlayerLayouts(true, true);
    if (!Error.IsEmpty())
    {
        AddError(Error);
        return false;
    }
    for (const TCHAR* Name : Names)
    {
        FUnrealNetClassSpec Spec;
        Spec.NativeName = Name;
        const FString Path = UnrealNetAssets::ChildPath(Spec);
        const FString ObjectPath = Path + TEXT(".") + FPackageName::GetLongPackageAssetName(Path);
        auto* Child = LoadObject<UBlueprint>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn);
        if (!FPackageName::DoesPackageExist(Path) || !IsValid(Child) || Child->Status == BS_Error ||
            !Child->GeneratedClass || Child->GeneratedClass->GetSuperClass() != Lookup(Name))
        {
            AddError(TEXT("Invalid player child Blueprint at ") + Path);
            return false;
        }
    }
    AddInfo(TEXT("Verified saved C# player classes."));
    return true;
}

#endif
