#include "UnrealNetFunctionTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CallParentFunction.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionResult.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetFunctionTest
{
namespace
{
using K2 = UEdGraphSchema_K2;
const FName AdjustName(TEXT("AdjustReward"));
const FName NotifyName(TEXT("OnReward"));

bool Connect(UEdGraphNode* From, FName Output, UEdGraphNode* To, FName Input)
{
    UEdGraphPin* Out = From->FindPin(Output, EGPD_Output);
    UEdGraphPin* In = To->FindPin(Input, EGPD_Input);
    return Out && In && From->GetSchema()->TryCreateConnection(Out, In);
}

UK2Node_CallFunction* Call(UEdGraph* Graph, UFunction* Function, int32 X, int32 Y)
{
    FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
    UK2Node_CallFunction* Node = Creator.CreateNode();
    Node->SetFromFunction(Function);
    Node->NodePosX = X;
    Node->NodePosY = Y;
    Creator.Finalize();
    return Node;
}

bool OverrideAdjustment(UClass* Parent, UBlueprint* Child, UFunction* Add)
{
    UEdGraph* Graph =
        FBlueprintEditorUtils::CreateNewGraph(Child, AdjustName, UEdGraph::StaticClass(), K2::StaticClass());
    // K2 wires the parent call and its arguments. Replace just the direct return link.
    FBlueprintEditorUtils::AddFunctionGraph(Child, Graph, false, Parent);
    TArray<UK2Node_CallParentFunction*> Calls;
    TArray<UK2Node_FunctionResult*> Results;
    Graph->GetNodesOfClass(Calls);
    Graph->GetNodesOfClass(Results);
    if (Calls.Num() != 1 || Results.Num() != 1)
        return false;
    UEdGraphPin* Points = Calls[0]->FindPin(TEXT("Points"), EGPD_Input);
    if (!Points || Points->LinkedTo.Num() != 1)
        return false;
    Results[0]->NodePosX = 912;
    UK2Node_CallFunction* Sum = Call(Graph, Add, 624, 96);
    UEdGraphPin* Bonus = Sum->FindPin(TEXT("B"), EGPD_Input);
    if (!Bonus)
        return false;
    Graph->GetSchema()->TrySetDefaultValue(*Bonus, TEXT("5"));
    return Connect(Calls[0], K2::PN_ReturnValue, Sum, TEXT("A")) &&
           Connect(Sum, K2::PN_ReturnValue, Results[0], K2::PN_ReturnValue);
}

bool CheckGrant(AActor* Actor, int32 ExpectedGrant, int32 ExpectedReward, FString& Error)
{
    UClass* Class = Actor->GetClass();
    UFunction* Acknowledge = Class->FindFunctionByName(TEXT("Acknowledge"));
    UFunction* Grant = Class->FindFunctionByName(TEXT("Grant"));
    const auto* Result = Grant ? CastField<FIntProperty>(Grant->GetReturnProperty()) : nullptr;
    const auto* LastReward = FindFProperty<FIntProperty>(Class, TEXT("LastReward"));
    if (!Acknowledge || Acknowledge->NumParms != 0 || !Result || Grant->NumParms != 1 || !LastReward)
    {
        Error =
            FString::Printf(TEXT("%s expected void Acknowledge(), int Grant() and int LastReward."), *Class->GetName());
        return false;
    }
    LastReward->SetPropertyValue_InContainer(Actor, -1);
    Actor->ProcessEvent(Acknowledge, nullptr);
    if (LastReward->GetPropertyValue_InContainer(Actor) != 0)
    {
        Error = FString::Printf(TEXT("%s.Acknowledge did not clear LastReward."), *Class->GetName());
        return false;
    }
    FStructOnScope Parameters(Grant);
    Actor->ProcessEvent(Grant, Parameters.GetStructMemory());
    const int32 Value = Result->GetPropertyValue_InContainer(Parameters.GetStructMemory());
    const int32 Reward = LastReward->GetPropertyValue_InContainer(Actor);
    if (Value != ExpectedGrant || Reward != ExpectedReward)
    {
        Error = FString::Printf(TEXT("%s expected Grant/LastReward %d/%d, observed %d/%d."), *Class->GetName(),
                                ExpectedGrant, ExpectedReward, Value, Reward);
        return false;
    }
    return true;
}
} // namespace

bool AddOverrides(UClass* Parent, UBlueprint* Child, FString& Error)
{
    if (!IsValid(Parent) || !IsValid(Child) || Child->ParentClass != Parent ||
        FindObjectFast<UObject>(Child, AdjustName) || FindObjectFast<UObject>(Child, NotifyName) ||
        FBlueprintEditorUtils::FindOverrideForFunction(Child, Parent, NotifyName))
    {
        Error = TEXT("Expected a derived Blueprint without existing reward overrides.");
        return false;
    }
    UEdGraph* Events = FBlueprintEditorUtils::FindEventGraph(Child);
    UFunction* Add = UKismetMathLibrary::StaticClass()->FindFunctionByName(TEXT("Add_IntInt"));
    UFunction* Record = Parent->FindFunctionByName(TEXT("RecordReward"));
    if (!Events || !Add || !Record || !K2::CanKismetOverrideFunction(Parent->FindFunctionByName(AdjustName)) ||
        !K2::FunctionCanBePlacedAsEvent(Parent->FindFunctionByName(NotifyName)))
    {
        Error = TEXT("Missing EventGraph, Add_IntInt, RecordReward or overridable AdjustReward/OnReward.");
        return false;
    }
    Child->Modify();
    if (!OverrideAdjustment(Parent, Child, Add))
    {
        Error = TEXT("Could not wire Parent.AdjustReward(Points) + 5.");
        return false;
    }
    Events->Modify();
    FGraphNodeCreator<UK2Node_Event> Creator(*Events);
    UK2Node_Event* Event = Creator.CreateNode();
    Event->EventReference.SetExternalMember(NotifyName, Parent);
    Event->bOverrideFunction = true;
    Event->NodePosY = 896;
    Creator.Finalize();
    UK2Node_CallFunction* Handler = Call(Events, Record, 384, Event->NodePosY);
    if (!Connect(Event, K2::PN_Then, Handler, K2::PN_Execute) ||
        !Connect(Event, TEXT("Amount"), Handler, TEXT("Amount")))
    {
        Error = TEXT("Could not wire OnReward(Amount) to RecordReward(Amount).");
        return false;
    }
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Child);
    return true;
}

bool Verify(AActor* BaseActor, AActor* ChildActor, int32 Revision, FString& Error)
{
    if (!IsValid(BaseActor) || !IsValid(ChildActor) || ChildActor->GetClass()->GetSuperClass() != BaseActor->GetClass())
    {
        Error = TEXT("Expected live actors of the C# parent and the derived Blueprint.");
        return false;
    }
    const int32 BaseGrant = 7 * Revision;
    const int32 ChildGrant = BaseGrant + 5;
    return CheckGrant(BaseActor, BaseGrant, 0, Error) &&
           CheckGrant(ChildActor, ChildGrant, ChildGrant + 100 * Revision, Error);
}
} // namespace UnrealNetFunctionTest

#endif
