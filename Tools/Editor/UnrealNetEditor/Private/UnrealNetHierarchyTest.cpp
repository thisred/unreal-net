#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetClassSpec.h"
#include "UnrealNetDynamicActor.h"
#include "UnrealNetReflection.h"

#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "OrbitBlueprintComponent.h"
#include "OrbitBlueprintObject.h"
#include "OrbitManagedActor.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

#include <type_traits>

namespace UnrealNetSavedHierarchy
{
using FSchemas = TMap<FString, uint64>;
bool CheckPinMigration(FString& Error);

bool ReadSchemas(FSchemas& Schemas)
{
    const FString Path = FPaths::ProjectDir() / TEXT("Binaries/UnrealNet/Win64/Managed/EditorTypes.json");
    FString Source;
    TSharedPtr<FJsonObject> Data;
    if (!FFileHelper::LoadFileToString(Source, *Path) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Data) || !Data.IsValid())
        return false;
    for (const TCHAR* Group : {TEXT("actors"), TEXT("components"), TEXT("objects")})
    {
        const TArray<TSharedPtr<FJsonValue>>* Classes = nullptr;
        if (!Data->TryGetArrayField(Group, Classes))
            return false;
        for (const auto& Entry : *Classes)
        {
            const auto& Item = Entry->AsObject();
            FString Name, Hash;
            if (!Item.IsValid() || !Item->TryGetStringField(TEXT("managedName"), Name) ||
                !Item->TryGetStringField(TEXT("schema"), Hash))
                return false;
            Schemas.Add(Name, FCString::Strtoui64(*Hash, nullptr, 16));
        }
    }
    return true;
}

bool CheckDefaultComponents(UClass* Leaf, bool bSaved, FString& Error)
{
    // Saving AHiPawnItem should also save both component classes and the
    // unrelated Stand that shares its Cell class, without creating BP_ children.
    const FString Prefix = FString(FApp::GetProjectName()) + TEXT(".");
    for (const TCHAR* Name : {TEXT("UHiCell"), TEXT("UHiHinge"), TEXT("AHiStand")})
    {
        FUnrealNetClassSpec Spec;
        Spec.NativeName = Name;
        UClass* Type = FUnrealNetReflection::Find(Prefix + Name);
        const FString Path = UnrealNetAssets::ParentPath(Spec);
        if (!IsValid(Type) ||
            (bSaved ? Type->GetOutermost()->GetName() != Path : Type->GetOutermost() != GetTransientPackage()) ||
            FPackageName::DoesPackageExist(Path) != bSaved ||
            FPaths::FileExists(UnrealNetAssets::DescriptionPath(Spec)) != bSaved ||
            UnrealNetAssets::Exists(UnrealNetAssets::ChildPath(Spec)))
        {
            Error = TEXT("Invalid default component dependency at ") + Path;
            return false;
        }
    }
    const auto Check = [&Error](UClass* Owner, FName Name, UClass* Type)
    {
        const auto* Blueprint = Cast<UBlueprint>(Owner->ClassGeneratedBy);
        const auto* Script = Blueprint ? Blueprint->SimpleConstructionScript.Get() : nullptr;
        const auto* Node = Script ? Script->FindSCSNode(Name) : nullptr;
        const auto* Field = FindFProperty<FObjectProperty>(Owner, Name);
        if (!Node || Node->ComponentClass != Type || !IsValid(Node->ComponentTemplate) ||
            Node->ComponentTemplate->GetClass() != Type || !Field || Field->GetOwnerClass() != Owner ||
            Field->PropertyClass != Type)
        {
            Error = TEXT("Invalid SCS template or reflected field for ") + Owner->GetName() + TEXT(".") + Name.ToString();
            return false;
        }
        return true;
    };
    UClass* Stand = FUnrealNetReflection::Find(Prefix + TEXT("AHiStand"));
    UClass* Cell = FUnrealNetReflection::Find(Prefix + TEXT("UHiCell"));
    UClass* Hinge = FUnrealNetReflection::Find(Prefix + TEXT("UHiHinge"));
    UClass* Unit = Leaf->GetSuperClass();
    return Check(Unit->GetSuperClass(), TEXT("BasePlate"), USceneComponent::StaticClass()) &&
           Check(Unit, TEXT("Guide"), USceneComponent::StaticClass()) &&
           Check(Leaf, TEXT("Cell"), Cell) && Check(Leaf, TEXT("Hinge"), Hinge) &&
           Check(Leaf, TEXT("Pointer"), USceneComponent::StaticClass()) &&
           Check(Stand, TEXT("Cell"), Cell) && Check(Stand, TEXT("Marker"), USceneComponent::StaticClass());
}

