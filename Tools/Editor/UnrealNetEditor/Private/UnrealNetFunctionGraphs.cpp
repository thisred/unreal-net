#include "UnrealNetFunctionGraphs.h"

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "UObject/Interface.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetDelegateGraphs.h"
#include "UnrealNetFrameGraphs.h"

namespace UnrealNetFunctions
{
bool CanMigrate(const FUnrealNetFunctionSpec& Old, const FUnrealNetFunctionSpec& Next)
{
    if (Old == Next)
        return true;
    if (Old.Name != Next.Name || Old.Kind != TEXT("Callable") || Next.Kind != Old.Kind)
        return false;
    // A single int input uses the compact dispatcher. Treat it like a regular frame pin
    // when adding a second argument. K2 reconnects retained pins by name, not position.
    const auto Result = [](const auto& Fn) -> FString
    {
        return Fn.Result.IsEmpty() ? (Fn.bReturnsInt ? TEXT("int32") : TEXT("void")) : Fn.Result;
    };
    if (Result(Old) != Result(Next))
        return false;
    const auto Pins = [](const auto& Fn)
    {
        auto Parameters = Fn.Parameters;
        if (!Fn.Argument.IsNone())
            Parameters.Add(FUnrealNetParameterSpec{Fn.Argument, TEXT("int32"), TEXT("in")});
        return Parameters;
    };
    const auto Previous = Pins(Old);
    const auto Updated = Pins(Next);
    for (const auto& Pin : Previous)
        if (!Updated.Contains(Pin))
            return false;
    for (const auto& Pin : Updated)
    {
        // A reference or container input requires an actual connection on every caller.
        if (!Previous.Contains(Pin) && (Pin.Direction != TEXT("in") || Pin.Type.Contains(TEXT("<"))))
            return false;
    }
    return true;
}

namespace
{
using K2 = UEdGraphSchema_K2;
constexpr TCHAR SignatureKey[] = TEXT("UnrealNetFunctionSignature");

bool HasFunction(const FUnrealNetClassSpec& Spec, FName Name)
{
    return Spec.Functions.ContainsByPredicate([Name](const FUnrealNetFunctionSpec& Fn) { return Fn.Name == Name; });
}

FGuid GraphId(const FUnrealNetClassSpec& Owner, const FUnrealNetFunctionSpec& Fn)
{
    // Scope ownership to the declaration. Schema hashes and dispatch slots change when unrelated members are added.
    if (!Fn.Result.IsEmpty())
    {
        FString Signature = FString::Printf(TEXT("UnrealNet/Function/v2/%s/%s/%s/%s"), *Owner.ManagedName,
                                            *Fn.Name.ToString().ToLower(), *Fn.Kind, *Fn.Result);
        if (Fn.bReliable)
            Signature += TEXT("/Reliable");
        for (const FUnrealNetParameterSpec& Param : Fn.Parameters)
            Signature +=
                FString::Printf(TEXT("/%s/%s/%s"), *Param.Name.ToString().ToLower(), *Param.Type, *Param.Direction);
        return FGuid::NewDeterministicGuid(Signature);
    }
    const FString Identity =
        FString::Printf(TEXT("UnrealNet/Function/v1/%s/%s/%s/%s/%d"), *Owner.ManagedName, *Fn.Name.ToString().ToLower(),
                        *Fn.Kind, *Fn.Argument.ToString().ToLower(), Fn.bReturnsInt ? 1 : 0);
    return FGuid::NewDeterministicGuid(Fn.bReliable ? Identity + TEXT("/Reliable") : Identity);
}

UEdGraph* OwnedGraph(UBlueprint* Blueprint, const FUnrealNetClassSpec& Owner, const FUnrealNetFunctionSpec& Fn)
{
    UEdGraph* Graph = FindObjectFast<UEdGraph>(Blueprint, Fn.Name);
    if (!Graph)
        return nullptr;
    // Old packages have only a signature-derived graph GUID. Once a signature evolves,
    // keep that GUID for FMemberReference and record the current contract separately.
    const auto& Stamp = Graph->GetPackage()->GetMetaData().GetValue(Graph, SignatureKey);
    const FGuid Signature = GraphId(Owner, Fn);
    if (Stamp.IsEmpty() ? Graph->GraphGuid != Signature : Stamp != Graph->GraphGuid.ToString() + Signature.ToString())
        return nullptr;
    const bool bRegistered = Fn.Kind == TEXT("Delegate") ? Blueprint->DelegateSignatureGraphs.Contains(Graph)
                                                         : Blueprint->FunctionGraphs.Contains(Graph);
    return bRegistered ? Graph : nullptr;
}

bool Connect(UEdGraphNode* From, FName Output, UEdGraphNode* To, FName Input)
{
    UEdGraphPin* Out = From->FindPin(Output, EGPD_Output);
    UEdGraphPin* In = To->FindPin(Input, EGPD_Input);
    return Out && In && From->GetSchema()->TryCreateConnection(Out, In);
}

UK2Node_CallFunction* AddDispatch(UEdGraph* Graph, UClass* Parent, UK2Node_FunctionEntry* Entry,
                                  const FUnrealNetFunctionSpec& Fn)
{
    UFunction* Dispatch = Parent->FindFunctionByName(TEXT("DispatchManagedFunction"));
    if (!Dispatch)
        return nullptr;
    FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
    UK2Node_CallFunction* Call = Creator.CreateNode();
    Call->SetFromFunction(Dispatch);
    Call->NodePosX = 320;
    Creator.Finalize();

    UEdGraphPin* Method = Call->FindPin(TEXT("Method"), EGPD_Input);
    UEdGraphPin* Argument = Call->FindPin(TEXT("Argument"), EGPD_Input);
    if (!Method || !Argument || !Connect(Entry, K2::PN_Then, Call, K2::PN_Execute))
        return nullptr;
    Graph->GetSchema()->TrySetDefaultValue(*Method, Fn.Name.ToString(), false);
    if (FName(*Method->DefaultValue) != Fn.Name)
        return nullptr;
    if (Fn.Argument.IsNone())
        Graph->GetSchema()->TrySetDefaultValue(*Argument, TEXT("0"), false);
    else if (!Connect(Entry, Fn.Argument, Call, Argument->PinName))
        return nullptr;
    return Call;
}

bool AddScalarBody(UEdGraph* Graph, UClass* Parent, UK2Node_FunctionEntry* Entry, const FUnrealNetFunctionSpec& Fn)
{
    FEdGraphPinType Integer;
    Integer.PinCategory = K2::PC_Int;
    if (!Fn.Argument.IsNone())
    {
        // Scope uniqueness to the new node. The old skeleton can still reserve this parameter name.
        UEdGraphPin* Pin = Entry->FindPin(Fn.Argument) ? nullptr :
            Entry->CreateUserDefinedPin(Fn.Argument, Integer, EGPD_Output, false);
        if (!Pin || Pin->PinName != Fn.Argument)
            return false;
    }

    UK2Node_CallFunction* Call = nullptr;
    if (Fn.Kind != TEXT("BlueprintImplementableEvent"))
    {
        Call = AddDispatch(Graph, Parent, Entry, Fn);
        if (!Call)
            return false;
    }
    if (Fn.bReturnsInt)
    {
        // K2 recognizes a user-defined int output as CPF_ReturnParm only when it is called ReturnValue.
        UK2Node_FunctionResult* Result = FBlueprintEditorUtils::FindOrCreateFunctionResultNode(Entry);
        if (!Result)
            return false;
        Result->FunctionReference = Entry->FunctionReference;
        Result->NodePosX = Call ? 800 : 320;
        Result->NodePosY = 0;
        UEdGraphPin* Output = Result->FindPin(K2::PN_ReturnValue) ? nullptr :
            Result->CreateUserDefinedPin(K2::PN_ReturnValue, Integer, EGPD_Input, false);
        if (!Output || Output->PinName != K2::PN_ReturnValue)
            return false;
        if (!Call)
            Graph->GetSchema()->TrySetDefaultValue(*Output, TEXT("0"), false);
        else if (!Connect(Call, K2::PN_Then, Result, K2::PN_Execute) ||
                 !Connect(Call, K2::PN_ReturnValue, Result, K2::PN_ReturnValue))
            return false;
    }
    return true;
}

bool BuildGraph(UBlueprint* Blueprint, const FUnrealNetClassSpec& Owner, const FUnrealNetFunctionSpec& Fn,
                UEdGraph* Graph = nullptr)
{
    const bool bDelegate = Fn.Kind == TEXT("Delegate");
    if (Graph)
    {
        Graph->Modify();
        Graph->bEditable = true;
        const auto Nodes = Graph->Nodes;
        for (UEdGraphNode* Node : Nodes)
            if (Node)
                Node->DestroyNode();
        Graph->GetPackage()->GetMetaData().SetValue(
            Graph, SignatureKey, *(Graph->GraphGuid.ToString() + GraphId(Owner, Fn).ToString()));
    }
    else
    {
        Graph = FBlueprintEditorUtils::CreateNewGraph(Blueprint, Fn.Name, UEdGraph::StaticClass(), K2::StaticClass());
        if (!Graph)
            return false;
        Graph->GraphGuid = GraphId(Owner, Fn);
        // Register first so rollback can identify even an incomplete graph.
        if (bDelegate)
            Blueprint->DelegateSignatureGraphs.Add(Graph);
        else
            Blueprint->FunctionGraphs.Add(Graph);
    }
    FBlueprintEditorUtils::CreateFunctionGraph<UClass>(Blueprint, Graph, true, nullptr);
    TArray<UK2Node_FunctionEntry*> Entries;
    Graph->GetNodesOfClass(Entries);
    if (Entries.Num() != 1)
        return false;
    UK2Node_FunctionEntry* Entry = Entries[0];
    // When a skeleton for this graph already exists, UE can pre-populate
    // argument pins from the old signature. Only keep the execution pin.
    for (int32 Index = Entry->Pins.Num() - 1; Index >= 0; --Index)
        if (Entry->Pins[Index]->PinType.PinCategory != K2::PC_Exec)
            Entry->RemovePin(Entry->Pins[Index]);
    Entry->MetaData.Category = FText::FromString(TEXT("C#"));
    if (Fn.Kind == TEXT("Callable"))
        Entry->AddExtraFlags(FUNC_Final);
    else if (Fn.NetFlags() != FUNC_None)
        // Persist the flags on the function entry, not on the disposable generated UFunction.
        Entry->AddExtraFlags(FUNC_Final | Fn.NetFlags());
    bool bBuilt;
    if (bDelegate)
        bBuilt = UnrealNetDelegates::Build(*Blueprint, Entry, Fn);
    else
    {
        // K2 binds the self pin to the UFunction's declaring class. Each native host
        // declares its own dispatch functions, including the plain UObject parent.
        UClass* Parent = Owner.NativeRoot();
        bBuilt = Fn.Result.IsEmpty() ? AddScalarBody(Graph, Parent, Entry, Fn)
                                     : UnrealNetFrames::Build(*Graph, Parent, Entry, Fn);
    }
    if (!bBuilt)
        return false;
    Graph->bEditable = false;
    Graph->bAllowDeletion = false;
    Graph->bAllowRenaming = false;
    return true;
}
UClass* ResolveInterface(const FUnrealNetClassSpec& Spec, const FUnrealNetInterfaceSpec& Contract)
{
    const FString Short = Contract.Name.Mid(Contract.Name.Find(TEXT("."), ESearchCase::CaseSensitive,
        ESearchDir::FromEnd) + 1).RightChop(1);
    if (UClass* Native = FindObject<UClass>(nullptr, *(TEXT("/Script/OrbitBridge.") + Short)))
        return Native->HasAnyClassFlags(CLASS_Interface) ? Native : nullptr;

    // The generated implementing classes keep the interface alive. Do not pin old
    // generations or share a contract across incompatible rollback candidates.
    static TMap<FString, TWeakObjectPtr<UBlueprint>> Cache;
    const FString Key = Contract.Name + TEXT(":") + Contract.Schema;
    if (UBlueprint* Existing = Cache.FindRef(Key).Get())
        return Existing->GeneratedClass.Get();
    for (auto It = Cache.CreateIterator(); It; ++It)
        if (!It.Value().IsValid())
            It.RemoveCurrent();
    UPackage* Outer = GetTransientPackage();
    const FName Unique = MakeUniqueObjectName(Outer, UBlueprint::StaticClass(), FName(*(TEXT("BPI_Orbit_") + Short)));
    TStrongObjectPtr<UBlueprint> Asset(FKismetEditorUtilities::CreateBlueprint(
        UInterface::StaticClass(), Outer, Unique, BPTYPE_Interface));
    if (!Asset.IsValid())
        return nullptr;
    Asset->SetFlags(RF_Transient);
    Asset->ClearFlags(RF_Standalone);
    for (FName Name : Contract.Methods)
    {
        auto Fn = *Spec.Functions.FindByPredicate([Name](const auto& Item) { return Item.Name == Name; });
        Fn.Kind = TEXT("BlueprintImplementableEvent");
        if (!BuildGraph(Asset.Get(), Spec, Fn))
            return nullptr;
    }
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Asset.Get());
    FKismetEditorUtilities::CompileBlueprint(Asset.Get(), EBlueprintCompileOptions::SkipSave |
                                                          EBlueprintCompileOptions::SkipFiBSearchMetaUpdate);
    if (Asset->Status == BS_Error || !Asset->GeneratedClass || !Asset->GeneratedClass->HasAnyClassFlags(CLASS_Interface))
        return nullptr;
    Cache.Add(Key, Asset.Get());
    return Asset->GeneratedClass.Get();
}
} // namespace

