#include "OrbitComponentReference.h"

#include "BPVariableDragDropAction.h"
#include "Components/SceneComponent.h"
#include "DetailWidgetRow.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GameFramework/Actor.h"
#include "IPropertyTypeCustomization.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "SDropTarget.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "OrbitBridgeEditor"

namespace
{
UBlueprint* FindComponentBlueprint(UObject* Context)
{
    if (const AActor* Actor = Cast<AActor>(Context))
    {
        return UBlueprint::GetBlueprintFromClass(Actor->GetClass());
    }
    UActorComponent* Component = Cast<UActorComponent>(Context);
    if (!Component)
    {
        return nullptr;
    }
    if (UBlueprint* Blueprint = Component->GetTypedOuter<UBlueprint>())
    {
        return Blueprint;
    }
    UClass* OwnerClass = Component->GetOwner() ? Component->GetOwner()->GetClass()
                                               : Component->GetTypedOuter<UBlueprintGeneratedClass>();
    return OwnerClass ? UBlueprint::GetBlueprintFromClass(OwnerClass) : nullptr;
}

TArray<FName> GetSceneComponentNames(UObject* Context)
{
    TArray<FName> Names;
    UBlueprint* Blueprint = FindComponentBlueprint(Context);
    const UActorComponent* Component = Cast<UActorComponent>(Context);
    AActor* Owner = Component ? Component->GetOwner() : Cast<AActor>(Context);
    if (!Owner && Blueprint && Blueprint->GeneratedClass)
    {
        Owner = Cast<AActor>(Blueprint->GeneratedClass->GetDefaultObject(false));
    }
    if (Owner)
    {
        for (const USceneComponent* Scene : TInlineComponentArray<USceneComponent*>(Owner))
        {
            Names.AddUnique(Scene->GetFName());
        }
    }
    for (; Blueprint; Blueprint = UBlueprint::GetBlueprintFromClass(Blueprint->ParentClass))
    {
        if (Blueprint->SimpleConstructionScript)
        {
            for (const USCS_Node* Node : Blueprint->SimpleConstructionScript->GetAllNodes())
            {
                if (Node && Node->ComponentClass && Node->ComponentClass->IsChildOf<USceneComponent>())
                {
                    Names.AddUnique(Node->GetVariableName());
                }
            }
        }
    }
    Names.Sort(FNameLexicalLess());
    return Names;
}

FName ResolveComponentDrag(UObject* Context, const TSharedPtr<FDragDropOperation>& Operation)
{
    // The Components tree uses a private drag type derived from this public Kismet operation.
    if (!Operation || !Operation->IsOfType<FKismetVariableDragDropAction>())
    {
        return NAME_None;
    }
    const UBlueprint* Blueprint = FindComponentBlueprint(Context);
    const auto* Property = CastField<FObjectPropertyBase>(
        StaticCastSharedPtr<FKismetVariableDragDropAction>(Operation)->GetVariableProperty());
    if (!Blueprint || !Property || Property->GetOwnerClass() != Blueprint->SkeletonGeneratedClass.Get() ||
        !Property->PropertyClass->IsChildOf<USceneComponent>())
    {
        return NAME_None;
    }
    const FName Name = Property->GetFName();
    return GetSceneComponentNames(Context).Contains(Name) ? Name : NAME_None;
}

class FOrbitComponentReferenceCustomization final : public IPropertyTypeCustomization
{
  public:
    static TSharedRef<IPropertyTypeCustomization> MakeInstance()
    {
        return MakeShared<FOrbitComponentReferenceCustomization>();
    }

    void CustomizeHeader(TSharedRef<IPropertyHandle> Handle, FDetailWidgetRow& Row,
                         IPropertyTypeCustomizationUtils&) override
    {
        NameHandle = Handle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FOrbitComponentReference, ComponentName));
        if (!NameHandle)
        {
            return;
        }
        TArray<UObject*> Outers;
        Handle->GetOuterObjects(Outers);
        if (Outers.Num() == 1 && (Cast<AActor>(Outers[0]) || Cast<UActorComponent>(Outers[0])))
        {
            Context = Outers[0];
        }

