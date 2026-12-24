#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetDynamicClass.h"
#include "UnrealNetFunctionGraphs.h"

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_CallFunction.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace UnrealNetSavedHierarchy
{
namespace
{
using K2 = UEdGraphSchema_K2;
const FName Cost(TEXT("ComputeCost"));
const FName Quantity(TEXT("Quantity"));
const FName Discount(TEXT("Discount"));

// The child owns this graph. The first call has a user literal and the second consumes its return value.
struct FCaller
{
    TStrongObjectPtr<UBlueprint> Child;
    FGuid ParentGraph;
    UK2Node_FunctionEntry* Entry = nullptr;
    UK2Node_CallFunction* First = nullptr;
    UK2Node_CallFunction* Second = nullptr;
    UK2Node_FunctionResult* Result = nullptr;

    bool Wire(bool bCreate) const
    {
        const auto Link = [bCreate](UEdGraphNode* From, FName Output, UEdGraphNode* To, FName Input)
        {
            UEdGraphPin* Out = From->FindPin(Output, EGPD_Output);
            UEdGraphPin* In = To->FindPin(Input, EGPD_Input);
            if (!Out || !In || Out->bOrphanedPin || In->bOrphanedPin)
                return false;
            if (bCreate)
                return From->GetSchema()->TryCreateConnection(Out, In);
            return Out->LinkedTo.Num() == 1 && Out->LinkedTo[0] == In &&
                   In->LinkedTo.Num() == 1 && In->LinkedTo[0] == Out;
        };
        return Link(Entry, K2::PN_Then, First, K2::PN_Execute) &&
               Link(First, K2::PN_Then, Second, K2::PN_Execute) &&
               Link(First, K2::PN_ReturnValue, Second, Quantity) &&
               Link(Second, K2::PN_Then, Result, K2::PN_Execute) &&
               Link(Second, K2::PN_ReturnValue, Result, K2::PN_ReturnValue);
    }

    bool Create(const FUnrealNetDynamicClass& Parent)
    {
        const auto* Source = FindObjectFast<UEdGraph>(Parent.GetBlueprint(), Cost);
        UFunction* Function = Parent.GetClass()->FindFunctionByName(Cost);
        if (!Source || !Source->GraphGuid.IsValid() || !Function)
            return false;
        ParentGraph = Source->GraphGuid;
        UPackage* Outer = GetTransientPackage();
        const FName Name = MakeUniqueObjectName(Outer, UBlueprint::StaticClass(), TEXT("BP_CostCaller"));
        Child.Reset(FKismetEditorUtilities::CreateBlueprint(Parent.GetClass(), Outer, Name, BPTYPE_Normal));
        if (!Child.IsValid())
            return false;
        Child->SetFlags(RF_Transient);
        Child->ClearFlags(RF_Standalone);
        UEdGraph* Graph = FBlueprintEditorUtils::CreateNewGraph(Child.Get(), TEXT("Quote"), UEdGraph::StaticClass(),
                                                               K2::StaticClass());
        if (!Graph)
            return false;
        FBlueprintEditorUtils::AddFunctionGraph<UClass>(Child.Get(), Graph, true, nullptr);
        TArray<UK2Node_FunctionEntry*> Entries;
        Graph->GetNodesOfClass(Entries);
        if (Entries.Num() != 1)
            return false;
        Entry = Entries[0];
        Result = FBlueprintEditorUtils::FindOrCreateFunctionResultNode(Entry);
        if (!Result)
            return false;
        Result->FunctionReference = Entry->FunctionReference;
        FEdGraphPinType Integer;
        Integer.PinCategory = K2::PC_Int;
        if (!Result->CreateUserDefinedPin(K2::PN_ReturnValue, Integer, EGPD_Input))
            return false;
        Result->NodePosX = 960;
        const auto AddCall = [Graph, Function](int32 X)
        {
            FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
            auto* Node = Creator.CreateNode();
            Node->SetFromFunction(Function);
            Node->NodePosX = X;
            Creator.Finalize();
            return Node;
        };
        First = AddCall(320);
        Second = AddCall(640);
        UEdGraphPin* Literal = First->FindPin(Quantity, EGPD_Input);
        if (!Literal || !Wire(true))
            return false;
        Graph->GetSchema()->TrySetDefaultValue(*Literal, TEXT("23"));
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Child.Get());
        FKismetEditorUtilities::CompileBlueprint(Child.Get(), EBlueprintCompileOptions::SkipSave);
        return true;
    }

    bool Check(const FUnrealNetDynamicClass& Parent, const TCHAR* ExpectedDiscount = nullptr,
               bool bReordered = false) const
    {
        const auto* Source = FindObjectFast<UEdGraph>(Parent.GetBlueprint(), Cost);
        UFunction* Function = Parent.GetClass()->FindFunctionByName(Cost);
        if (!Source || Source->GraphGuid != ParentGraph || !Function || Child->Status == BS_Error ||
            Child->ParentClass != Parent.GetClass() || Function->NumParms != (ExpectedDiscount ? 3 : 2) ||
            !IsValid(Entry) || !IsValid(First) || !IsValid(Second) || !IsValid(Result) || !Wire(false))
            return false;
        const UEdGraphPin* Literal = First->FindPin(Quantity, EGPD_Input);
        if (!Literal || Literal->DefaultValue != TEXT("23") || !Literal->LinkedTo.IsEmpty())
            return false;
        for (const auto* Node : {First, Second})
        {
            const auto* Target = Node->GetTargetFunction();
            if (!Target || Target->NumParms != Function->NumParms ||
                (Target != Function && Target != Parent.GetBlueprint()->SkeletonGeneratedClass->FindFunctionByName(Cost)))
                return false;
            for (const UEdGraphPin* Pin : Node->Pins)
                if (Pin->bOrphanedPin)
                    return false;
            const auto* Added = Node->FindPin(Discount, EGPD_Input);
            if ((ExpectedDiscount != nullptr) != (Added != nullptr))
                return false;
            if (Added)
            {
                const int32 OldIndex = Node->Pins.IndexOfByKey(Node->FindPin(Quantity, EGPD_Input));
                if (Added->PinType.PinCategory != K2::PC_Int || !Added->LinkedTo.IsEmpty() ||
                    Added->DefaultValue != (Node == First ? ExpectedDiscount : TEXT("0")) ||
                    (Node->Pins.IndexOfByKey(Added) < OldIndex) != bReordered)
                    return false;
            }
        }
        return true;
    }
};
} // namespace

