#include "UnrealNetContainers.h"

#include "UObject/UnrealType.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetFrameGraphs.h"
#include "UnrealNetStructs.h"

namespace UnrealNetContainers
{
namespace
{
bool IsAtom(const FString& Type)
{
    return !FUnrealNetClassSpec::ReferenceName(Type, false).IsEmpty() ||
           (!Type.IsEmpty() && !Type.Contains(TEXT("<")) && !Type.Contains(TEXT(">")) && !Type.Contains(TEXT(",")));
}
} // namespace

bool FType::Parse(const FString& Name)
{
    if (!Name.EndsWith(TEXT(">")))
        return false;
    if (Name.StartsWith(TEXT("TArray<"), ESearchCase::CaseSensitive))
    {
        Kind = EPinContainerType::Array;
        Element = Name.Mid(7, Name.Len() - 8);
    }
    else if (Name.StartsWith(TEXT("TSet<"), ESearchCase::CaseSensitive))
    {
        Kind = EPinContainerType::Set;
        Element = Name.Mid(5, Name.Len() - 6);
    }
    else if (Name.StartsWith(TEXT("TMap<"), ESearchCase::CaseSensitive))
    {
        Kind = EPinContainerType::Map;
        if (!Name.Mid(5, Name.Len() - 6).Split(TEXT(","), &Element, &Value) || !IsAtom(Value))
            return false;
    }
    else
        return false;
    return IsAtom(Element);
}

bool FType::IsSupported(const FUnrealNetClassSpec& Spec, bool bFunction, int32* StructDependency) const
{
    if (StructDependency)
        *StructDependency = INDEX_NONE;
    const auto IsReference = [&](const FString& Type)
    {
        // User-defined struct assets still require the native path for custom classes.
        if (StructDependency)
            return Type == TEXT("TObjectPtr<AActor>") || Type == TEXT("TObjectPtr<UObject>");
        return Spec.IsReference(Type, bFunction);
    };
    if (Kind == EPinContainerType::Map || Kind == EPinContainerType::Set)
    {
        const bool bKey =
            Element == TEXT("int32") || Element == TEXT("FString") ||
            Spec.Enums.ContainsByPredicate([this](const auto& Enum)
                                           { return Enum.Name.Equals(Element, ESearchCase::CaseSensitive); });
        if (Kind == EPinContainerType::Set)
            return bKey || IsReference(Element);
        if (!bKey)
            return false;
    }
    else if (Kind != EPinContainerType::Array)
        return false;
    const FString& Item = Kind == EPinContainerType::Map ? Value : Element;
    if (Item == TEXT("int32") || IsReference(Item))
        return true;
    const int32 Index = Spec.Structs.IndexOfByPredicate(
        [&Item](const auto& Struct) { return Struct.Name.Equals(Item, ESearchCase::CaseSensitive); });
    if (StructDependency)
        *StructDependency = Index;
    return Index != INDEX_NONE;
}

bool FType::MakePin(FEdGraphPinType& Out) const
{
    if (!UnrealNetFrames::PinType(Element, false, Out))
        return false;
    Out.ContainerType = Kind;
    if (Kind == EPinContainerType::Map)
    {
        FEdGraphPinType Terminal;
        if (!UnrealNetFrames::PinType(Value, false, Terminal))
            return false;
        Out.PinValueType = FEdGraphTerminalType::FromPinType(Terminal);
    }
    return true;
}

bool FType::Matches(const FProperty* Property) const
{
    if (const auto* Array = CastField<FArrayProperty>(Property))
        return Kind == EPinContainerType::Array && UnrealNetStructs::MatchesProperty(Array->Inner, Element);
    if (const auto* Set = CastField<FSetProperty>(Property))
        return Kind == EPinContainerType::Set && UnrealNetStructs::MatchesProperty(Set->ElementProp, Element);
    if (const auto* Map = CastField<FMapProperty>(Property))
        return Kind == EPinContainerType::Map && UnrealNetStructs::MatchesProperty(Map->KeyProp, Element) &&
               UnrealNetStructs::MatchesProperty(Map->ValueProp, Value);
    return false;
}
} // namespace UnrealNetContainers
