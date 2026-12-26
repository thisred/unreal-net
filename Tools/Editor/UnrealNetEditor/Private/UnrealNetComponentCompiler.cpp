#include "UnrealNetComponentCompiler.h"
#include "BlueprintCompilationManager.h"
#include "Components/ActorComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/Actor.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/InheritableComponentHandler.h"
#include "GameFramework/RotatingMovementComponent.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "OrbitManagedActor.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#endif

namespace
{
FDelegateHandle CookBindingHandle;

const UActorComponent* FindDeclaredComponent(const UBlueprint* Asset, UClass* Native, const FString& Name)
{
    auto* Generated = Cast<UBlueprintGeneratedClass>(Asset->GeneratedClass.Get());
    auto FindNode = [&Name, Generated](const USimpleConstructionScript* Tree) -> const UActorComponent*
    {
        if (Tree)
            for (const USCS_Node* Node : Tree->GetAllNodes())
                if (IsValid(Node) && Node->GetVariableName().ToString().Equals(Name, ESearchCase::CaseSensitive))
                    // Match USCS_Node::ExecuteNodeOnActor, including a child override of an inherited template.
                    return Generated ? Node->GetActualComponentTemplate(Generated) : Node->ComponentTemplate.Get();
        return nullptr;
    };
    if (const auto* Local = FindNode(Asset->SimpleConstructionScript.Get()))
        return Local;
    for (const UClass* Base = Asset->ParentClass.Get(); Base && Base != Native; Base = Base->GetSuperClass())
        if (const auto* Parent = Cast<UBlueprintGeneratedClass>(Base))
            if (const auto* Inherited = FindNode(Parent->SimpleConstructionScript.Get()))
                return Inherited;
    // A Blueprint can customize a native component. Never force construction of an unfinished CDO.
    const auto* Defaults = Generated ? Cast<AActor>(Generated->GetDefaultObject(false)) : nullptr;
    if (!Defaults)
        Defaults = Native->GetDefaultObject<AActor>();
    for (const UActorComponent* Part : Defaults->GetComponents())
        if (IsValid(Part) && Part->GetName().Equals(Name, ESearchCase::CaseSensitive))
            return Part;
    return nullptr;
}

FString CheckRequirements(const UBlueprint* Asset, UClass* Native, const FString& Metadata)
{
    TArray<FString> Requirements;
    Metadata.ParseIntoArray(Requirements, TEXT("|"));
    for (FString& Requirement : Requirements)
    {
        const bool bOptional = Requirement.RemoveFromStart(TEXT("?"));
        FString Name, Path;
        if (!Requirement.Split(TEXT(":"), &Name, &Path))
            return FString::Printf(TEXT("Invalid BindComponent metadata on %s"), *Native->GetName());
        const auto* Template = FindDeclaredComponent(Asset, Native, Name);
        const UClass* Actual = IsValid(Template) ? Template->GetClass() : nullptr;
        if (!Actual && (bOptional || Asset->bGenerateAbstractClass))
            continue;
        const UClass* Base = Actual;
        while (Base && Base->GetPathName() != Path)
            Base = Base->GetSuperClass();
        if (!Base)
            return FString::Printf(TEXT("%s [BindComponent] %s requires %s, found %s."),
                *Asset->GetPathName(), *Name, *Path, Actual ? *Actual->GetPathName() : TEXT("no component"));
        if (!bOptional && Template->IsEditorOnly())
            return FString::Printf(TEXT("%s [BindComponent] %s requires %s, but the component is editor-only and will not be cooked."),
                *Asset->GetPathName(), *Name, *Path);
    }
    return {};
}

// Cooking can save a previously compiled Blueprint without running the compiler extension.
// Inspect the exported class even when its editor-only source asset is not itself being saved.
void CheckCookedBindings(UObject* Object, FObjectPreSaveContext Context)
{
    if (!Context.IsCooking())
        return;
    const auto* Generated = Cast<UBlueprintGeneratedClass>(Object);
    if (!Generated || !Generated->IsChildOf<AActor>())
        return;
    const auto* Asset = Cast<UBlueprint>(Generated->ClassGeneratedBy);
    if (!Asset || Asset->GeneratedClass.Get() != Generated)
        return;
    const FString Error = UUnrealNetComponentCompiler::CheckBindings(Asset);
    if (!Error.IsEmpty())
        UE_LOG(LogTemp, Error, TEXT("%s"), *Error);
}
}

void UUnrealNetComponentCompiler::Initialize()
{
    FBlueprintCompilationManager::RegisterCompilerExtension(UBlueprint::StaticClass(), GetMutableDefault<UUnrealNetComponentCompiler>());
    CookBindingHandle = FCoreUObjectDelegates::OnObjectPreSave.AddStatic(&CheckCookedBindings);
}

void UUnrealNetComponentCompiler::Shutdown()
{
    FCoreUObjectDelegates::OnObjectPreSave.Remove(CookBindingHandle);
}

