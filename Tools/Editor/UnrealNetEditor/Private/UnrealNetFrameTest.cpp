#include "UnrealNetFrameTest.h"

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

namespace UnrealNetFrameTest
{
namespace
{
using K2 = UEdGraphSchema_K2;
const FName ScoreName(TEXT("ScaleScore"));
const FName LabelName(TEXT("OnLabel"));
const FName DecorateName(TEXT("Decorate"));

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

bool OverrideScore(UClass* Parent, UBlueprint* Child, UFunction* Add)
{
    UEdGraph* Graph =
        FBlueprintEditorUtils::CreateNewGraph(Child, ScoreName, UEdGraph::StaticClass(), K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph(Child, Graph, false, Parent);
    TArray<UK2Node_CallParentFunction*> Calls;
    TArray<UK2Node_FunctionResult*> Results;
    Graph->GetNodesOfClass(Calls);
    Graph->GetNodesOfClass(Results);
    if (Calls.Num() != 1 || Results.Num() != 1)
        return false;
    for (FName Name : {FName(TEXT("Amount")), FName(TEXT("Doubled"))})
    {
        UEdGraphPin* Pin = Calls[0]->FindPin(Name, EGPD_Input);
        if (!Pin || Pin->LinkedTo.Num() != 1)
            return false;
    }
    Results[0]->NodePosX = 912;
    UK2Node_CallFunction* Sum = Call(Graph, Add, 624, 96);
    UEdGraphPin* Bonus = Sum->FindPin(TEXT("B"), EGPD_Input);
    if (!Bonus)
        return false;
    Graph->GetSchema()->TrySetDefaultValue(*Bonus, TEXT("0.5"));
    return Connect(Calls[0], K2::PN_ReturnValue, Sum, TEXT("A")) &&
           Connect(Sum, K2::PN_ReturnValue, Results[0], K2::PN_ReturnValue);
}

template <typename T>
const T* Parameter(UFunction* Function, FName Name, FString& Error, EPropertyFlags Direction = CPF_None)
{
    const T* Property = FindFProperty<T>(Function, Name);
    const EPropertyFlags Mask = CPF_Parm | CPF_OutParm | CPF_ReferenceParm | CPF_ReturnParm | CPF_ConstParm;
    if (Property && (Property->PropertyFlags & Mask) == (CPF_Parm | Direction))
        return Property;
    Error = FString::Printf(TEXT("Missing or incorrect type/direction for %s.%s."), *Function->GetPathName(),
                            *Name.ToString());
    return nullptr;
}

bool CheckMix(AActor* Actor, int32 Revision, bool bEnabled, FString& Error)
{
    UFunction* Mix = Actor->GetClass()->FindFunctionByName(TEXT("Mix"));
    if (!Mix || Mix->NumParms != 11)
    {
        Error = FString::Printf(TEXT("%s expected Mix with ten parameters and a return value."), *Actor->GetName());
        return false;
    }
    const EPropertyFlags Ref = CPF_OutParm | CPF_ReferenceParm;
    const auto* Points = Parameter<FIntProperty>(Mix, TEXT("Points"), Error);
    const auto* Scale = Parameter<FFloatProperty>(Mix, TEXT("Scale"), Error);
    const auto* Enabled = Parameter<FBoolProperty>(Mix, TEXT("Enabled"), Error);
    const auto* Label = Parameter<FStrProperty>(Mix, TEXT("Label"), Error);
    const auto* Position = Parameter<FStructProperty>(Mix, TEXT("Position"), Error);
    const auto* Counter = Parameter<FIntProperty>(Mix, TEXT("Counter"), Error, Ref);
    const auto* Caption = Parameter<FStrProperty>(Mix, TEXT("Caption"), Error, Ref);
    const auto* Ratio = Parameter<FFloatProperty>(Mix, TEXT("Ratio"), Error, CPF_OutParm);
    const auto* Accepted = Parameter<FBoolProperty>(Mix, TEXT("Accepted"), Error, CPF_OutParm);
    const auto* Destination = Parameter<FStructProperty>(Mix, TEXT("Destination"), Error, CPF_OutParm);
    const auto* Result = Parameter<FStrProperty>(Mix, K2::PN_ReturnValue, Error, CPF_OutParm | CPF_ReturnParm);
    if (!Points || !Scale || !Enabled || !Label || !Position || !Counter || !Caption || !Ratio || !Accepted ||
        !Destination || !Result)
        return false;
    if (Position->Struct != TBaseStructure<FVector>::Get() || Destination->Struct != Position->Struct ||
        Mix->GetReturnProperty() != Result)
    {
        Error = TEXT("Mix must use FVector for Position/Destination and return an FString.");
        return false;
    }

    const FString InputLabel = bEnabled ? TEXT("\u51b0\u971c\U0001F409") : TEXT("\u706b\u7130\U0001F525");
    const FString InputCaption = TEXT("\u5b9d\u7bb1\U0001F4E6");
    const FVector InputPosition(16777217.125, -2.25, 4096.5);
    const int32 Seed = bEnabled ? 11 : -37;
    FStructOnScope Parameters(Mix);
    uint8* Data = Parameters.GetStructMemory();
    Points->SetPropertyValue_InContainer(Data, 7);
    Scale->SetPropertyValue_InContainer(Data, 1.25f);
    Enabled->SetPropertyValue_InContainer(Data, bEnabled);
    Label->SetPropertyValue_InContainer(Data, InputLabel);
    *Position->ContainerPtrToValuePtr<FVector>(Data) = InputPosition;
    Counter->SetPropertyValue_InContainer(Data, Seed);
    Caption->SetPropertyValue_InContainer(Data, InputCaption);
    Accepted->SetPropertyValue_InContainer(Data, !bEnabled);
    Actor->ProcessEvent(Mix, Data);

    const int32 ExpectedCount = Seed + 7 * Revision;
    const FString ExpectedCaption = InputCaption + TEXT("|") + InputLabel;
    const FString ExpectedResult = InputLabel + TEXT("#") + FString::FromInt(ExpectedCount);
    const FVector ExpectedPosition = InputPosition + FVector(1, 2, 3);
    const FVector& ActualPosition = *Destination->ContainerPtrToValuePtr<FVector>(Data);
    if (Counter->GetPropertyValue_InContainer(Data) != ExpectedCount ||
        Caption->GetPropertyValue_InContainer(Data) != ExpectedCaption ||
        Ratio->GetPropertyValue_InContainer(Data) != 1.25f * Revision ||
        Accepted->GetPropertyValue_InContainer(Data) != bEnabled || ActualPosition != ExpectedPosition ||
        Result->GetPropertyValue_InContainer(Data) != ExpectedResult)
    {
        Error =
            FString::Printf(TEXT("%s.Mix V%d got Counter=%d Caption=%s Ratio=%g Accepted=%d Destination=%s Return=%s."),
                            *Actor->GetName(), Revision, Counter->GetPropertyValue_InContainer(Data),
                            *Caption->GetPropertyValue_InContainer(Data), Ratio->GetPropertyValue_InContainer(Data),
                            Accepted->GetPropertyValue_InContainer(Data), *ActualPosition.ToString(),
                            *Result->GetPropertyValue_InContainer(Data));
        return false;
    }
    return true;
}
} // namespace

bool AddOverrides(UClass* Parent, UBlueprint* Child, FString& Error)
{
    if (!IsValid(Parent) || !IsValid(Child) || Child->ParentClass != Parent ||
        FindObjectFast<UObject>(Child, ScoreName) || FindObjectFast<UObject>(Child, LabelName) ||
        FindObjectFast<UObject>(Child, DecorateName) ||
        FBlueprintEditorUtils::FindOverrideForFunction(Child, Parent, LabelName))
    {
        Error = TEXT("Expected a derived Blueprint without existing ScaleScore/OnLabel overrides.");
        return false;
    }
    UEdGraph* Events = FBlueprintEditorUtils::FindEventGraph(Child);
    UFunction* Add = UKismetMathLibrary::StaticClass()->FindFunctionByName(TEXT("Add_DoubleDouble"));
    UFunction* Capture = Parent->FindFunctionByName(TEXT("CaptureLabel"));
    if (!Events || !Add || !Capture || !K2::CanKismetOverrideFunction(Parent->FindFunctionByName(ScoreName)) ||
        !K2::FunctionCanBePlacedAsEvent(Parent->FindFunctionByName(LabelName)))
    {
        Error = TEXT("Missing EventGraph, Add_DoubleDouble, CaptureLabel or overridable ScaleScore/OnLabel.");
        return false;
    }
    Child->Modify();
    if (!OverrideScore(Parent, Child, Add))
    {
        Error = TEXT("Could not wire Parent.ScaleScore(Amount, Doubled) + 0.5.");
        return false;
    }
    UFunction* Decorate = Parent->FindFunctionByName(DecorateName);
    if (!Decorate || !K2::CanKismetOverrideFunction(Decorate) || K2::FunctionCanBePlacedAsEvent(Decorate))
    {
        Error = TEXT("Decorate must use a function override to preserve ref-only arguments.");
        return false;
    }
    UEdGraph* RefGraph =
        FBlueprintEditorUtils::CreateNewGraph(Child, DecorateName, UEdGraph::StaticClass(), K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph(Child, RefGraph, false, Parent);
    TArray<UK2Node_CallParentFunction*> Parents;
    RefGraph->GetNodesOfClass(Parents);
    if (Parents.Num() != 1)
    {
        Error = TEXT("Missing parent call in the Decorate override.");
        return false;
    }
    Events->Modify();
    FGraphNodeCreator<UK2Node_Event> Creator(*Events);
    UK2Node_Event* Event = Creator.CreateNode();
    Event->EventReference.SetExternalMember(LabelName, Parent);
    Event->bOverrideFunction = true;
    Event->NodePosY = 1344;
    Creator.Finalize();
    UK2Node_CallFunction* Handler = Call(Events, Capture, 384, Event->NodePosY);
    if (!Connect(Event, K2::PN_Then, Handler, K2::PN_Execute) || !Connect(Event, TEXT("Text"), Handler, TEXT("Text")) ||
        !Connect(Event, TEXT("Location"), Handler, TEXT("Location")) ||
        !Connect(Event, TEXT("Enabled"), Handler, TEXT("Enabled")))
    {
        Error = TEXT("Could not wire OnLabel(Text, Location, Enabled) to CaptureLabel.");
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
    return CheckMix(BaseActor, Revision, true, Error) && CheckMix(ChildActor, Revision, false, Error);
}
} // namespace UnrealNetFrameTest

#endif
