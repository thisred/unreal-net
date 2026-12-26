#pragma once

#include "BlueprintCompilerExtension.h"
#include "UnrealNetComponentCompiler.generated.h"

// A C# parent can require components without declaring conflicting UPROPERTYs on the parent.
UCLASS()
class UUnrealNetComponentCompiler final : public UBlueprintCompilerExtension
{
    GENERATED_BODY()

  public:
    static void Initialize();
    static void Shutdown();
    static FString CheckBindings(const UBlueprint* Asset);

  protected:
    virtual void ProcessBlueprintCompiled(const FKismetCompilerContext& Context, const FBlueprintCompiledData& Data) override;
};
