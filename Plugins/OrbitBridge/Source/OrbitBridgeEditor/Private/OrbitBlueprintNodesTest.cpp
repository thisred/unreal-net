#if WITH_DEV_AUTOMATION_TESTS

#include "OrbitScriptTypes.h"

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "UObject/StructOnScope.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrbitBlueprintNodesTest, "Orbit.Editor.BlueprintNodes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrbitBlueprintNodesTest::RunTest(const FString&)
{
    UClass* ScriptClass = UOrbitScanTargetScriptComponent::StaticClass();
    UFunction* Charge = ScriptClass->FindFunctionByName(TEXT("Charge"));
    if (!TestTrue(TEXT("Charge is Blueprint callable"), Charge && Charge->HasAnyFunctionFlags(FUNC_BlueprintCallable)))
    {
        return false;
    }

    const FName Name = MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("BP_OrbitProbe"));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(UActorComponent::StaticClass(),
                                                                    GetTransientPackage(), Name, BPTYPE_Normal);
    Blueprint->SetFlags(RF_Transient);
    Blueprint->ClearFlags(RF_Standalone);
    UEdGraph* Graph = FBlueprintEditorUtils::CreateNewGraph(Blueprint, TEXT("InvokeCharge"), UEdGraph::StaticClass(),
                                                            UEdGraphSchema_K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph(Blueprint, Graph, true, Charge);
    TArray<UK2Node_FunctionEntry*> Entries;
    TArray<UK2Node_FunctionResult*> Results;
    Graph->GetNodesOfClass(Entries);
    Graph->GetNodesOfClass(Results);
    if (!TestTrue(TEXT("Charge has a function entry and a return node"), Entries.Num() == 1 && Results.Num() == 1))
    {
        return false;
    }

    FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
    UK2Node_CallFunction* Call = Creator.CreateNode();
    Call->SetFromFunction(Charge);
    Creator.Finalize();
    using K2 = UEdGraphSchema_K2;
    UEdGraphPin* Self = Call->FindPin(K2::PN_Self);
    if (!TestNotNull(TEXT("Charge target pin"), Self))
    {
        return false;
    }
    UK2Node_FunctionEntry* Entry = Entries[0];
    UK2Node_FunctionResult* Result = Results[0];
    Entry->CreateUserDefinedPin(TEXT("ScriptComponent"), Self->PinType, EGPD_Output);
    const auto Connect = [Graph](UEdGraphPin* From, UEdGraphPin* To) {
        return From && To && Graph->GetSchema()->TryCreateConnection(From, To);
    };
    TestTrue(TEXT("Entry to Charge"), Connect(Entry->FindPin(K2::PN_Then), Call->FindPin(K2::PN_Execute)));
    TestTrue(TEXT("Charge to result"), Connect(Call->FindPin(K2::PN_Then), Result->FindPin(K2::PN_Execute)));
    TestTrue(TEXT("Component target"), Connect(Entry->FindPin(TEXT("ScriptComponent")), Self));
    TestTrue(TEXT("Amount input"), Connect(Entry->FindPin(TEXT("Amount")), Call->FindPin(TEXT("Amount"))));
    TestTrue(TEXT("Charge output"), Connect(Call->FindPin(K2::PN_ReturnValue), Result->FindPin(K2::PN_ReturnValue)));

    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    FKismetEditorUtilities::CompileBlueprint(Blueprint);
    if (!TestTrue(TEXT("K2 function graph compiled"), Blueprint->Status == BS_UpToDate))
    {
        return false;
    }
    UObject* Instance = NewObject<UObject>(GetTransientPackage(), Blueprint->GeneratedClass.Get());
    UFunction* Invoke = Instance->FindFunction(Graph->GetFName());
    if (!TestTrue(TEXT("InvokeCharge has executable bytecode"), Invoke && !Invoke->Script.IsEmpty()))
    {
        return false;
    }
    FObjectPropertyBase* Target = FindFProperty<FObjectPropertyBase>(Invoke, TEXT("ScriptComponent"));
    FIntProperty* Amount = FindFProperty<FIntProperty>(Invoke, TEXT("Amount"));
    FIntProperty* Output = FindFProperty<FIntProperty>(Invoke, K2::PN_ReturnValue);
    if (!TestTrue(TEXT("Compiled component, int32 input and int32 output"), Target && Amount && Output))
    {
        return false;
    }
    FStructOnScope Params(Invoke);
    uint8* Data = Params.GetStructMemory();
    Target->SetObjectPropertyValue_InContainer(Data, NewObject<UOrbitScanTargetScriptComponent>());
    Amount->SetPropertyValue_InContainer(Data, 7);
    Instance->ProcessEvent(Invoke, Data);
    TestEqual(TEXT("Unbound script returns -1 through Blueprint"), Output->GetPropertyValue_InContainer(Data), -1);
    return true;
}

#endif