template <typename THost>
bool CheckLayer(UClass* Type, UClass* Parent, UClass* Root, UClass* Leaf, const FUnrealNetClassSpec& Spec)
{
    if (!IsValid(Type) || Type->GetSuperClass() != Parent || Type->HasAnyClassFlags(CLASS_Abstract) != (Type == Root))
        return false;
    const auto* Blueprint = Cast<UBlueprint>(Type->ClassGeneratedBy);
    const auto* Defaults = Cast<THost>(Type->GetDefaultObject());
    if (!IsValid(Blueprint) || Blueprint->ParentClass != Parent || Blueprint->GeneratedClass != Type ||
        Blueprint->Status == BS_Error || !IsValid(Defaults) || Defaults->GetClass() != Type ||
        Defaults->GetManagedName() != Spec.ManagedName || !Spec.Schema || Defaults->GetManagedSchema() != Spec.Schema)
        return false;

    const auto* Score = Type->FindFunctionByName(TEXT("Score"));
    const auto* Describe = Type->FindFunctionByName(TEXT("DescribePoints"));
    const auto* ReadBonus = Type->FindFunctionByName(TEXT("ReadBonus"));
    if (!Score || Score->GetOuter() != Root || !Score->HasAnyFunctionFlags(FUNC_BlueprintCallable) ||
        Score->NumParms != 3 || !FindFProperty<FIntProperty>(Score, TEXT("Delta")) ||
        !FindFProperty<FIntProperty>(Score, TEXT("Offset")) ||
        !CastField<FIntProperty>(Score->GetReturnProperty()) || !Describe || Describe->GetOuter() != Root ||
        (Leaf ? !ReadBonus || ReadBonus->GetOuter() != Leaf : ReadBonus != nullptr))
        return false;
    const auto HasField = [Type, Defaults](FName Name, UClass* DeclaredOn, int32 Value)
    {
        const auto* Field = FindFProperty<FIntProperty>(Type, Name);
        return Field && Field->GetOwnerClass() == DeclaredOn && Field->GetPropertyValue_InContainer(Defaults) == Value;
    };
    if (!HasField(TEXT("Points"), Root, 17) || !HasField(TEXT("Capacity"), Root, 30) ||
        (Leaf ? !HasField(TEXT("Bonus"), Leaf, 5) : Type->FindPropertyByName(TEXT("Bonus")) != nullptr))
        return false;

    // The actor bridge exposes slots through a live owner. Components and objects can also
    // exercise the inherited slot prefix directly on the CDO, before a PIE world exists.
    if constexpr (std::is_base_of_v<AOrbitBlueprintActor, THost>)
    {
        if (Type != Root && !HasField(TEXT("Factor"), Leaf ? Leaf->GetSuperClass() : Type, 3))
            return false;
    }
    else
    {
        uint64 Value = 0;
        if (Defaults->ReadScriptValue(0, Value) || Value != 30 || Defaults->ReadScriptValue(1, Value) || Value != 17 ||
            (Leaf && (Defaults->ReadScriptValue(2, Value) || Value != 5)))
            return false;
    }
    return true;
}

