#include "UnrealNetFunctionGraphs.h"

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetDelegateGraphs.h"
#include "UnrealNetFrameGraphs.h"

namespace UnrealNetFunctions
{
namespace
{
using K2 = UEdGraphSchema_K2;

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
        for (const FUnrealNetParameterSpec& Param : Fn.Parameters)
            Signature +=
                FString::Printf(TEXT("/%s/%s/%s"), *Param.Name.ToString().ToLower(), *Param.Type, *Param.Direction);
        return FGuid::NewDeterministicGuid(Signature);
    }
    const FString Identity =
        FString::Printf(TEXT("UnrealNet/Function/v1/%s/%s/%s/%s/%d"), *Owner.ManagedName, *Fn.Name.ToString().ToLower(),
                        *Fn.Kind, *Fn.Argument.ToString().ToLower(), Fn.bReturnsInt ? 1 : 0);
    return FGuid::NewDeterministicGuid(Identity);
}

UEdGraph* OwnedGraph(UBlueprint* Blueprint, const FUnrealNetClassSpec& Owner, const FUnrealNetFunctionSpec& Fn)
{
    UEdGraph* Graph = FindObjectFast<UEdGraph>(Blueprint, Fn.Name);
    if (!Graph || Graph->GraphGuid != GraphId(Owner, Fn))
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
        UEdGraphPin* Pin = Entry->CreateUserDefinedPin(Fn.Argument, Integer, EGPD_Output);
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
        UEdGraphPin* Output = Result->CreateUserDefinedPin(K2::PN_ReturnValue, Integer, EGPD_Input);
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

bool AddGraph(UBlueprint* Blueprint, const FUnrealNetClassSpec& Owner, const FUnrealNetFunctionSpec& Fn)
{
    UEdGraph* Graph =
        FBlueprintEditorUtils::CreateNewGraph(Blueprint, Fn.Name, UEdGraph::StaticClass(), K2::StaticClass());
    if (!Graph)
        return false;
    Graph->GraphGuid = GraphId(Owner, Fn);
    // Register first so rollback can identify even an incomplete graph. AddFunctionGraph would compile immediately.
    const bool bDelegate = Fn.Kind == TEXT("Delegate");
    if (bDelegate)
        Blueprint->DelegateSignatureGraphs.Add(Graph);
    else
        Blueprint->FunctionGraphs.Add(Graph);
    FBlueprintEditorUtils::CreateFunctionGraph<UClass>(Blueprint, Graph, true, nullptr);
    TArray<UK2Node_FunctionEntry*> Entries;
    Graph->GetNodesOfClass(Entries);
    if (Entries.Num() != 1)
        return false;
    UK2Node_FunctionEntry* Entry = Entries[0];
    Entry->MetaData.Category = FText::FromString(TEXT("C#"));
    if (Fn.Kind == TEXT("Callable"))
        Entry->AddExtraFlags(FUNC_Final);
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
} // namespace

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
        if (HasFunction(Previous, Fn.Name))
        {
            const UEdGraph* Graph = OwnedGraph(Blueprint, Next, Fn);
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
        if (!AddGraph(Blueprint, Next, Fn))
        {
            Error = FString::Printf(TEXT("Failed to build K2 graph for %s.%s"), *Next.ManagedName, *Fn.Name.ToString());
            return false;
        }
    }
    return true;
}
} // namespace UnrealNetFunctions
