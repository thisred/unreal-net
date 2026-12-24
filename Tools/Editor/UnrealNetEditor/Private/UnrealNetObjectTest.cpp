#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetClassSpec.h"
#include "UnrealNetDynamicActor.h"
#include "UnrealNetReflection.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "OrbitBlueprintObject.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace UnrealNetSavedObjects
{
bool HasDispatch(UBlueprint* Blueprint, FName Method, FName Dispatch)
{
    UFunction* Target = UOrbitBlueprintObject::StaticClass()->FindFunctionByName(Dispatch);
    UEdGraph* Graph = FindObjectFast<UEdGraph>(Blueprint, Method);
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

bool HasSignatures(UClass* Type)
{
    const UFunction* Deposit = Type->FindFunctionByName(TEXT("Deposit"));
    const UFunction* Describe = Type->FindFunctionByName(TEXT("DescribeWallet"));
    const auto* Amount = Describe ? FindFProperty<FIntProperty>(Describe, TEXT("Amount")) : nullptr;
    const auto* Event = FindFProperty<FMulticastDelegateProperty>(Type, TEXT("CoinsChanged"));
    return Deposit && Deposit->NumParms == 2 && Deposit->HasAnyFunctionFlags(FUNC_BlueprintCallable) &&
           FindFProperty<FIntProperty>(Deposit, TEXT("Delta")) &&
           CastField<FIntProperty>(Deposit->GetReturnProperty()) && Describe && Describe->NumParms == 3 &&
           FindFProperty<FStrProperty>(Describe, TEXT("Prefix")) &&
           Amount && Amount->HasAllPropertyFlags(CPF_OutParm | CPF_ReferenceParm) &&
           CastField<FStrProperty>(Describe->GetReturnProperty()) && Event &&
           Event->HasAnyPropertyFlags(CPF_BlueprintAssignable) && Event->SignatureFunction &&
           Event->SignatureFunction->NumParms == 1 &&
           FindFProperty<FIntProperty>(Event->SignatureFunction, TEXT("Amount"));
}

bool CheckWallet(const UOrbitBlueprintObject* Wallet, FUnrealNetClassSpec& Spec)
{
    uint64 Schema = 0;
    if (!IsValid(Wallet) || Wallet->GetManagedName() != Spec.ManagedName ||
        Wallet->ReadScriptValue(-1, Schema) != 0 || !Schema || Wallet->GetManagedSchema() != Schema ||
        (Spec.Schema && Schema != Spec.Schema))
        return false;
    Spec.Schema = Schema;
    auto HasInt = [Wallet](FName Name, int32 Value)
    {
        const auto* Field = FindFProperty<FIntProperty>(Wallet->GetClass(), Name);
        return Field && Field->GetPropertyValue_InContainer(Wallet) == Value;
    };
    return HasInt(TEXT("Coins"), 17) && HasInt(TEXT("Capacity"), 30) && HasInt(TEXT("LastReceipt"), 0);
}

bool CheckParent(UClass* Type, FUnrealNetClassSpec& Spec)
{
    if (!IsValid(Type) || Type->GetSuperClass() != UOrbitBlueprintObject::StaticClass() ||
        !CheckWallet(Cast<UOrbitBlueprintObject>(Type->GetDefaultObject()), Spec) || !HasSignatures(Type))
        return false;
    auto* Blueprint = Cast<UBlueprint>(Type->ClassGeneratedBy);
    return IsValid(Blueprint) && Blueprint->GeneratedClass == Type && Blueprint->Status != BS_Error &&
           HasDispatch(Blueprint, TEXT("Deposit"), TEXT("DispatchManagedFunction")) &&
           HasDispatch(Blueprint, TEXT("DescribeWallet"), TEXT("DispatchManagedFrame"));
}

bool CheckDuplicate(const FUnrealNetClassSpec& Spec, UClass* Parent)
{
    const FString ParentPath = UnrealNetAssets::ParentPath(Spec);
    const FString ChildPath = UnrealNetAssets::ChildPath(Spec);
    const FString Extension = FPackageName::GetAssetPackageExtension();
    const FString Files[] = {FPackageName::LongPackageNameToFilename(ParentPath, Extension),
                             FPackageName::LongPackageNameToFilename(ChildPath, Extension),
                             UnrealNetAssets::DescriptionPath(Spec)};
    TArray<TArray<uint8>> Before;
    for (const FString& File : Files)
        if (!FFileHelper::LoadFileToArray(Before.AddDefaulted_GetRef(), *File))
            return false;
    FString Error;
    if (FUnrealNetReflection::Persist(Spec.NativeName, Error) || !Error.Contains(ChildPath) ||
        FUnrealNetReflection::Find(Spec.ManagedName) != Parent)
        return false;
    for (int32 Index = 0; Index < Before.Num(); ++Index)
    {
        TArray<uint8> Bytes;
        if (!FFileHelper::LoadFileToArray(Bytes, *Files[Index]) || Bytes != Before[Index])
            return false;
    }
    return true;
}
} // namespace UnrealNetSavedObjects

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetSavedObjectsTest, "UnrealNet.Editor.SavedObjects",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetSavedObjectsTest::RunTest(const FString&)
{
    using namespace UnrealNetSavedObjects;
    if (!FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicObjects")))
    {
        AddInfo(TEXT("Skipped. Supply -UnrealNetDynamicObjects on the temporary UObject fixture."));
        return true;
    }
    FUnrealNetClassSpec Spec;
    Spec.Kind = EUnrealNetClassKind::Object;
    Spec.NativeName = TEXT("UOdWallet");
    Spec.ManagedName = FString(FApp::GetProjectName()) + TEXT(".UOdWallet");
    const bool bReopen = FParse::Param(FCommandLine::Get(), TEXT("UnrealNetReopenObjects"));
    UClass* Created = nullptr;
    if (!bReopen)
    {
        UClass* Preview = FUnrealNetReflection::Find(Spec.ManagedName);
        if (!CheckParent(Preview, Spec) || Preview->GetOutermost() != GetTransientPackage())
        {
            AddError(TEXT("Missing or invalid wallet restored from EditorTypes.json."));
            return false;
        }
        FString Error;
        Created = FUnrealNetReflection::Persist(Spec.NativeName, Error);
        if (!Created)
        {
            AddError(TEXT("Failed to persist the wallet: ") + Error);
            return false;
        }
    }

    // Check registration before loading the child, so loading a dependent asset cannot mask startup failure.
    const FString ParentPath = UnrealNetAssets::ParentPath(Spec);
    UClass* Parent = FUnrealNetReflection::Find(Spec.ManagedName);
    if (!CheckParent(Parent, Spec) || Parent->GetOutermost()->GetName() != ParentPath ||
        !FPackageName::DoesPackageExist(ParentPath) || !FPaths::FileExists(UnrealNetAssets::DescriptionPath(Spec)))
    {
        AddError(TEXT("Expected the saved wallet parent with its defaults, schema and native K2 dispatch targets."));
        return false;
    }
    const FString ChildPath = UnrealNetAssets::ChildPath(Spec);
    const FString ObjectPath = ChildPath + TEXT(".") + FPackageName::GetLongPackageAssetName(ChildPath);
    UBlueprint* Child = LoadObject<UBlueprint>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn);
    UClass* Type = IsValid(Child) ? Child->GeneratedClass.Get() : nullptr;
    if (!FPackageName::DoesPackageExist(ChildPath) || !IsValid(Type) || (Created && Created != Type) ||
        Child->Status == BS_Error || Child->ParentClass != Parent || Type->GetSuperClass() != Parent ||
        Type->HasAnyClassFlags(CLASS_Abstract) || !HasSignatures(Type) ||
        !CheckWallet(Cast<UOrbitBlueprintObject>(Type->GetDefaultObject()), Spec))
    {
        AddError(TEXT("BP_OdWallet did not inherit its parent, defaults and managed signatures."));
        return false;
    }
    auto* Wallet = NewObject<UOrbitBlueprintObject>(GetTransientPackage(), Type, NAME_None, RF_Transient);
    if (!CheckWallet(Wallet, Spec) || Wallet->GetClass() != Type || Spec.ManagedName != Wallet->OrbitManagedType())
    {
        AddError(TEXT("A BP_OdWallet instance lost the managed name, schema or defaults."));
        return false;
    }
    if (!bReopen && !CheckDuplicate(Spec, Parent))
    {
        AddError(TEXT("Duplicate persistence did not preserve both wallet assets and their C# description."));
        return false;
    }
    AddInfo(TEXT("Verified saved UObject BP_OdWallet."));
    return true;
}

#endif
