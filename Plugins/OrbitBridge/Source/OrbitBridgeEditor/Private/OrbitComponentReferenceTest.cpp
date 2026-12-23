#if WITH_DEV_AUTOMATION_TESTS

#include "OrbitComponentReference.h"

#include "BPVariableDragDropAction.h"
#include "Components/ActorComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "Layout/Children.h"
#include "Misc/AutomationTest.h"
#include "PropertyEditorModule.h"
#include "Widgets/SWidget.h"

namespace
{
TSharedPtr<SWidget> FindDropTarget(const TSharedPtr<SWidget>& Widget)
{
    if (!Widget || Widget->GetType() == TEXT("SDropTarget"))
    {
        return Widget;
    }
    FChildren* Children = Widget->GetChildren();
    for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
    {
        if (TSharedPtr<SWidget> Target = FindDropTarget(Children->GetChildAt(Index)))
        {
            return Target;
        }
    }
    return nullptr;
}

TSharedPtr<SWidget> FindSignalSource(const TArray<TSharedRef<IDetailTreeNode>>& Rows)
{
    for (const TSharedRef<IDetailTreeNode>& Row : Rows)
    {
        if (Row->GetNodeName() == TEXT("SignalSource"))
        {
            return FindDropTarget(Row->CreateNodeWidgets().ValueWidget);
        }
        TArray<TSharedRef<IDetailTreeNode>> Children;
        Row->GetChildren(Children);
        if (TSharedPtr<SWidget> Target = FindSignalSource(Children))
        {
            return Target;
        }
    }
    return nullptr;
}

bool DropVariable(SWidget& Target, UBlueprint& Source, FName Name)
{
    const TSharedPtr<FDragDropOperation> Operation =
        FKismetVariableDragDropAction::New(nullptr, Name, Source.SkeletonGeneratedClass.Get(), FNodeCreationAnalytic());
    const FGeometry Geometry;
    const FDragDropEvent Event(FPointerEvent(), Operation);
    Target.OnDragEnter(Geometry, Event);
    const bool Accepted = Target.OnDragOver(Geometry, Event).IsEventHandled();
    const bool Dropped = Target.OnDrop(Geometry, Event).IsEventHandled();
    Operation->OnDrop(Dropped, Event);
    return Accepted && Dropped;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrbitComponentReferenceTest, "Orbit.Editor.ComponentReference",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrbitComponentReferenceTest::RunTest(const FString&)
{
    UBlueprint* Target = LoadObject<UBlueprint>(nullptr, TEXT("/Game/Orbit/Blueprints/BP_ScanTarget.BP_ScanTarget"));
    UBlueprint* Relay = LoadObject<UBlueprint>(nullptr, TEXT("/Game/Orbit/Blueprints/BP_ScanRelay.BP_ScanRelay"));
    if (!TestNotNull(TEXT("Target Blueprint"), Target) || !TestNotNull(TEXT("Relay Blueprint"), Relay) ||
        !TestNotNull(TEXT("Construction script"), Target->SimpleConstructionScript.Get()))
    {
        return false;
    }
    USCS_Node* Node = Target->SimpleConstructionScript->FindSCSNode(TEXT("ManagedScript"));
    if (!TestNotNull(TEXT("Script component template"), Node))
    {
        return false;
    }
    // Use the template's actual Blueprint scope without changing the saved component.
    UActorComponent* Script = NewObject<UActorComponent>(Target->GeneratedClass.Get(), Node->ComponentClass, NAME_None,
                                                         RF_Transient | RF_Transactional);
    FStructProperty* Source = FindFProperty<FStructProperty>(Script->GetClass(), TEXT("SignalSource"));
    if (!Source || Source->Struct != FOrbitComponentReference::StaticStruct())
    {
        AddError(TEXT("ManagedScript must expose the generated SignalSource reference."));
        return false;
    }
    auto* Reference = Source->ContainerPtrToValuePtr<FOrbitComponentReference>(Script);
    Reference->ComponentName = NAME_None;
    auto& Editor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
    TSharedRef<IPropertyRowGenerator> Rows = Editor.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
    Rows->SetObjects({Script});
    TSharedPtr<SWidget> DropTarget = FindSignalSource(Rows->GetRootTreeNodes());
    if (!TestTrue(TEXT("Details exposes the component drop target"), DropTarget.IsValid()))
    {
        return false;
    }

    const FName Mesh(TEXT("SignalMesh"));
    TestFalse(TEXT("Reject same name from another Blueprint"), DropVariable(*DropTarget, *Relay, Mesh));
    TestFalse(TEXT("Reject non-scene component"), DropVariable(*DropTarget, *Target, TEXT("ManagedScript")));
    TestTrue(TEXT("Rejected drops did not change the value"), Reference->ComponentName.IsNone());
    TestTrue(TEXT("Accept the local scene component"), DropVariable(*DropTarget, *Target, Mesh));
    TestEqual(TEXT("Details wrote the scene component name"), Reference->ComponentName, Mesh);
    return true;
}

#endif