bool CheckPinMigration(FString& Error)
{
    FUnrealNetClassSpec Initial{TEXT("PlayLab.ACostProbe"), TEXT("ACostProbe"), 1, {}};
    Initial.Functions.Add({Cost, TEXT("Callable"), Quantity, true});
    auto Extended = Initial;
    Extended.Schema = 2;
    Extended.Functions[0] = {Cost, TEXT("Callable"), NAME_None, false, TEXT("int32"),
                             {{Quantity, TEXT("int32"), TEXT("in")}, {Discount, TEXT("int32"), TEXT("in")}}};
    auto Reordered = Extended;
    Reordered.Schema = 3;
    Reordered.Functions[0].Parameters.Swap(0, 1);
    using UnrealNetFunctions::CanMigrate;
    auto Retyped = Extended.Functions[0];
    Retyped.Parameters[0].Type = TEXT("float");
    auto RefInput = Extended.Functions[0];
    RefInput.Parameters[1].Direction = TEXT("ref");
    if (!CanMigrate(Initial.Functions[0], Extended.Functions[0]) ||
        !CanMigrate(Extended.Functions[0], Reordered.Functions[0]) ||
        CanMigrate(Initial.Functions[0], Retyped) || CanMigrate(Initial.Functions[0], RefInput) ||
        CanMigrate(Extended.Functions[0], Initial.Functions[0]))
    {
        Error = TEXT("Unexpected decision for added, reordered or removed inputs.");
        return false;
    }
    FUnrealNetDynamicClass Parent;
    if (!Parent.Update(Initial, Error))
        return false;
    Parent.Commit();
    FCaller Caller;
    if (!Caller.Create(Parent) || !Caller.Check(Parent))
    {
        Error = TEXT("Cannot build the original child call graph.");
        return false;
    }
    if (!Parent.Update(Extended, Error) || !Caller.Check(Parent, TEXT("0")) ||
        !Parent.Rollback(Error) || !Caller.Check(Parent))
    {
        Error = TEXT("Appending an integer pin or rolling it back lost a link, literal or GUID. ") + Error;
        return false;
    }
    if (!Parent.Update(Extended, Error) || !Caller.Check(Parent, TEXT("0")))
    {
        Error = TEXT("Cannot retry the append after rollback. ") + Error;
        return false;
    }
    Parent.Commit();
    UEdGraphPin* Literal = Caller.First->FindPin(Discount, EGPD_Input);
    Caller.First->GetSchema()->TrySetDefaultValue(*Literal, TEXT("13"));
    if (!Parent.Update(Reordered, Error) || !Caller.Check(Parent, TEXT("13"), true) ||
        !Parent.Rollback(Error) || !Caller.Check(Parent, TEXT("13")))
    {
        Error = TEXT("Reordering integer pins or rolling back lost a link, literal or GUID. ") + Error;
        return false;
    }
    return true;
}
} // namespace UnrealNetSavedHierarchy

#endif
