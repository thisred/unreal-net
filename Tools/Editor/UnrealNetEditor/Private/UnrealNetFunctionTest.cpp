#include "UnrealNetFunctionTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CallParentFunction.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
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

bool CheckGrant(UObject* Instance, int32 ExpectedGrant, int32 ExpectedReward, FString& Error)
{
    UClass* Class = Instance->GetClass();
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
    LastReward->SetPropertyValue_InContainer(Instance, -1);
    Instance->ProcessEvent(Acknowledge, nullptr);
    if (LastReward->GetPropertyValue_InContainer(Instance) != 0)
    {
        Error = FString::Printf(TEXT("%s.Acknowledge did not clear LastReward."), *Class->GetName());
        return false;
    }
    FStructOnScope Parameters(Grant);
    Instance->ProcessEvent(Grant, Parameters.GetStructMemory());
    const int32 Value = Result->GetPropertyValue_InContainer(Parameters.GetStructMemory());
    const int32 Reward = LastReward->GetPropertyValue_InContainer(Instance);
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

static bool AddPicker(UClass* Parent, UBlueprint* Child, FName ChooseName, FName PickName, UClass* ItemClass, FString& Error)
{
    UFunction* Choose = Parent->FindFunctionByName(ChooseName);
    UFunction* Pick = Parent->FindFunctionByName(PickName);
    if (!ItemClass || !Choose || !Pick || !K2::CanKismetOverrideFunction(Choose))
    {
        Error = FString::Printf(TEXT("Missing the item class or functions for %s."), *ChooseName.ToString());
        return false;
    }
    UEdGraph* Graph =
        FBlueprintEditorUtils::CreateNewGraph(Child, ChooseName, UEdGraph::StaticClass(), K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph(Child, Graph, false, Parent);
    TArray<UK2Node_FunctionEntry*> Entries;
    TArray<UK2Node_FunctionResult*> Results;
    Graph->GetNodesOfClass(Entries);
    Graph->GetNodesOfClass(Results);
    if (Entries.Num() != 1 || Results.Num() != 1)
    {
        Error = FString::Printf(TEXT("Expected one entry and return in %s."), *ChooseName.ToString());
        return false;
    }
    const UEdGraphPin* Input = Entries[0]->FindPin(TEXT("Choices"), EGPD_Output);
    const UEdGraphPin* Output = Results[0]->FindPin(K2::PN_ReturnValue, EGPD_Input);
    if (!Input || !Output || !Input->PinType.IsArray() || Input->PinType.PinCategory != K2::PC_Object ||
        Output->PinType.PinCategory != K2::PC_Object || Output->PinType.IsContainer() ||
        Input->PinType.PinSubCategoryObject.Get() != ItemClass || Output->PinType.PinSubCategoryObject.Get() != ItemClass)
    {
        Error = FString::Printf(TEXT("%s lost the %s pin type."), *ChooseName.ToString(), *ItemClass->GetName());
        return false;
    }
    Results[0]->NodePosX = 768;
    UK2Node_CallFunction* Handler = Call(Graph, Pick, 384, 0);
    if (!Connect(Entries[0], K2::PN_Then, Handler, K2::PN_Execute) ||
        !Connect(Handler, K2::PN_Then, Results[0], K2::PN_Execute) ||
        !Connect(Entries[0], TEXT("Choices"), Handler, TEXT("Choices")) ||
        !Connect(Handler, K2::PN_ReturnValue, Results[0], K2::PN_ReturnValue))
    {
        Error = FString::Printf(TEXT("Could not wire the typed array through %s to the return pin."), *PickName.ToString());
        return false;
    }
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Child);
    return true;
}

bool AddRulePicker(UClass* Parent, UBlueprint* Child, FString& Error)
{
    UClass* Beacon = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.BeaconBase"));
    return AddPicker(Parent, Child, TEXT("ChooseRule"), TEXT("PickRule"), Parent, Error) &&
           AddPicker(Parent, Child, TEXT("ChooseBeacon"), TEXT("PickBeacon"), Beacon, Error);
}

bool AddComponentPicker(UClass* Parent, UBlueprint* Child, FString& Error)
{
    UClass* Part = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.BeaconPart"));
    return AddPicker(Parent, Child, TEXT("ChoosePart"), TEXT("PickPart"), Part, Error);
}

bool Verify(UObject* Base, UObject* Child, int32 Revision, FString& Error)
{
    if (!IsValid(Base) || !IsValid(Child) || Child->GetClass()->GetSuperClass() != Base->GetClass())
    {
        Error = TEXT("Expected live instances of the C# parent and the derived Blueprint.");
        return false;
    }
    const int32 BaseGrant = 7 * Revision;
    const int32 ChildGrant = BaseGrant + 5;
    return CheckGrant(Base, BaseGrant, 0, Error) && CheckGrant(Child, ChildGrant, ChildGrant + 100 * Revision, Error);
}
} // namespace UnrealNetFunctionTest

#endif