template <typename THost>
bool CheckFamily(const FSchemas& Schemas, bool bReopen, const TArray<FString>& Names, FString& Error)
{
    TArray<FUnrealNetClassSpec> Family;
    for (const FString& Name : Names)
    {
        auto& Spec = Family.AddDefaulted_GetRef();
        Spec.NativeName = Name;
        Spec.ManagedName = FString(FApp::GetProjectName()) + TEXT(".") + Name;
        Spec.Schema = Schemas.FindRef(Spec.ManagedName);
    }
    auto CheckChain = [&](bool bSaved)
    {
        UClass* Parent = THost::StaticClass();
        UClass* Root = FUnrealNetReflection::Find(Family[0].ManagedName);
        for (int32 Index = 0; Index < Family.Num(); ++Index)
        {
            const auto& Spec = Family[Index];
            UClass* Type = FUnrealNetReflection::Find(Spec.ManagedName);
            const bool bLeaf = Index == Family.Num() - 1;
            const FString Path = UnrealNetAssets::ParentPath(Spec);
            if (!CheckLayer<THost>(Type, Parent, Root, bLeaf ? Type : nullptr, Spec) ||
                (bSaved ? Type->GetOutermost()->GetName() != Path : Type->GetOutermost() != GetTransientPackage()) ||
                FPackageName::DoesPackageExist(Path) != bSaved ||
                FPaths::FileExists(UnrealNetAssets::DescriptionPath(Spec)) != bSaved ||
                (!bLeaf && UnrealNetAssets::Exists(UnrealNetAssets::ChildPath(Spec))))
            {
                Error = FString::Printf(TEXT("Invalid %s hierarchy at %s"), bSaved ? TEXT("saved") : TEXT("transient"),
                                        *Spec.ManagedName);
                return false;
            }
            Parent = Type;
        }
        if constexpr (std::is_base_of_v<AOrbitBlueprintActor, THost>)
            return CheckDefaultComponents(Parent, bSaved, Error);
        else
            return true;
    };

    const auto& Spec = Family.Last();
    UClass* Created = nullptr;
    if (!bReopen)
    {
        if (!CheckChain(false))
            return false;
        FString Rejection;
        if (FUnrealNetReflection::Persist(Family[0].NativeName, Rejection) || !Rejection.Contains(TEXT("abstract")))
        {
            Error = TEXT("Expected abstract Blueprint creation to be rejected for ") + Family[0].ManagedName;
            return false;
        }
        if (!CheckChain(false))
            return false;
        Created = FUnrealNetReflection::Persist(Spec.NativeName, Error);
        if (!Created)
            return false;
    }
    // Check the registered classes before loading the child so its dependencies cannot hide a startup failure.
    if (!CheckChain(true))
        return false;
    UClass* Root = FUnrealNetReflection::Find(Family[0].ManagedName);
    UClass* Leaf = FUnrealNetReflection::Find(Spec.ManagedName);
    const FString Path = UnrealNetAssets::ChildPath(Spec);
    const FString ObjectPath = Path + TEXT(".") + FPackageName::GetLongPackageAssetName(Path);
    UBlueprint* Child = LoadObject<UBlueprint>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn);
    UClass* Type = IsValid(Child) ? Child->GeneratedClass.Get() : nullptr;
    if (!FPackageName::DoesPackageExist(Path) || (Created && Type != Created) ||
        !CheckLayer<THost>(Type, Leaf, Root, Leaf, Spec))
    {
        Error = TEXT("Invalid user Blueprint or inherited defaults at ") + Path;
        return false;
    }

    // Simulate stale copies left on a user CDO after its generated parent was recompiled.
    auto* Defaults = CastChecked<THost>(Type->GetDefaultObject());
    const auto* Name = FindFProperty<FStrProperty>(Type, TEXT("ManagedClassName"));
    const auto* Schema = FindFProperty<FUInt64Property>(Type, TEXT("ManagedSchema"));
    if (!Name || !Schema)
    {
        Error = TEXT("Missing descriptor fields on ") + Path;
        return false;
    }
    TGuardValue<FString> StaleName(*Name->ContainerPtrToValuePtr<FString>(Defaults), FString());
    TGuardValue<uint64> StaleSchema(*Schema->ContainerPtrToValuePtr<uint64>(Defaults), 0);
    if (Defaults->GetManagedName() != Spec.ManagedName || Defaults->GetManagedSchema() != Spec.Schema)
    {
        Error = TEXT("User Blueprint did not resolve the nearest generated class at ") + Path;
        return false;
    }
    return true;
}

