#pragma once

#include "CoreMinimal.h"
#include "EdGraph/EdGraphPin.h"

class FProperty;
struct FUnrealNetClassSpec;

namespace UnrealNetContainers
{
struct FType
{
    EPinContainerType Kind = EPinContainerType::None;
    FString Element;
    FString Value;

    bool Parse(const FString& Name);
    bool IsSupported(const FUnrealNetClassSpec& Spec, bool bFunction, int32* StructDependency = nullptr) const;
    bool MakePin(FEdGraphPinType& Out) const;
    bool Matches(const FProperty* Property) const;
};
} // namespace UnrealNetContainers
