#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetClassSpec.h"
#include "UnrealNetDynamicActor.h"
#include "UnrealNetReflection.h"

#include "ComponentTypeRegistry.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "OrbitBlueprintComponent.h"
#include "SComponentClassCombo.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace UnrealNetSavedComponents
{
bool HasDispatch(UClass* Parent, FName Method, FName Dispatch)
{
    UFunction* Target = Parent->GetSuperClass()->FindFunctionByName(Dispatch);
    auto* Blueprint = Cast<UBlueprint>(Parent->ClassGeneratedBy);
    UEdGraph* Graph = Blueprint ? FindObjectFast<UEdGraph>(Blueprint, Method) : nullptr;
    if (!Graph || !Target)
        return false;
    TArray<UK2Node_CallFunction*> Calls;
    Graph->GetNodesOfClass(Calls);
    for (const UK2Node_CallFunction* Call : Calls)
    {
        const auto* Pin = Call->FindPin(TEXT("Method"), EGPD_Input);
        if (Pin && FName(*Pin->DefaultValue) == Method && Call->GetTargetFunction() == Target)
            return true;
    }
    return false;
}

bool HasInt(const UObject* Object, FName Name, int32 Value)
{
    const auto* Field = FindFProperty<FIntProperty>(Object->GetClass(), Name);
    return Field && Field->GetPropertyValue_InContainer(Object) == Value;
}

bool CheckMetadata(UClass* Type, bool bScene, bool bUpdated)
{
    if (!IsValid(Type)) return false;
    const auto Access = [](const FProperty* Property, bool bVisibleInstanceOnly)
    {
        const uint64 ReadOnly = CPF_BlueprintReadOnly | CPF_EditConst | CPF_DisableEditOnTemplate;
        return Property && Property->HasAllPropertyFlags(CPF_Edit | CPF_BlueprintVisible) &&
               !Property->HasAnyPropertyFlags(CPF_DisableEditOnInstance) &&
               (bVisibleInstanceOnly ? Property->HasAllPropertyFlags(ReadOnly) : !Property->HasAnyPropertyFlags(ReadOnly));
    };
    if (bScene)
        return Access(FindFProperty<FIntProperty>(Type, TEXT("OffsetUnits")), !bUpdated);

    const auto* Charge = FindFProperty<FIntProperty>(Type, TEXT("Charge"));
    const auto* Receipt = FindFProperty<FIntProperty>(Type, TEXT("LastReceipt"));
    const auto* CanTune = FindFProperty<FBoolProperty>(Type, TEXT("bCanTune"));
    if (!Access(Charge, false) || !Access(Receipt, bUpdated) || !Access(CanTune, false) ||
        !CanTune->GetPropertyValue_InContainer(Type->GetDefaultObject()))
        return false;
    const auto Options = [bUpdated](const FProperty* Property)
    {
        return Property->GetMetaData(TEXT("Category")) == (bUpdated ? TEXT("Power|Storage") : TEXT("Power|Input")) &&
               Property->GetMetaData(TEXT("ToolTip")) == (bUpdated ? TEXT("Stored charge") : TEXT("Initial charge")) &&
               Property->GetMetaData(TEXT("ClampMin")) == (bUpdated ? TEXT("-4") : TEXT("0")) &&
               Property->GetMetaData(TEXT("ClampMax")) == (bUpdated ? TEXT("120") : TEXT("100")) &&
               Property->GetMetaData(TEXT("EditCondition")) == (bUpdated ? TEXT("!bCanTune") : TEXT("bCanTune"));
    };
    if (!Options(Charge)) return false;
    if (!bUpdated) return Options(Receipt);
    return Receipt->GetMetaData(TEXT("Category")) == TEXT("C#") &&
           !Receipt->HasMetaData(TEXT("ToolTip")) && !Receipt->HasMetaData(TEXT("EditCondition")) &&
           !Receipt->HasMetaData(TEXT("ClampMin")) && !Receipt->HasMetaData(TEXT("ClampMax"));
}

template <typename THost>
bool CheckDefaults(UClass* Type, FUnrealNetClassSpec& Spec)
{
    const auto* Defaults = Cast<THost>(Type->GetDefaultObject());
    if (!Defaults || Defaults->GetManagedName() != Spec.ManagedName || !Defaults->GetManagedSchema() ||
        !CheckMetadata(Type, Spec.Kind == EUnrealNetClassKind::SceneComponent, true) ||
        (Spec.Schema && Defaults->GetManagedSchema() != Spec.Schema))
        return false;
    Spec.Schema = Defaults->GetManagedSchema();
    if (Spec.Kind == EUnrealNetClassKind::SceneComponent)
        return HasInt(Defaults, TEXT("OffsetUnits"), 9) && Type->FindFunctionByName(TEXT("DescribeMount"));

    const UFunction* Add = Type->FindFunctionByName(TEXT("AddCharge"));
    return HasInt(Defaults, TEXT("Charge"), 17) && HasInt(Defaults, TEXT("Capacity"), 30) &&
           FindFProperty<FMulticastDelegateProperty>(Type, TEXT("ChargeChanged")) && Add && Add->NumParms == 2 &&
           Add->HasAnyFunctionFlags(FUNC_BlueprintCallable) && FindFProperty<FIntProperty>(Add, TEXT("Delta")) &&
           CastField<FIntProperty>(Add->GetReturnProperty());
}

struct FMenuClasses
{
    TArray<TStrongObjectPtr<UBlueprint>> Children;
    TSet<FString> Hidden;
};

template <typename THost>
bool CheckPair(FMenuClasses& Menu, const TCHAR* Name, EUnrealNetClassKind Kind, bool bReopen, FString& Error)
{
    FUnrealNetClassSpec Spec;
    Spec.NativeName = Name;
    Spec.ManagedName = FString(FApp::GetProjectName()) + TEXT(".") + Name;
    Spec.Kind = Kind;
    const FString ParentPath = UnrealNetAssets::ParentPath(Spec);
    const FString ChildPath = UnrealNetAssets::ChildPath(Spec);
    if (!bReopen)
    {
        UClass* Preview = FUnrealNetReflection::Find(Spec.ManagedName);
        if (!IsValid(Preview) || Preview->GetOutermost() != GetTransientPackage() ||
            Preview->GetSuperClass() != THost::StaticClass() || !CheckDefaults<THost>(Preview, Spec) ||
            FKismetEditorUtilities::IsClassABlueprintSpawnableComponent(Preview))
        {
            Error = TEXT("Missing or invalid transient component restored from EditorTypes.json: ") + Spec.ManagedName;
            return false;
        }
        Menu.Hidden.Add(Preview->GetPathName());
        if (!FUnrealNetReflection::Persist(Name, Error))
            return false;
    }

    // On a cold reopen the registry must already point to the saved parent, before loading the child.
    UClass* Parent = FUnrealNetReflection::Find(Spec.ManagedName);
    if (!IsValid(Parent) || Parent->GetSuperClass() != THost::StaticClass() ||
        Parent->GetOutermost()->GetName() != ParentPath || !FPackageName::DoesPackageExist(ParentPath) ||
        !FPaths::FileExists(UnrealNetAssets::DescriptionPath(Spec)) || !CheckDefaults<THost>(Parent, Spec) ||
        FKismetEditorUtilities::IsClassABlueprintSpawnableComponent(Parent))
    {
        Error = TEXT("Expected a registered generated parent with its managed defaults: ") + ParentPath;
        return false;
    }
    const bool bFrame = Kind == EUnrealNetClassKind::SceneComponent;
    if (!HasDispatch(Parent, bFrame ? TEXT("DescribeMount") : TEXT("AddCharge"),
                     bFrame ? TEXT("DispatchManagedFrame") : TEXT("DispatchManagedFunction")))
    {
        Error = TEXT("The saved graph did not target the native component dispatcher: ") + ParentPath;
        return false;
    }
    const FString ObjectPath = ChildPath + TEXT(".") + FPackageName::GetLongPackageAssetName(ChildPath);
    UBlueprint* Child = LoadObject<UBlueprint>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn);
    if (!FPackageName::DoesPackageExist(ChildPath) || !IsValid(Child) || Child->Status == BS_Error ||
        Child->ParentClass != Parent || !Child->GeneratedClass || Child->GeneratedClass->GetSuperClass() != Parent ||
        !FKismetEditorUtilities::IsClassABlueprintSpawnableComponent(Child->GeneratedClass) ||
        !CheckDefaults<THost>(Child->GeneratedClass.Get(), Spec))
    {
        Error = TEXT("Expected a spawnable child inheriting its managed component defaults: ") + ChildPath;
        return false;
    }
    Menu.Hidden.Add(Parent->GetPathName());
    Menu.Children.Emplace(Child);
    return true;
}

