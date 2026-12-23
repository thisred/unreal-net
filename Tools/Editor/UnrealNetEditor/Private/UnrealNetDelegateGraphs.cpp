#include "UnrealNetDelegateGraphs.h"

#include "Delegates/Delegate.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node_FunctionEntry.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetFrameGraphs.h"

namespace UnrealNetDelegates
{
namespace
{
FGuid VariableId(const UEdGraph& Graph)
{
    return FGuid::NewDeterministicGuid(TEXT("UnrealNet/Dispatcher/v1/") + Graph.GraphGuid.ToString());
}

int32 VariableIndex(const UBlueprint& Blueprint, const UEdGraph& Graph)
{
    const FGuid Id = VariableId(Graph);
    return Blueprint.NewVariables.IndexOfByPredicate(
        [&Graph, &Id](const FBPVariableDescription& Variable)
        {
            return Variable.VarName == Graph.GetFName() && Variable.VarGuid == Id &&
                   Variable.VarType.PinCategory == UEdGraphSchema_K2::PC_MCDelegate;
        });
}
} // namespace

bool ValidateNames(UBlueprint* Blueprint, const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next,
                   FString& Error)
{
    for (const FUnrealNetFunctionSpec& Fn : Next.Functions)
    {
        if (Fn.Kind != TEXT("Delegate"))
            continue;
        // Kismet puts the property and its generated signature function in the same class namespace.
        const FString Signature = Fn.Name.ToString() + HEADER_GENERATED_DELEGATE_SIGNATURE_SUFFIX;
        if (Signature.Len() >= NAME_SIZE)
        {
            Error = TEXT("Dispatcher signature name is too long for ") + Fn.Name.ToString();
            return false;
        }
        const FName Name(*Signature);
        const bool bExisting =
            Previous.Functions.ContainsByPredicate([&Fn](const FUnrealNetFunctionSpec& Other)
                                                   { return Other.Name == Fn.Name && Other.Kind == TEXT("Delegate"); });
        if (Next.Functions.ContainsByPredicate([Name](const FUnrealNetFunctionSpec& Other)
                                               { return Other.Name == Name; }) ||
            Next.Fields.ContainsByPredicate([&Fn, Name](const FUnrealNetFieldSpec& Field)
                                            { return Field.Name == Fn.Name || Field.Name == Name; }) ||
            FindObjectFast<UObject>(Blueprint, Name) ||
            FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, Name) != INDEX_NONE ||
            (Blueprint->GeneratedClass && (Blueprint->GeneratedClass->FindPropertyByName(Name) ||
                                           (!bExisting && Blueprint->GeneratedClass->FindFunctionByName(Name)))))
        {
            Error = TEXT("Dispatcher signature conflicts with an existing Blueprint member: ") + Signature;
            return false;
        }
    }
    return true;
}

bool Build(UBlueprint& Blueprint, UK2Node_FunctionEntry* Entry, const FUnrealNetFunctionSpec& Fn)
{
    if (Fn.Result != TEXT("void") || Fn.Parameters.Num() > 8)
        return false;
    for (const FUnrealNetParameterSpec& Param : Fn.Parameters)
    {
        FEdGraphPinType Type;
        if (Param.Direction != TEXT("in") || !UnrealNetFrames::PinType(Param.Type, false, Type))
            return false;
        // K2 always passes arrays by reference. A multicast event cannot write a value back to the caller.
        if (Type.IsArray())
        {
            Type.bIsReference = true;
            Type.bIsConst = true;
        }
        UEdGraphPin* Pin = Entry->CreateUserDefinedPin(Param.Name, Type, EGPD_Output);
        if (!Pin || Pin->PinName != Param.Name)
            return false;
    }

    // Match FBlueprintEditor::OnAddNewDelegate without triggering AddMemberVariable's intermediate compile.
    FBPVariableDescription& Variable = Blueprint.NewVariables.AddDefaulted_GetRef();
    Variable.VarName = Fn.Name;
    Variable.VarGuid = VariableId(*Entry->GetGraph());
    Variable.FriendlyName = FName::NameToDisplayString(Fn.Name.ToString(), false);
    Variable.Category = FText::FromString(TEXT("C#"));
    Variable.VarType.PinCategory = UEdGraphSchema_K2::PC_MCDelegate;
    Variable.PropertyFlags =
        CPF_Edit | CPF_BlueprintVisible | CPF_DisableEditOnInstance | CPF_BlueprintAssignable | CPF_BlueprintCallable;
    return true;
}

bool OwnsVariable(const UBlueprint& Blueprint, const UEdGraph& Graph)
{
    return VariableIndex(Blueprint, Graph) != INDEX_NONE;
}

void RemoveVariable(UBlueprint& Blueprint, const UEdGraph& Graph)
{
    const int32 Index = VariableIndex(Blueprint, Graph);
    if (Index != INDEX_NONE)
        Blueprint.NewVariables.RemoveAt(Index);
}
} // namespace UnrealNetDelegates