bool BindInterfaces(UBlueprint* Blueprint, const FUnrealNetClassSpec& Spec, FString& Error)
{
    for (const auto& Contract : Spec.Interfaces)
    {
        UClass* Type = ResolveInterface(Spec, Contract);
        if (!Type)
        {
            Error = TEXT("Unable to build interface ") + Contract.Name;
            return false;
        }
        for (FName Name : Contract.Methods)
        {
            UFunction* Target = Blueprint->GeneratedClass->FindFunctionByName(Name);
            UFunction* Signature = Type->FindFunctionByName(Name);
            if (!Target || !Signature || !Target->IsSignatureCompatibleWith(Signature))
            {
                Error = TEXT("Interface signature mismatch: ") + Contract.Name + TEXT(".") + Name.ToString();
                return false;
            }
        }
        // K2 has already compiled the dispatch bodies. Publish the interface on the
        // transient classes only after all of its functions pass UE signature checks.
        for (UClass* Owner : {Blueprint->GeneratedClass.Get(), Blueprint->SkeletonGeneratedClass.Get()})
            if (Owner && !Owner->ImplementsInterface(Type))
                Owner->Interfaces.Emplace(Type, 0, true);
    }
    return true;
}

bool Sync(UBlueprint* Blueprint, const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next, FString& Error)
{
    check(IsInGameThread());
    if (!IsValid(Blueprint) || !Blueprint->ParentClass || Blueprint->ParentClass != Next.ParentClass() ||
        !Blueprint->ParentClass->IsChildOf(Next.NativeRoot()))
    {
        Error = TEXT("Missing or mismatched Blueprint dispatch parent for ") + Next.ManagedName;
        return false;
    }
    if (!UnrealNetDelegates::ValidateNames(Blueprint, Previous, Next, Error))
        return false;
    for (const FUnrealNetFunctionSpec& Fn : Previous.Functions)
    {
        if (!HasFunction(Next, Fn.Name))
        {
            if (UEdGraph* Graph = OwnedGraph(Blueprint, Previous, Fn))
            {
                if (Fn.Kind == TEXT("Delegate"))
                    UnrealNetDelegates::RemoveVariable(*Blueprint, *Graph);
                FBlueprintEditorUtils::RemoveGraph(Blueprint, Graph, EGraphRemoveFlags::MarkTransient);
            }
        }
    }
    for (const FUnrealNetFunctionSpec& Fn : Next.Functions)
    {
        if (const auto* Old = Previous.Functions.FindByPredicate([&](const auto& Entry) { return Entry.Name == Fn.Name; }))
        {
            const UEdGraph* Graph = OwnedGraph(Blueprint, Next, Fn);
            if (!Graph && *Old != Fn && Fn.Kind == TEXT("Callable") && Old->Kind == Fn.Kind)
            {
                if (UEdGraph* Existing = OwnedGraph(Blueprint, Previous, *Old))
                {
                    if (!BuildGraph(Blueprint, Next, Fn, Existing))
                    {
                        Error = TEXT("Failed to rebuild the C# function graph: ") + Fn.Name.ToString();
                        return false;
                    }
                    continue;
                }
            }
            if (!Graph || (Fn.Kind == TEXT("Delegate") && !UnrealNetDelegates::OwnsVariable(*Blueprint, *Graph)))
            {
                Error = FString::Printf(TEXT("Missing or replaced managed function graph %s.%s"), *Next.ManagedName,
                                        *Fn.Name.ToString());
                return false;
            }
            continue;
        }
        // CreateNewGraph would silently rename an existing user graph with the requested name.
        if (FindObjectFast<UObject>(Blueprint, Fn.Name) ||
            FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, Fn.Name) != INDEX_NONE ||
            (Blueprint->GeneratedClass && (Blueprint->GeneratedClass->FindFunctionByName(Fn.Name) ||
                                           Blueprint->GeneratedClass->FindPropertyByName(Fn.Name))))
        {
            Error = FString::Printf(TEXT("Cannot overwrite existing Blueprint member %s.%s"), *Blueprint->GetPathName(),
                                    *Fn.Name.ToString());
            return false;
        }
        if (!BuildGraph(Blueprint, Next, Fn))
        {
            Error = FString::Printf(TEXT("Failed to build K2 graph for %s.%s"), *Next.ManagedName, *Fn.Name.ToString());
            return false;
        }
    }
    return true;
}
} // namespace UnrealNetFunctions