        Row.NameContent()[Handle->CreatePropertyNameWidget()];
        Row.ValueContent().MinDesiredWidth(180.f)
        [
            SNew(SDropTarget)
            .OnAllowDrop(this, &FOrbitComponentReferenceCustomization::AllowDrop)
            .OnDropped(this, &FOrbitComponentReferenceCustomization::Drop)
            .bOnlyRecognizeOnDragEnter(true)
            [
                SNew(SComboButton)
                .IsEnabled(NameHandle->IsEditable() && Context.IsValid())
                .ToolTipText(LOCTEXT("SceneComponentHint", "Drag a scene component from this Blueprint or choose it here."))
                .OnGetMenuContent(this, &FOrbitComponentReferenceCustomization::BuildMenu)
                .ButtonContent()
                [
                    SNew(STextBlock)
                    .Font(IPropertyTypeCustomizationUtils::GetRegularFont())
                    .Text(this, &FOrbitComponentReferenceCustomization::GetLabel)
                ]
            ]
        ];
    }

    void CustomizeChildren(TSharedRef<IPropertyHandle>, IDetailChildrenBuilder&,
                           IPropertyTypeCustomizationUtils&) override
    {
    }

  private:
    FText GetLabel() const
    {
        FName Name;
        if (NameHandle->GetValue(Name) == FPropertyAccess::MultipleValues)
        {
            return LOCTEXT("MultipleValues", "Multiple Values");
        }
        return FText::FromName(Name);
    }

    void SetName(FName Name)
    {
        if (NameHandle->IsValidHandle() && NameHandle->IsEditable() && Context.IsValid())
        {
            NameHandle->SetValue(Name);
        }
    }

    TSharedRef<SWidget> BuildMenu()
    {
        FMenuBuilder Menu(true, nullptr);
        TArray<FName> Names = GetSceneComponentNames(Context.Get());
        Names.Insert(NAME_None, 0);
        for (FName Name : Names)
        {
            Menu.AddMenuEntry(
                FText::FromName(Name), FText::GetEmpty(), FSlateIcon(),
                FUIAction(FExecuteAction::CreateSP(this, &FOrbitComponentReferenceCustomization::SetName, Name)));
        }
        return Menu.MakeWidget();
    }

    bool AllowDrop(TSharedPtr<FDragDropOperation> Operation) const
    {
        return NameHandle->IsEditable() && !ResolveComponentDrag(Context.Get(), Operation).IsNone();
    }

    FReply Drop(const FGeometry&, const FDragDropEvent& Event)
    {
        const FName Name = ResolveComponentDrag(Context.Get(), Event.GetOperation());
        if (Name.IsNone())
        {
            return FReply::Unhandled();
        }
        SetName(Name);
        return FReply::Handled();
    }

    TWeakObjectPtr<UObject> Context;
    TSharedPtr<IPropertyHandle> NameHandle;
};
} // namespace

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrbitActorReferenceTest, "Orbit.Editor.ActorReference",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrbitActorReferenceTest::RunTest(const FString&)
{
    UBlueprint* Blueprint = LoadObject<UBlueprint>(nullptr, TEXT("/Game/Orbit/Blueprints/BP_ScanTarget.BP_ScanTarget"));
    if (!Blueprint || !Blueprint->GeneratedClass || !Blueprint->SkeletonGeneratedClass)
    {
        AddError(TEXT("The target Blueprint needs a generated class and a skeleton."));
        return false;
    }
    AActor* Defaults = Cast<AActor>(Blueprint->GeneratedClass->GetDefaultObject());
    const FName Mesh(TEXT("SignalMesh"));
    const TArray<FName> Names = GetSceneComponentNames(Defaults);
    TestTrue(TEXT("Actor defaults can select the local mesh"), Names.Contains(Mesh));
    TestFalse(TEXT("Actor picker excludes non-scene components"), Names.Contains(FName(TEXT("ManagedScript"))));
    const TSharedPtr<FDragDropOperation> Drag = FKismetVariableDragDropAction::New(
        nullptr, Mesh, Blueprint->SkeletonGeneratedClass.Get(), FNodeCreationAnalytic());
    TestEqual(TEXT("Actor defaults accept a component dragged from their own Blueprint"),
              ResolveComponentDrag(Defaults, Drag), Mesh);
    Drag->OnDrop(false, FDragDropEvent(FPointerEvent(), Drag));
    return true;
}
#endif

class FOrbitBridgeEditorModule final : public IModuleInterface
{
  public:
    void StartupModule() override
    {
        auto& Editor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
        TypeName = FOrbitComponentReference::StaticStruct()->GetFName();
        Editor.RegisterCustomPropertyTypeLayout(TypeName, FOnGetPropertyTypeCustomizationInstance::CreateStatic(
                                                              &FOrbitComponentReferenceCustomization::MakeInstance));
        Editor.NotifyCustomizationModuleChanged();
    }

    void ShutdownModule() override
    {
        if (auto* Editor = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
        {
            Editor->UnregisterCustomPropertyTypeLayout(TypeName);
            Editor->NotifyCustomizationModuleChanged();
        }
    }

  private:
    FName TypeName;
};

IMPLEMENT_MODULE(FOrbitBridgeEditorModule, OrbitBridgeEditor)

#undef LOCTEXT_NAMESPACE
