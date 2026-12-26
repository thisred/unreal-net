#include "UnrealNetComponentCompiler.h"
#include "Components/ActorComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/Actor.h"

namespace
{
// During compilation the Blueprint's new CDO need not exist yet. Read its SCS and the
// inherited SCS declarations, and inspect only the already constructed native CDO.
const UClass* FindDeclaredComponent(const UBlueprint* Asset, UClass* Native, const FString& Name)
{
    auto FindNode = [&Name](const USimpleConstructionScript* Tree) -> const UClass*
    {
        if (Tree)
            for (const USCS_Node* Node : Tree->GetAllNodes())
                if (IsValid(Node) && Node->GetVariableName().ToString().Equals(Name, ESearchCase::CaseSensitive))
                    return Node->ComponentClass.Get();
        return nullptr;
    };
    if (const UClass* Local = FindNode(Asset->SimpleConstructionScript.Get()))
        return Local;
    for (const UClass* Base = Asset->ParentClass.Get(); Base && Base != Native; Base = Base->GetSuperClass())
        if (const auto* Parent = Cast<UBlueprintGeneratedClass>(Base))
            if (const UClass* Inherited = FindNode(Parent->SimpleConstructionScript.Get()))
                return Inherited;
    for (const UActorComponent* Part : Native->GetDefaultObject<AActor>()->GetComponents())
        if (IsValid(Part) && Part->GetName().Equals(Name, ESearchCase::CaseSensitive))
            return Part->GetClass();
    return nullptr;
}
}

FString UUnrealNetComponentCompiler::CheckBindings(const UBlueprint* Asset)
{
    UClass* Native = Asset ? Asset->ParentClass.Get() : nullptr;
    while (Native && !Native->HasAnyClassFlags(CLASS_Native))
        Native = Native->GetSuperClass();
    if (!Native || !Native->IsChildOf<AActor>() || !Native->HasMetaData(TEXT("OrbitBoundComponents")))
        return {};

    TArray<FString> Requirements;
    Native->GetMetaData(TEXT("OrbitBoundComponents")).ParseIntoArray(Requirements, TEXT("|"));
    for (FString& Requirement : Requirements)
    {
        const bool bOptional = Requirement.RemoveFromStart(TEXT("?"));
        FString Name, Path;
        if (!Requirement.Split(TEXT(":"), &Name, &Path))
            return FString::Printf(TEXT("Invalid BindComponent metadata on %s"), *Native->GetName());
        const UClass* Actual = FindDeclaredComponent(Asset, Native, Name);
        if (!Actual && (bOptional || Asset->bGenerateAbstractClass))
            continue;
        const UClass* Base = Actual;
        while (Base && Base->GetPathName() != Path)
            Base = Base->GetSuperClass();
        if (!Base)
            return FString::Printf(TEXT("%s [BindComponent] %s requires %s, found %s."),
                *Asset->GetPathName(), *Name, *Path, Actual ? *Actual->GetPathName() : TEXT("no component"));
    }
    return {};
}

void UUnrealNetComponentCompiler::ProcessBlueprintCompiled(const FKismetCompilerContext& Context, const FBlueprintCompiledData&)
{
    const FString Error = CheckBindings(Context.Blueprint);
    if (!Error.IsEmpty())
        Context.MessageLog.Error(*Error);
}