FString UUnrealNetComponentCompiler::CheckBindings(const UBlueprint* Asset)
{
    UClass* Native = Asset ? Asset->ParentClass.Get() : nullptr;
    while (Native && !Native->HasAnyClassFlags(CLASS_Native))
        Native = Native->GetSuperClass();
    if (!Native || !Native->IsChildOf<AActor>())
        return {};
    // Generated classes include inherited requirements. A hand-written native intermediate
    // may not repeat the metadata, so locate the nearest declaration in the native chain.
    for (const UClass* Base = Native; Base; Base = Base->GetSuperClass())
        if (const FString* Metadata = Base->FindMetaData(TEXT("OrbitBoundComponents")))
            return CheckRequirements(Asset, Native, *Metadata);
    return {};
}

void UUnrealNetComponentCompiler::ProcessBlueprintCompiled(const FKismetCompilerContext& Context, const FBlueprintCompiledData&)
{
    const FString Error = CheckBindings(Context.Blueprint);
    if (!Error.IsEmpty())
        Context.MessageLog.Error(*Error);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetComponentBindingsTest, "UnrealNet.ComponentBindings",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetComponentBindingsTest::RunTest(const FString&)
{
    auto Create = [](UClass* Base)
    {
        UPackage* Outer = GetTransientPackage();
        const FName Name = MakeUniqueObjectName(Outer, UBlueprint::StaticClass(), TEXT("BP_BoundComponentTest"));
        UBlueprint* Asset = FKismetEditorUtilities::CreateBlueprint(Base, Outer, Name, BPTYPE_Normal);
        if (Asset)
        {
            Asset->SetFlags(RF_Transient);
            Asset->ClearFlags(RF_Standalone);
        }
        return Asset;
    };
    UClass* Native = AOrbitManagedActor::StaticClass();
    TStrongObjectPtr<UBlueprint> Parent(Create(Native));
    if (!TestNotNull(TEXT("Parent Blueprint"), Parent.Get()) ||
        !TestNotNull(TEXT("Parent SCS"), Parent->SimpleConstructionScript.Get()))
        return false;
    auto* Node = Parent->SimpleConstructionScript->CreateNode(URotatingMovementComponent::StaticClass(), TEXT("Turntable"));
    if (!TestNotNull(TEXT("Movement node"), Node))
        return false;
    Parent->SimpleConstructionScript->AddNode(Node);
    FKismetEditorUtilities::CompileBlueprint(Parent.Get());
    if (!TestNotNull(TEXT("Compiled parent"), Parent->GeneratedClass.Get()))
        return false;
    const FString Required = TEXT("Turntable:/Script/Engine.MovementComponent");
    const FString Optional = TEXT("?Turntable:/Script/Engine.MovementComponent");
    TestTrue(TEXT("Native root and derived non-scene component"),
        CheckRequirements(Parent.Get(), Native, TEXT("OrbitRoot:/Script/Engine.SceneComponent|") + Required).IsEmpty());
    TestTrue(TEXT("Missing optional component"),
        CheckRequirements(Parent.Get(), Native, TEXT("?Absent:/Script/Engine.ActorComponent")).IsEmpty());
    TestTrue(TEXT("Missing required component"),
        CheckRequirements(Parent.Get(), Native, TEXT("Absent:/Script/Engine.ActorComponent")).Contains(TEXT("no component")));
    TestTrue(TEXT("Wrong optional component type"),
        CheckRequirements(Parent.Get(), Native, TEXT("?Turntable:/Script/Engine.CameraComponent")).Contains(TEXT("RotatingMovementComponent")));
    TStrongObjectPtr<UBlueprint> Child(Create(Parent->GeneratedClass.Get()));
    if (!TestNotNull(TEXT("Child Blueprint"), Child.Get()) ||
        !TestNotNull(TEXT("Child generated class"), Child->GeneratedClass.Get()))
        return false;
    TestTrue(TEXT("Inherited node"), CheckRequirements(Child.Get(), Native, Required).IsEmpty());
    auto* Generated = CastChecked<UBlueprintGeneratedClass>(Child->GeneratedClass.Get());
    auto* Handler = Generated->GetInheritableComponentHandler(true);
    if (!TestNotNull(TEXT("Template overrides enabled"), Handler))
        return false;
    auto* Override = Handler->CreateOverridenComponentTemplate(FComponentKey(Node));
    if (!TestNotNull(TEXT("Child template"), Override))
        return false;
    Override->bIsEditorOnly = true;
    TestTrue(TEXT("Required inherited editor-only override is rejected"),
        CheckRequirements(Child.Get(), Native, Required).Contains(TEXT("editor-only")));
    TestTrue(TEXT("Optional editor-only override can be stripped"), CheckRequirements(Child.Get(), Native, Optional).IsEmpty());
    TestTrue(TEXT("Parent is unaffected"), CheckRequirements(Parent.Get(), Native, Required).IsEmpty());
    Child->bGenerateAbstractClass = true;
    TestTrue(TEXT("Abstract Blueprint can defer missing component"),
        CheckRequirements(Child.Get(), Native, TEXT("Absent:/Script/Engine.ActorComponent")).IsEmpty());
    return true;
}
#endif