// The registry rebuilds on an editor tick once the asset registry finishes gathering.
// Inspect the combo entries themselves. The raw type list also includes non-spawnable classes.
class FCheckMenu final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    FMenuClasses Classes;
    FDelegateHandle Handle;
    bool bRefreshed = false;
    const double Deadline = FPlatformTime::Seconds() + 60.0;

  public:
    FCheckMenu(FAutomationTestBase& InTest, FMenuClasses&& InClasses) : Test(InTest), Classes(MoveTemp(InClasses))
    {
        auto& Registry = FComponentTypeRegistry::Get();
        Handle = Registry.GetOnComponentTypeListChanged().AddLambda([this] { bRefreshed = true; });
        Registry.Invalidate();
    }

    ~FCheckMenu() override { FComponentTypeRegistry::Get().GetOnComponentTypeListChanged().Remove(Handle); }

    bool Update() override
    {
        if (!bRefreshed)
        {
            if (FPlatformTime::Seconds() < Deadline)
                return false;
            Test.AddError(TEXT("Timed out refreshing the editor Add Component menu."));
            return true;
        }
        TArray<FComponentClassComboEntryPtr>* Entries = nullptr;
        FComponentTypeRegistry::Get().SubscribeToComponentList(Entries);
        TSet<UClass*> Visible;
        for (const auto& Entry : *Entries)
        {
            if (!Entry || !Entry->IsClass() ||
                Entry->GetComponentCreateAction() != EComponentCreateAction::SpawnExistingClass)
                continue;
            UClass* Type = Entry->GetComponentClass().Get();
            if (!Type)
                continue;
            if (Classes.Hidden.Contains(Type->GetPathName()))
            {
                Test.AddError(TEXT("Add Component exposed a generated parent: ") + Type->GetPathName());
                return true;
            }
            if (Entry->IsIncludedInFilter())
                Visible.Add(Type);
        }
        for (const auto& Child : Classes.Children)
        {
            if (!Visible.Contains(Child->GeneratedClass.Get()))
            {
                Test.AddError(TEXT("Missing searchable Add Component entry for ") + Child->GetPathName());
                return true;
            }
        }
        Test.AddInfo(TEXT("Verified component menu BP_DcBattery and BP_DcMount."));
        return true;
    }
};
} // namespace UnrealNetSavedComponents

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetSavedComponentsTest, "UnrealNet.Editor.SavedComponents",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetSavedComponentsTest::RunTest(const FString&)
{
    using namespace UnrealNetSavedComponents;
    if (!FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicComponents")))
    {
        AddInfo(TEXT("Skipped. Supply -UnrealNetDynamicComponents on the temporary component fixture."));
        return true;
    }
    const bool bReopen = FParse::Param(FCommandLine::Get(), TEXT("UnrealNetReopenComponents"));
    FMenuClasses Menu;
    FString Error;
    if (!CheckPair<UOrbitBlueprintComponent>(Menu, TEXT("UDcBattery"), EUnrealNetClassKind::ActorComponent, bReopen,
                                             Error) ||
        !CheckPair<UOrbitBlueprintSceneComponent>(Menu, TEXT("UDcMount"), EUnrealNetClassKind::SceneComponent, bReopen,
                                                  Error))
    {
        AddError(Error);
        return false;
    }
    AddInfo(bReopen ? TEXT("Reopened both managed component Blueprints.")
                    : TEXT("Saved both managed component Blueprints."));
    AddCommand(new FCheckMenu(*this, MoveTemp(Menu)));
    return true;
}

#endif