bool CallInt(UObject* Object, UClass* DeclaredOn, FName Method, int32 InputCount, int32 Expected)
{
    UFunction* Function = Object->FindFunction(Method);
    if (!Function || Function->GetOuter() != DeclaredOn || Function->NumParms != InputCount + 1 ||
        !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable))
        return false;
    const auto* Result = CastField<FIntProperty>(Function->GetReturnProperty());
    const auto* Delta = FindFProperty<FIntProperty>(Function, TEXT("Delta"));
    const auto* Offset = FindFProperty<FIntProperty>(Function, TEXT("Offset"));
    if (!Result || (InputCount >= 1) != (Delta != nullptr) || (InputCount == 2) != (Offset != nullptr))
        return false;
    FStructOnScope Args(Function);
    if (Delta)
        Delta->SetPropertyValue_InContainer(Args.GetStructMemory(), 2);
    if (Offset)
        Offset->SetPropertyValue_InContainer(Args.GetStructMemory(), 7);
    Object->ProcessEvent(Function, Args.GetStructMemory());
    return Result->GetPropertyValue_InContainer(Args.GetStructMemory()) == Expected;
}

bool CheckInheritedDelegate(UObject* Wallet, UClass* Root, int32 Visit)
{
    UClass* Type = Wallet->GetClass();
    const auto* Event = FindFProperty<FMulticastDelegateProperty>(Type, TEXT("PointsChanged"));
    const auto* Receipt = FindFProperty<FIntProperty>(Type, TEXT("Receipt"));
    UFunction* Handler = Wallet->FindFunction(TEXT("ReceivePoints"));
    if (!Event || Event->GetOwnerClass() != Root || !Event->HasAnyPropertyFlags(CPF_BlueprintAssignable) ||
        !Event->SignatureFunction || !Handler || Handler->GetOuter() != Type ||
        !Handler->IsSignatureCompatibleWith(Event->SignatureFunction) || !Receipt || Receipt->GetOwnerClass() != Type)
        return false;

    // Bind once on the original UObject. Both DLL replacements must keep this UE subscription alive.
    FScriptDelegate Listener;
    Listener.BindUFunction(Wallet, Handler->GetFName());
    if (Visit == 1)
        Event->AddDelegate(Listener, Wallet);
    Receipt->SetPropertyValue_InContainer(Wallet, 0);
    const int32 Expected = 17 + Visit + 2;
    const bool bNotified = CallInt(Wallet, Root, TEXT("Notify"), 1, Expected);
    if (Visit == 3)
        Event->RemoveDelegate(Listener, Wallet);
    return bNotified && Receipt->GetPropertyValue_InContainer(Wallet) == Expected;
}
} // namespace UnrealNetSavedHierarchy

