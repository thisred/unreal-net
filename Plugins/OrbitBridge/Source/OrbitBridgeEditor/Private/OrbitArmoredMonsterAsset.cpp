#if WITH_DEV_AUTOMATION_TESTS

#include "OrbitScriptTypes.h"

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CallParentFunction.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_VariableSet.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"
#include "UObject/Script.h"
#include "UObject/StructOnScope.h"

namespace OrbitArmoredAsset
{
using K2 = UEdGraphSchema_K2;
constexpr TCHAR PackagePath[] = TEXT("/Game/Orbit/Blueprints/BP_ArmoredMonster");
const FName DamageName(TEXT("ComputeDamage"));
const FName NotifyName(TEXT("OnHealthChanged"));
const FName WriteName(TEXT("SetAndReadHealth"));

template <typename T> T* SingleNode(UEdGraph* Graph)
{
    TArray<T*> Nodes;
    Graph->GetNodesOfClass(Nodes);
    return Nodes.Num() == 1 ? Nodes[0] : nullptr;
}

bool Link(UEdGraphNode* From, FName Output, UEdGraphNode* To, FName Input)
{
    UEdGraphPin* Out = From ? From->FindPin(Output, EGPD_Output) : nullptr;
    UEdGraphPin* In = To ? To->FindPin(Input, EGPD_Input) : nullptr;
    if (!Out || !In || !From->GetSchema()->TryCreateConnection(Out, In))
    {
        UE_LOG(LogTemp, Error, TEXT("Cannot wire %s.%s to %s.%s"), *GetNameSafe(From), *Output.ToString(),
               *GetNameSafe(To), *Input.ToString());
        return false;
    }
    return true;
}

UK2Node_CallFunction* Call(UEdGraph& Graph, UFunction* Function, int32 X, int32 Y)
{
    FGraphNodeCreator<UK2Node_CallFunction> Creator(Graph);
    UK2Node_CallFunction* Node = Creator.CreateNode();
    Node->SetFromFunction(Function);
    Node->NodePosX = X;
    Node->NodePosY = Y;
    Creator.Finalize();
    return Node;
}

bool OverrideDamage(UBlueprint* Blueprint)
{
    UFunction* Add = UKismetMathLibrary::StaticClass()->FindFunctionByName(TEXT("Add_IntInt"));
    if (!Add)
        return false;
    UEdGraph* Graph =
        FBlueprintEditorUtils::CreateNewGraph(Blueprint, DamageName, UEdGraph::StaticClass(), K2::StaticClass());
    // A K2 override automatically wires the parent call, including its input and output pins.
    FBlueprintEditorUtils::AddFunctionGraph(Blueprint, Graph, false, AMonster::StaticClass());
    auto* Parent = SingleNode<UK2Node_CallParentFunction>(Graph);
    auto* Result = SingleNode<UK2Node_FunctionResult>(Graph);
    if (!Parent || !Result)
        return false;
    Parent->NodePosX = 288;
    Result->NodePosX = 912;
    UK2Node_CallFunction* Sum = Call(*Graph, Add, 624, 96);
    UEdGraphPin* Bonus = Sum->FindPin(TEXT("B"), EGPD_Input);
    if (!Bonus)
        return false;
    Graph->GetSchema()->TrySetDefaultValue(*Bonus, TEXT("5"));
    return Link(Parent, K2::PN_ReturnValue, Sum, TEXT("A")) &&
           Link(Sum, K2::PN_ReturnValue, Result, K2::PN_ReturnValue);
}

bool ImplementNotification(UBlueprint* Blueprint)
{
    UEdGraph* Graph = FBlueprintEditorUtils::FindEventGraph(Blueprint);
    if (!Graph)
        return false;
    FGraphNodeCreator<UK2Node_Event> Creator(*Graph);
    UK2Node_Event* Event = Creator.CreateNode();
    Event->EventReference.SetExternalMember(NotifyName, AMonster::StaticClass());
    Event->bOverrideFunction = true;
    Event->NodePosY = 896;
    Creator.Finalize();
    auto* Setter = GetDefault<K2>()->SpawnVariableSetNode(FVector2D(384, 896), Graph, TEXT("LastNotifiedHealth"),
                                                          AMonster::StaticClass());
    return Link(Event, K2::PN_Then, Setter, K2::PN_Execute) &&
           Link(Event, TEXT("Remaining"), Setter, TEXT("LastNotifiedHealth"));
}

bool AddHealthFunction(UBlueprint* Blueprint)
{
    UFunction* Read = AMonster::StaticClass()->FindFunctionByName(TEXT("QueryHealth"));
    if (!Read)
        return false;
    UEdGraph* Graph =
        FBlueprintEditorUtils::CreateNewGraph(Blueprint, WriteName, UEdGraph::StaticClass(), K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph(Blueprint, Graph, true, Read);
    auto* Entry = SingleNode<UK2Node_FunctionEntry>(Graph);
    auto* Result = SingleNode<UK2Node_FunctionResult>(Graph);
    if (!Entry || !Result)
        return false;
    FEdGraphPinType Integer;
    Integer.PinCategory = K2::PC_Int;
    Entry->CreateUserDefinedPin(TEXT("Value"), Integer, EGPD_Output);
    Result->NodePosX = 976;
    auto* Setter =
        GetDefault<K2>()->SpawnVariableSetNode(FVector2D(320, 0), Graph, TEXT("Health"), AMonster::StaticClass());
    UK2Node_CallFunction* Query = Call(*Graph, Read, 608, 0);
    return Link(Entry, K2::PN_Then, Setter, K2::PN_Execute) && Link(Entry, TEXT("Value"), Setter, TEXT("Health")) &&
           Link(Setter, K2::PN_Then, Query, K2::PN_Execute) && Link(Query, K2::PN_Then, Result, K2::PN_Execute) &&
           Link(Query, K2::PN_ReturnValue, Result, K2::PN_ReturnValue);
}

bool VerifyGraphs(UBlueprint* Blueprint, UClass* Parent)
{
    UClass* Class = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
    if (!Class || Class->GetSuperClass() != Parent)
        return false;
    UWorld* World = GEditor->GetEditorWorldContext().World();
    FActorSpawnParameters Params;
    Params.ObjectFlags = RF_Transient;
    AMonster* Instance = World ? World->SpawnActor<AMonster>(Class, Params) : nullptr;
    if (!Instance)
        return false;
    FEditorScriptExecutionGuard Guard;
    auto Invoke = [Instance, Class](FName Name, FName Argument, int32 Value, int32 Expected) {
        UFunction* Function = Class->FindFunctionByName(Name, EIncludeSuperFlag::ExcludeSuper);
        if (!Function || Function->Script.IsEmpty())
            return false;
        FStructOnScope Data(Function);
        FIntProperty* Input = FindFProperty<FIntProperty>(Function, Argument);
        FIntProperty* Output = CastField<FIntProperty>(Function->GetReturnProperty());
        if (!Input || (Name != NotifyName && !Output))
            return false;
        Input->SetPropertyValue_InContainer(Data.GetStructMemory(), Value);
        Instance->ProcessEvent(Function, Data.GetStructMemory());
        return !Output || Output->GetPropertyValue_InContainer(Data.GetStructMemory()) == Expected;
    };
    FIntProperty* Health = FindFProperty<FIntProperty>(Class, TEXT("Health"));
    FIntProperty* Last = FindFProperty<FIntProperty>(Class, TEXT("LastNotifiedHealth"));
    // The editor world has no managed session. Parent damage and QueryHealth both return -1.
    const bool Passed =
        Health && Last && Invoke(DamageName, TEXT("Damage"), 7, 4) && Invoke(NotifyName, TEXT("Remaining"), 117, 0) &&
        Last->GetPropertyValue_InContainer(Instance) == 117 && Invoke(WriteName, TEXT("Value"), 145, -1) &&
        Health->GetPropertyValue_InContainer(Instance) == 145;
    Instance->Destroy();
    return Passed;
}
} // namespace OrbitArmoredAsset

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrbitArmoredAsset, "Orbit.Tools.BuildArmoredMonster",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrbitArmoredAsset::RunTest(const FString&)
{
    using namespace OrbitArmoredAsset;
    FString Step;
    if (!FParse::Value(FCommandLine::Get(), TEXT("OrbitArmored="), Step))
        return true;
    UClass* Parent = LoadClass<AMonster>(nullptr, TEXT("/Game/Orbit/Blueprints/BP_Monster.BP_Monster_C"));
    if (!TestNotNull(TEXT("Cooked parent Blueprint class"), Parent))
        return false;
    if (Step == TEXT("Reload"))
    {
        UBlueprint* Blueprint =
            LoadObject<UBlueprint>(nullptr, TEXT("/Game/Orbit/Blueprints/BP_ArmoredMonster.BP_ArmoredMonster"));
        if (!TestTrue(TEXT("Run the saved Blueprint graphs"), VerifyGraphs(Blueprint, Parent)))
            return false;
    }
    else if (Step == TEXT("Create") && !FPackageName::DoesPackageExist(PackagePath))
    {
        UPackage* Package = CreatePackage(PackagePath);
        UBlueprint* Blueprint =
            FKismetEditorUtilities::CreateBlueprint(Parent, Package, TEXT("BP_ArmoredMonster"), BPTYPE_Normal);
        if (!TestNotNull(TEXT("Created child Blueprint"), Blueprint) ||
            !TestTrue(TEXT("Override ComputeDamage"), OverrideDamage(Blueprint)) ||
            !TestTrue(TEXT("Implement OnHealthChanged"), ImplementNotification(Blueprint)) ||
            !TestTrue(TEXT("Add SetAndReadHealth"), AddHealthFunction(Blueprint)))
            return false;
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
        FKismetEditorUtilities::CompileBlueprint(Blueprint);
        if (!TestTrue(TEXT("Compile graphs"), Blueprint->Status == BS_UpToDate) ||
            !TestTrue(TEXT("Run the new Blueprint graphs"), VerifyGraphs(Blueprint, Parent)))
            return false;
        FSavePackageArgs Args;
        Args.TopLevelFlags = RF_Public | RF_Standalone;
        const FString File =
            FPackageName::LongPackageNameToFilename(PackagePath, FPackageName::GetAssetPackageExtension());
        if (!TestTrue(TEXT("Save generated Blueprint"), UPackage::SavePackage(Package, Blueprint, *File, Args)))
            return false;
    }
    else
    {
        AddError(TEXT("Use OrbitArmored=Reload or OrbitArmored=Create with an empty destination."));
        return false;
    }
    UE_LOG(LogTemp, Display, TEXT("Verified BP_ArmoredMonster %s graphs"), *Step);
    return true;
}

#endif