FString CheckDynamicHierarchy(AActor* Owner, int32 Revision, int32 Visit)
{
    using namespace UnrealNetSavedHierarchy;
    if (!IsValid(Owner))
        return TEXT("Missing the hierarchy fixture's Beacon.");
    const FString Prefix = FString(FApp::GetProjectName()) + TEXT(".");
    const auto Check = [&](const TCHAR* RootName, const TCHAR* LeafName, FName Reference) -> FString
    {
        UClass* Root = FUnrealNetReflection::Find(Prefix + RootName);
        UClass* Leaf = FUnrealNetReflection::Find(Prefix + LeafName);
        if (!IsValid(Root) || !IsValid(Leaf) || !Leaf->IsChildOf(Root) || !Root->HasAnyClassFlags(CLASS_Abstract))
            return TEXT("Missing registered C# hierarchy for ") + FString(LeafName);
        UObject* Instance = nullptr;
        if (Reference.IsNone())
            Instance = Owner->FindComponentByClass(Leaf);
        else if (const auto* Field = FindFProperty<FObjectProperty>(Owner->GetClass(), Reference))
            Instance = Field->GetObjectPropertyValue_InContainer(Owner);
        if (!IsValid(Instance) || Instance->GetClass() != Leaf || Instance->GetWorld() != Owner->GetWorld())
            return TEXT("Missing PIE instance of ") + Leaf->GetName();
        const auto HasInt = [Instance, Leaf](FName Name, int32 Value)
        {
            const auto* Field = FindFProperty<FIntProperty>(Leaf, Name);
            return Field && Field->GetPropertyValue_InContainer(Instance) == Value;
        };
        if (!HasInt(TEXT("Capacity"), 30) || !HasInt(TEXT("Points"), 17 + Visit) || !HasInt(TEXT("Bonus"), 5))
            return TEXT("Missing inherited or local values on ") + Leaf->GetName();
        if (!CallInt(Instance, Root, TEXT("Available"), 0, 30 - (17 + Visit)) ||
            !CallInt(Instance, Root, TEXT("Score"), 2, 17 + Visit + 5 + 27 + 100 * Revision) ||
            !CallInt(Instance, Leaf, TEXT("ReadBonus"), 0, 5))
            return TEXT("Available, Score or ReadBonus did not reach the active DLL on ") + Leaf->GetName();
        if (Reference == TEXT("RetainedState") && !CheckInheritedDelegate(Instance, Root, Visit))
            return TEXT("The inherited PointsChanged subscription did not reach the current wallet.");
        return {};
    };
    FString Error = Check(TEXT("AHiRoot"), TEXT("AHiPawnItem"), TEXT("ActiveUnit"));
    if (Error.IsEmpty())
        Error = Check(TEXT("UHiBase"), TEXT("UHiWallet"), TEXT("RetainedState"));
    if (Error.IsEmpty())
        Error = Check(TEXT("UHiPower"), TEXT("UHiBattery"), NAME_None);
    if (Error.IsEmpty())
        Error = Check(TEXT("UHiNode"), TEXT("UHiMount"), NAME_None);
    return Error;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetSavedHierarchyTest, "UnrealNet.Editor.SavedHierarchy",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetSavedHierarchyTest::RunTest(const FString&)
{
    using namespace UnrealNetSavedHierarchy;
    if (!FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicHierarchy")))
    {
        AddInfo(TEXT("Skipped. Supply -UnrealNetDynamicHierarchy on the temporary inheritance fixture."));
        return true;
    }
    FSchemas Schemas;
    if (!ReadSchemas(Schemas))
    {
        AddError(TEXT("Could not read the inheritance fixture's EditorTypes.json."));
        return false;
    }
    const bool bReopen = FParse::Param(FCommandLine::Get(), TEXT("UnrealNetReopenHierarchy"));
    FString Error;
    if (!bReopen)
    {
        if (!CheckPinMigration(Error))
        {
            AddError(TEXT("Callable pin migration failed. ") + Error);
            return false;
        }
        AddInfo(TEXT("Verified Blueprint call links, defaults and graph identity after pin changes and rollback."));
    }
    if (!CheckFamily<AOrbitBlueprintRootActor>(Schemas, bReopen,
                                              {TEXT("AHiRoot"), TEXT("AHiUnit"), TEXT("AHiPawnItem")}, Error) ||
        !CheckFamily<UOrbitBlueprintObject>(Schemas, bReopen, {TEXT("UHiBase"), TEXT("UHiWallet")}, Error) ||
        !CheckFamily<UOrbitBlueprintComponent>(Schemas, bReopen, {TEXT("UHiPower"), TEXT("UHiBattery")}, Error) ||
        !CheckFamily<UOrbitBlueprintSceneComponent>(Schemas, bReopen, {TEXT("UHiNode"), TEXT("UHiMount")}, Error))
    {
        AddError(Error);
        return false;
    }
    AddInfo(TEXT("Verified saved C# hierarchies."));
    return true;
}

#endif
