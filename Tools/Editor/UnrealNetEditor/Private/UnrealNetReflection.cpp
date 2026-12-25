#include "UnrealNetReflection.h"

#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "OrbitBlueprintComponent.h"
#include "OrbitBlueprintObject.h"
#include "OrbitBridge.h"
#include "OrbitManagedActor.h"
#include "OrbitScenePreview.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetContainers.h"
#include "UnrealNetDefaultComponents.h"
#include "UnrealNetFunctionGraphs.h"
#include "UnrealNetDynamicActor.h"
#include "UnrealNetDynamicClass.h"
#include "UnrealNetEnums.h"
#include "UnrealNetStructs.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"
#include <charconv>

FString FUnrealNetClassSpec::ReferenceName(const FString& Type, bool bFunction)
{
    if (bFunction)
        return Type.EndsWith(TEXT("*")) ? Type.LeftChop(1) : FString();
    if (!Type.StartsWith(TEXT("TObjectPtr<"), ESearchCase::CaseSensitive) || !Type.EndsWith(TEXT(">")))
        return {};
    return Type.Mid(11, Type.Len() - 12);
}

FString FUnrealNetClassSpec::WeakTarget(const FString& Type)
{
    if (!Type.StartsWith(TEXT("TWeakObjectPtr<"), ESearchCase::CaseSensitive) || !Type.EndsWith(TEXT(">")))
        return {};
    return Type.Mid(15, Type.Len() - 16);
}

FString FUnrealNetClassSpec::ClassConstraint(const FString& Type)
{
    if (!Type.EndsWith(TEXT(">")))
        return {};
    for (const TCHAR* Prefix : {TEXT("TSubclassOf<"), TEXT("TSoftClassPtr<"), TEXT("TSoftObjectPtr<")})
    {
        if (Type.StartsWith(Prefix, ESearchCase::CaseSensitive))
        {
            const int32 Length = FCString::Strlen(Prefix);
            return Type.Mid(Length, Type.Len() - Length - 1);
        }
    }
    return {};
}

bool FUnrealNetClassSpec::IsReference(const FString& Type, bool bFunction) const
{
    const FString Name = ReferenceName(Type, bFunction);
    if (Name == TEXT("AActor") || Name == TEXT("UObject"))
        return true;
    const FString* Target = References.Find(Name);
    if (!Target)
        Target = NativeReferences.Find(Name);
    return Target && (Target->Equals(Name, ESearchCase::CaseSensitive) ||
                      Target->EndsWith(TEXT(".") + Name, ESearchCase::CaseSensitive));
}

UClass* FUnrealNetClassSpec::NativeRoot() const
{
    switch (Kind)
    {
    case EUnrealNetClassKind::ActorComponent:
        return UOrbitBlueprintComponent::StaticClass();
    case EUnrealNetClassKind::SceneComponent:
        return UOrbitBlueprintSceneComponent::StaticClass();
    case EUnrealNetClassKind::Object:
        return UOrbitBlueprintObject::StaticClass();
    default:
        if (ActorBase == EUnrealNetActorBase::CameraActor)
            return AOrbitBlueprintCameraActor::StaticClass();
        if (ActorBase == EUnrealNetActorBase::StaticMeshActor)
            return AOrbitBlueprintStaticMeshActor::StaticClass();
        if (ActorBase == EUnrealNetActorBase::Pawn)
            return AOrbitBlueprintPawn::StaticClass();
        if (ActorBase == EUnrealNetActorBase::Character)
            return AOrbitBlueprintCharacter::StaticClass();
        if (ActorBase == EUnrealNetActorBase::PlayerController)
            return AOrbitBlueprintPlayerController::StaticClass();
        return HasExplicitRoot() || HasNamedRoot() ? AOrbitBlueprintRootActor::StaticClass()
                                                   : AOrbitBlueprintActor::StaticClass();
    }
}

UClass* FUnrealNetClassSpec::ParentClass() const
{
    if (ManagedParent.IsEmpty())
        return NativeRoot();
    // A compile replaces the generated UClass while keeping its Blueprint.
    return ParentBlueprint.IsValid() ? ParentBlueprint->GeneratedClass.Get() : nullptr;
}

FUnrealNetClassSpec FUnrealNetClassSpec::Declared() const
{
    FUnrealNetClassSpec Local = *this;
    Local.Fields = DeclaredVariables();
    Local.ActorClasses.Reset();
    Local.InheritedActorClassCount = 0;
    Local.Functions.RemoveAt(0, InheritedFunctionCount);
    Local.Components.RemoveAt(0, InheritedComponentCount);
    Local.InheritedFieldCount = Local.InheritedFunctionCount = Local.InheritedComponentCount = 0;
    return Local;
}

FString FUnrealNetReflection::ManagedRoot()
{
    return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Binaries/UnrealNet/Win64/Managed"));
}

namespace
{
using FLayoutMap = TMap<FString, FUnrealNetClassSpec>;
using FClassMap = TMap<FString, TUniquePtr<FUnrealNetDynamicClass>>;
FLayoutMap NativeLayouts;
FLayoutMap ActiveLayouts;
FClassMap DynamicClasses;
// During compilation the candidate route table is used, including for forward
// references. Always dereference the Blueprint again after Kismet reinstancing.
TMap<FString, FString> ReferenceRoutes;
TMap<FString, TWeakObjectPtr<UClass>> NativeReferenceRoutes;
bool bApplyingLayouts = false;

bool ReadEditorPreview(const FJsonObject& Item, FUnrealNetClassSpec& Spec)
{
    const TSharedPtr<FJsonObject>* Data;
    FString Scale;
    FString& Name = Spec.EditorPreview;
    if (Spec.Kind != EUnrealNetClassKind::Actor || !Item.TryGetObjectField(TEXT("editorPreview"), Data) ||
        !(*Data)->HasTypedField<EJson::String>(TEXT("name")) || !(*Data)->TryGetStringField(TEXT("name"), Name) ||
        !(*Data)->HasTypedField<EJson::String>(TEXT("lightScaleProperty")) ||
        !(*Data)->TryGetStringField(TEXT("lightScaleProperty"), Scale) || Name.IsEmpty() || Name.Len() > 128 ||
        Name == TEXT("CON") || Name == TEXT("PRN") || Name == TEXT("AUX") || Name == TEXT("NUL") ||
        (Name.Len() == 4 && FChar::IsDigit(Name[3]) && (Name.StartsWith(TEXT("COM")) || Name.StartsWith(TEXT("LPT")))))
        return false;
    for (const TCHAR Ch : Name)
        if (Ch > 127 || (!FChar::IsAlnum(Ch) && Ch != TEXT('_') && Ch != TEXT('-')))
            return false;
    if (!Scale.IsEmpty())
    {
        const auto* Field = Spec.Fields.FindByPredicate([&](const auto& Member)
        {
            return Member.Kind == TEXT("float") && Member.Name.ToString().Equals(Scale, ESearchCase::CaseSensitive);
        });
        if (!Field)
            return false;
        Spec.PreviewLightScale = Field->Name;
    }
    return true;
}

void BuildEditorPreview(AActor* Actor, const FUnrealNetClassSpec& Spec)
{
    if (!IsValid(Actor) || Actor->IsTemplate() || !Actor->GetWorld() || Actor->GetWorld()->IsGameWorld() ||
        IsRunningCommandlet() || !Actor->GetRootComponent())
        return;
    if (Spec.EditorPreview.IsEmpty())
    {
        UOrbitScenePreview::ClearScenePreview(Actor);
        return;
    }
    float Scale = 1.f;
    if (!Spec.PreviewLightScale.IsNone())
    {
        const auto* Property = FindFProperty<FFloatProperty>(Actor->GetClass(), Spec.PreviewLightScale);
        if (!Property)
            return;
        Scale = Property->GetPropertyValue_InContainer(Actor);
    }
    UOrbitScenePreview::BuildScenePreview(Actor, Spec.EditorPreview, Scale);
}

void ConstructEditorPreview(AActor* Actor, const FString& ManagedName)
{
    // Kismet may reconstruct actors before their fields have been migrated. Only use
    // committed definitions and the corresponding, already activated preview files.
    if (!bApplyingLayouts)
        if (const auto* Spec = ActiveLayouts.Find(ManagedName); Spec && !Spec->EditorPreview.IsEmpty())
            BuildEditorPreview(Actor, *Spec);
}

void RefreshEditorPreviews(const TSet<FString>& Removed)
{
    if (IsRunningCommandlet() || !GEditor || GEditor->IsPlaySessionInProgress())
        return;
    // A change to a factory body need not change the class schema. Refresh the live
    // instances without rerunning construction scripts or touching designer components.
    for (const auto& Pair : ActiveLayouts)
    {
        const auto& Spec = Pair.Value;
        if (Spec.EditorPreview.IsEmpty() && !Removed.Contains(Pair.Key))
            continue;
        const auto* Parent = ActiveLayouts.Find(Spec.ManagedParent);
        if (Parent && (!Parent->EditorPreview.IsEmpty() ||
                       (Spec.EditorPreview.IsEmpty() && Removed.Contains(Spec.ManagedParent))))
            continue; // The parent enumerates its whole inherited preview hierarchy.
        UClass* Class = FUnrealNetReflection::Find(Pair.Key);
        if (!Class && NativeLayouts.Contains(Pair.Key))
            Class = FindObject<UClass>(nullptr, *(TEXT("/Script/OrbitBridge.") + Spec.NativeName.RightChop(1)));
        if (!Class || !Class->IsChildOf<AActor>())
            continue;
        TArray<UObject*> Instances;
        GetObjectsOfClass(Class, Instances, true, RF_ClassDefaultObject | RF_ArchetypeObject);
        for (UObject* Instance : Instances)
            BuildEditorPreview(CastChecked<AActor>(Instance), Spec);
    }
}

// The generated game mode supplies native defaults. Only replace defaults owned by
// the editor layout, so a class that still requires UHT keeps its native selection.
void SelectPlayers(FString& Pawn, FString& Controller)
{
    if (NativeLayouts.Contains(Pawn))
        Pawn.Reset();
    if (NativeLayouts.Contains(Controller))
        Controller.Reset();
    for (const auto& Pair : ActiveLayouts)
    {
        if (Pair.Value.bDefaultPlayer)
        {
            FString& Target = Pair.Value.ActorBase == EUnrealNetActorBase::PlayerController ? Controller : Pawn;
            Target = Pair.Key;
        }
    }
}

void IndexReferences(const FLayoutMap& Layouts, bool bKeepPrevious = false)
{
    ReferenceRoutes.Reset();
    // Capturing the old layout may still need a native class no longer used by the candidate.
    if (!bKeepPrevious)
        NativeReferenceRoutes.Reset();
    for (const auto& Pair : Layouts)
    {
        ReferenceRoutes.Add(Pair.Value.NativeName, Pair.Key);
        for (const auto& Reference : Pair.Value.NativeReferences)
            if (!NativeReferenceRoutes.Contains(Reference.Key))
                NativeReferenceRoutes.Add(Reference.Key, FOrbitBridge::FindNativeReferenceClass(Reference.Value));
    }
}

bool ReadEnums(const FJsonObject& Actor, FUnrealNetClassSpec& Spec)
{
    if (!Actor.HasField(TEXT("enums")))
        return true;
    const TArray<TSharedPtr<FJsonValue>>* Enums = nullptr;
    if (!Actor.TryGetArrayField(TEXT("enums"), Enums))
        return false;
    TSet<FName> Names;
    for (const auto& Item : *Enums)
    {
        const TSharedPtr<FJsonObject>* Object = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
        auto& Enum = Spec.Enums.AddDefaulted_GetRef();
        if (!Item->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("name"), Enum.Name) ||
            Enum.Name.Len() >= NAME_SIZE - 128 || Names.Contains(FName(*Enum.Name)) ||
            !(*Object)->TryGetArrayField(TEXT("entries"), Entries) || Entries->IsEmpty() || Entries->Num() > MAX_uint8)
            return false;
        Names.Add(FName(*Enum.Name));
        for (const auto& Entry : *Entries)
        {
            FString Name;
            double Value;
            if (!Entry->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("name"), Name) ||
                Enum.Name.Len() + Name.Len() >= NAME_SIZE - 128 ||
                !(*Object)->HasTypedField<EJson::Number>(TEXT("value")) ||
                !(*Object)->TryGetNumberField(TEXT("value"), Value) || !FMath::IsFinite(Value) ||
                Value < 0 || Value >= MAX_uint8 || Value != static_cast<uint8>(Value))
                return false;
            Enum.Entries.Emplace(Name, static_cast<uint8>(Value));
        }
    }
    return true;
}

bool ReadStructs(const FJsonObject& Actor, FUnrealNetClassSpec& Spec)
{
    if (!Actor.HasField(TEXT("structs")))
        return true;
    const TArray<TSharedPtr<FJsonValue>>* Structs = nullptr;
    if (!Actor.TryGetArrayField(TEXT("structs"), Structs))
        return false;
    TSet<FName> Names;
    for (const auto& Value : *Structs)
    {
        const TSharedPtr<FJsonObject>* Object = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Fields = nullptr;
        auto& Struct = Spec.Structs.AddDefaulted_GetRef();
        if (!Value->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("name"), Struct.Name) ||
            Struct.Name.Len() >= NAME_SIZE - 128 || Struct.Name == TEXT("FVector") || Struct.Name == TEXT("FString") ||
            Names.Contains(FName(*Struct.Name)) || !(*Object)->TryGetArrayField(TEXT("fields"), Fields) ||
            Fields->IsEmpty())
            return false;
        Names.Add(FName(*Struct.Name));
        if ((*Object)->HasField(TEXT("displayName")))
        {
            if (!(*Object)->TryGetStringField(TEXT("displayName"), Struct.DisplayName) ||
                Struct.DisplayName.Len() < 2 || Struct.DisplayName.Len() >= NAME_SIZE - 128 ||
                Struct.DisplayName[0] != 'F' || Names.Contains(FName(*Struct.DisplayName)))
                return false;
            Names.Add(FName(*Struct.DisplayName));
        }
        for (const auto& Field : *Fields)
        {
            FString Name, Type;
            if (!Field->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("name"), Name) ||
                Name.Len() >= NAME_SIZE - 128 || !(*Object)->TryGetStringField(TEXT("type"), Type))
                return false;
            if ((*Object)->HasField(TEXT("formerName")))
            {
                FString Former;
                if (!(*Object)->TryGetStringField(TEXT("formerName"), Former) ||
                    Former.IsEmpty() || Former.Len() >= NAME_SIZE - 128)
                    return false;
                Struct.FormerNames.Add(Name, Former);
            }
            Struct.Fields.Emplace(Name, Type);
        }
    }
    return true;
}

bool ReadReferences(const FJsonObject& Item, FUnrealNetClassSpec& Spec, bool bNative)
{
    const TCHAR* Key = bNative ? TEXT("nativeReferences") : TEXT("references");
    if (!Item.HasField(Key))
        return true;
    TArray<FString> Targets;
    if (!Item.TryGetStringArrayField(Key, Targets) || Targets.IsEmpty())
        return false;
    for (const FString& Managed : Targets)
    {
        int32 Dot = INDEX_NONE;
        Managed.FindLastChar('.', Dot);
        const FString Native = Managed.Mid(Dot + 1);
        if (Native.Len() < 2 || Native.Len() >= NAME_SIZE - 64 || (Native[0] != 'A' && Native[0] != 'U') ||
            Spec.References.Contains(Native) || Spec.NativeReferences.Contains(Native) ||
            Native == TEXT("AActor") || Native == TEXT("UObject"))
            return false;
        (bNative ? Spec.NativeReferences : Spec.References).Add(Native, Managed);
    }
    return true;
}

UClass* EngineClassConstraint(const FString& Name, const FString& Type)
{
    if (Name == TEXT("UObject"))
        return UObject::StaticClass();
    if (Name == TEXT("AActor"))
        return AActor::StaticClass();
    if (Name == TEXT("APawn"))
        return APawn::StaticClass();
    if (Name == TEXT("ACharacter"))
        return ACharacter::StaticClass();
    if (Name == TEXT("APlayerController"))
        return APlayerController::StaticClass();
    if (Name == TEXT("UActorComponent"))
        return UActorComponent::StaticClass();
    if (Name == TEXT("USceneComponent"))
        return USceneComponent::StaticClass();
    return Type.StartsWith(TEXT("TSoft")) ? FOrbitBridge::FindAssetReferenceClass(Name) : nullptr;
}

bool IsManagedType(const FString& Type, const FUnrealNetClassSpec& Spec, bool bFunction)
{
    if (const FString Base = FUnrealNetClassSpec::ClassConstraint(Type); !Base.IsEmpty())
        return EngineClassConstraint(Base, Type) || Spec.IsReference(Base + TEXT("*"), true);
    UnrealNetContainers::FType Container;
    if (Container.Parse(Type))
        return Container.IsSupported(Spec, bFunction);
    return Type == TEXT("FName") || Type == TEXT("FText") || Spec.IsReference(Type, bFunction) ||
           UnrealNetStructs::BuiltinType(Type) ||
           Spec.Structs.ContainsByPredicate([&Type](const auto& Struct)
                                            { return Struct.Name.Equals(Type, ESearchCase::CaseSensitive); }) ||
           Spec.Enums.ContainsByPredicate([&Type](const auto& Enum)
                                          { return Enum.Name.Equals(Type, ESearchCase::CaseSensitive); });
}

UClass* WeakEngineTarget(const FString& Name)
{
    if (Name == TEXT("UActorComponent"))
        return UActorComponent::StaticClass();
    if (Name == TEXT("USceneComponent"))
        return USceneComponent::StaticClass();
    return nullptr;
}

bool IsPropertyType(const FUnrealNetFieldSpec& Field, const FUnrealNetClassSpec& Spec)
{
    const FString& Type = Field.Kind;
    // Weak references are Blueprint member variables only. Do not admit them into struct or function signatures.
    if (const FString Target = FUnrealNetClassSpec::WeakTarget(Type); !Target.IsEmpty())
        return Field.bLive && Field.DefaultValue.IsEmpty() &&
               (WeakEngineTarget(Target) || Spec.IsReference(Target + TEXT("*"), true));
    if (Type == TEXT("int32") || Type == TEXT("bool") || Type == TEXT("float"))
        return true;
    return Field.bLive && (Type == TEXT("FString") || Type == TEXT("FVector") || IsManagedType(Type, Spec, false));
}

bool NetworkType(const FString& Type, const FUnrealNetClassSpec& Spec, bool bFunction)
{
    if (Type == TEXT("int32") || Type == TEXT("bool") || Type == TEXT("float") || Type == TEXT("FString") ||
        Type == TEXT("FVector") || Type == TEXT("TArray<int32>"))
        return true;
    return Spec.Enums.ContainsByPredicate([&](const auto& Enum)
               { return Enum.Name.Equals(Type, ESearchCase::CaseSensitive); }) ||
           (Spec.IsReference(Type, bFunction) &&
            FUnrealNetClassSpec::ReferenceName(Type, bFunction).StartsWith(TEXT("A"), ESearchCase::CaseSensitive));
}

bool OptionalNetworkFlag(const FJsonObject& Data, FStringView Key, bool& Flag)
{
    return !Data.HasField(Key) ||
           (Data.HasTypedField<EJson::Boolean>(Key) && Data.TryGetBoolField(Key, Flag) && Flag);
}

bool ReadReplication(const FJsonObject& Data, const FUnrealNetClassSpec& Spec, FUnrealNetFieldSpec& Field)
{
    if (!OptionalNetworkFlag(Data, TEXT("replicated"), Field.bReplicated) ||
        !OptionalNetworkFlag(Data, TEXT("blueprintReadOnly"), Field.bBlueprintReadOnly))
        return false;
    if (Data.HasField(TEXT("condition")))
    {
        int32 Value;
        if (!Field.bReplicated || !Data.TryGetNumberField(TEXT("condition"), Value) ||
            Value <= COND_None || Value > COND_Never || Value == COND_Custom || Value == COND_Dynamic)
            return false;
        Field.Condition = static_cast<ELifetimeCondition>(Value);
    }
    if (!Field.bReplicated)
        return !Field.bBlueprintReadOnly && !Data.HasField(TEXT("replicatedUsing"));
    if (Spec.Kind != EUnrealNetClassKind::Actor || !Field.bLive || !NetworkType(Field.Kind, Spec, false))
        return false;
    if (Data.HasField(TEXT("replicatedUsing")))
    {
        FString Method;
        if (!Data.HasTypedField<EJson::String>(TEXT("replicatedUsing")) ||
            !Data.TryGetStringField(TEXT("replicatedUsing"), Method) || Method.Len() >= NAME_SIZE)
            return false;
        Field.RepNotify = FName(*Method);
        if (Field.RepNotify.IsNone())
            return false;
    }
    return true;
}

bool ReadPropertyMetadata(const FJsonObject& Data, FUnrealNetFieldSpec& Field)
{
    const auto Text = [&Data](FStringView Key, FString& Value)
    {
        if (!Data.HasField(Key))
            return true;
        if (!Data.HasTypedField<EJson::String>(Key) || !Data.TryGetStringField(Key, Value) ||
            Value.IsEmpty() || Value.Len() > NAME_SIZE || Value.TrimStartAndEnd().Len() != Value.Len())
            return false;
        for (TCHAR Ch : Value)
            if (Ch < 32 || Ch == '"' || Ch == '\\' || (Ch >= 127 && Ch < 160) || Ch == 0x2028 || Ch == 0x2029)
                return false;
        return true;
    };
    if (!Text(TEXT("category"), Field.Category) || !Text(TEXT("editCondition"), Field.EditCondition) ||
        !Text(TEXT("toolTip"), Field.ToolTip) || !Text(TEXT("clampMin"), Field.ClampMin) ||
        !Text(TEXT("clampMax"), Field.ClampMax) || Field.Category.Len() >= 960 || Field.ToolTip.Len() >= 960)
        return false;
    if (Field.Category.Contains(TEXT("|")))
    {
        TArray<FString> Segments;
        Field.Category.ParseIntoArray(Segments, TEXT("|"), false);
        for (const auto& Segment : Segments)
            if (Segment.IsEmpty() || Segment.TrimStartAndEnd().Len() != Segment.Len())
                return false;
    }
    if (Data.HasField(TEXT("visibleInstanceOnly")))
    {
        if (!Data.HasTypedField<EJson::Boolean>(TEXT("visibleInstanceOnly")) ||
            !Data.TryGetBoolField(TEXT("visibleInstanceOnly"), Field.bVisibleInstanceOnly) ||
            !Field.bVisibleInstanceOnly || !Field.bLive || !Field.EditCondition.IsEmpty() ||
            !Field.ClampMin.IsEmpty() || !Field.ClampMax.IsEmpty())
            return false;
    }
    if (Field.ClampMin.IsEmpty() && Field.ClampMax.IsEmpty())
        return true;
    const auto Limit = [&Field](const FString& Value, double& Number)
    {
        if (Value.IsEmpty())
            return true;
        const auto Chars = StringCast<ANSICHAR>(*Value);
        const auto* End = Chars.Get() + Chars.Length();
        const auto Result = std::from_chars(Chars.Get(), End, Number);
        if (Result.ec != std::errc{} || Result.ptr != End || !FMath::IsFinite(static_cast<float>(Number)))
            return false;
        return Field.Kind == TEXT("float") ||
               (Field.Kind == TEXT("int32") && Number >= MIN_int32 && Number <= MAX_int32 &&
                Number == static_cast<int32>(Number));
    };
    double Min = 0, Max = 0;
    return Limit(Field.ClampMin, Min) && Limit(Field.ClampMax, Max) &&
           (Field.ClampMin.IsEmpty() || Field.ClampMax.IsEmpty() || Min <= Max);
}

bool IsFrameType(const FString& Type, const FUnrealNetClassSpec& Spec)
{
    return Type == TEXT("int32") || Type == TEXT("float") || Type == TEXT("bool") || Type == TEXT("FString") ||
           Type == TEXT("FVector") || IsManagedType(Type, Spec, true);
}

bool ReadSignature(const FJsonObject& Method, FUnrealNetFunctionSpec& Entry, const FUnrealNetClassSpec& Spec)
{
    TSet<FName> Reserved = {NAME_None,    TEXT("ReturnValue"), TEXT("Self"),
                            TEXT("Then"), TEXT("Execute"),     TEXT("OutputDelegate")};
    if (!Method.HasField(TEXT("result")) && !Method.HasField(TEXT("parameters")))
    {
        FString Argument;
        if (!Method.TryGetStringField(TEXT("argument"), Argument) || Argument.Len() >= NAME_SIZE ||
            !Method.TryGetBoolField(TEXT("returnsInt"), Entry.bReturnsInt))
            return false;
        Entry.Argument = FName(*Argument);
        return Entry.Kind != TEXT("Delegate") && (Argument.IsEmpty() || !Reserved.Contains(Entry.Argument));
    }
    const TArray<TSharedPtr<FJsonValue>>* Parameters = nullptr;
    if (Method.HasField(TEXT("argument")) || Method.HasField(TEXT("returnsInt")) ||
        !Method.TryGetStringField(TEXT("result"), Entry.Result) ||
        (Entry.Result != TEXT("void") && !IsFrameType(Entry.Result, Spec)) ||
        !Method.TryGetArrayField(TEXT("parameters"), Parameters) || Parameters->Num() > 16)
        return false;
    const bool bDelegate = Entry.Kind == TEXT("Delegate");
    if (bDelegate && (Entry.Result != TEXT("void") || Parameters->Num() > 8))
        return false;
    for (const auto& Value : *Parameters)
    {
        const TSharedPtr<FJsonObject>* Param = nullptr;
        FString Name;
        auto& Pin = Entry.Parameters.AddDefaulted_GetRef();
        if (!Value->TryGetObject(Param) || !(*Param)->TryGetStringField(TEXT("name"), Name) ||
            Name.Len() >= NAME_SIZE || !(*Param)->TryGetStringField(TEXT("type"), Pin.Type) ||
            !IsFrameType(Pin.Type, Spec) || !(*Param)->TryGetStringField(TEXT("direction"), Pin.Direction) ||
            (Pin.Direction != TEXT("in") &&
             (bDelegate || (Pin.Direction != TEXT("ref") && Pin.Direction != TEXT("out")))))
            return false;
        Pin.Name = FName(*Name);
        if (Reserved.Contains(Pin.Name))
            return false;
        Reserved.Add(Pin.Name);
    }
    return true;
}

bool ReadFunctionKind(const FJsonObject& Method, const FUnrealNetClassSpec& Spec, FUnrealNetFunctionSpec& Entry)
{
    if (Entry.NetFlags() == FUNC_None)
        return !Method.HasField(TEXT("reliable")) &&
               (Entry.Kind == TEXT("Callable") || Entry.Kind == TEXT("Delegate") ||
                Entry.Kind == TEXT("BlueprintNativeEvent") || Entry.Kind == TEXT("BlueprintImplementableEvent"));
    if (Spec.Kind != EUnrealNetClassKind::Actor || Entry.bReturnsInt ||
        (!Entry.Result.IsEmpty() && Entry.Result != TEXT("void")) ||
        !OptionalNetworkFlag(Method, TEXT("reliable"), Entry.bReliable))
        return false;
    for (const auto& Pin : Entry.Parameters)
        if (Pin.Direction != TEXT("in") || !NetworkType(Pin.Type, Spec, true))
            return false;
    return true;
}

bool ReadFunctions(const FJsonObject& Actor, FUnrealNetClassSpec& Spec, TSet<FName>& Names, FString& Error)
{
    if (!Actor.HasField(TEXT("functions")))
        return true;
    const TArray<TSharedPtr<FJsonValue>>* Functions = nullptr;
    if (!Actor.TryGetArrayField(TEXT("functions"), Functions))
    {
        Error = TEXT("Invalid C# function list on ") + Spec.ManagedName;
        return false;
    }
    for (const auto& Value : *Functions)
    {
        const auto& Method = Value->AsObject();
        FUnrealNetFunctionSpec Entry;
        FString Name;
        if (!Method.IsValid() || !Method->TryGetStringField(TEXT("name"), Name) || Name.Len() >= NAME_SIZE ||
            !Method->TryGetStringField(TEXT("kind"), Entry.Kind) || !ReadSignature(*Method, Entry, Spec) ||
            !ReadFunctionKind(*Method, Spec, Entry))
        {
            Error = TEXT("Unsupported C# function or pin on ") + Spec.ManagedName + TEXT(".") + Name;
            return false;
        }
        Entry.Name = FName(*Name);
        if (Entry.Name.IsNone() || Entry.Name == TEXT("ExecuteUbergraph") || Names.Contains(Entry.Name) ||
            Spec.NativeRoot()->FindPropertyByName(Entry.Name) ||
            Spec.NativeRoot()->FindFunctionByName(Entry.Name))
        {
            Error = FString::Printf(TEXT("Conflicting K2 function: %s.%s"), *Spec.ManagedName, *Name);
            return false;
        }
        Names.Add(Entry.Name);
        Spec.Functions.Add(MoveTemp(Entry));
    }
    return true;
}

bool ReadInterfaces(const FJsonObject& Item, FUnrealNetClassSpec& Spec)
{
    if (!Item.HasField(TEXT("interfaces")))
        return true;
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (!Item.TryGetArrayField(TEXT("interfaces"), Rows))
        return false;
    TSet<FString> Names;
    for (const auto& Row : *Rows)
    {
        const auto& Data = Row->AsObject();
        FUnrealNetInterfaceSpec Contract;
        TArray<FString> Methods;
        if (!Data.IsValid() || !Data->TryGetStringField(TEXT("name"), Contract.Name) ||
            Contract.Name.IsEmpty() || Contract.Name.Len() >= NAME_SIZE - 64 || Names.Contains(Contract.Name) ||
            !Data->TryGetStringField(TEXT("schema"), Contract.Schema) || Contract.Schema.Len() != 16 ||
            !Data->TryGetStringArrayField(TEXT("methods"), Methods) || Methods.IsEmpty())
            return false;
        Names.Add(Contract.Name);
        for (const FString& Method : Methods)
        {
            if (Method.IsEmpty() || Method.Len() >= NAME_SIZE)
                return false;
            const FName Name(*Method);
            if (Contract.Methods.Contains(Name) || !Spec.Functions.ContainsByPredicate([Name](const auto& Fn)
                { return Fn.Name == Name && Fn.Kind == TEXT("Callable"); }))
                return false;
            Contract.Methods.Add(Name);
        }
        Spec.Interfaces.Add(MoveTemp(Contract));
    }
    return true;
}

bool ReadClassGroup(const FJsonObject& Data, const FString& Group, TSet<FName>& Names,
                    FLayoutMap& Layouts, FString& Error)
{
    const bool bActor = Group == TEXT("actors");
    if (!bActor && !Data.HasField(Group))
        return true;
    const TArray<TSharedPtr<FJsonValue>>* Classes = nullptr;
    if (!Data.TryGetArrayField(Group, Classes))
    {
        Error = TEXT("Invalid C# class list: ") + Group;
        return false;
    }
    for (const auto& Entry : *Classes)
    {
        const TSharedPtr<FJsonObject>& Item = Entry->AsObject();
        FUnrealNetClassSpec Spec;
        FString Hash;
        const TArray<TSharedPtr<FJsonValue>>* Fields = nullptr;
        if (!Item.IsValid() || !Item->TryGetStringField(TEXT("nativeName"), Spec.NativeName) ||
            !Item->TryGetStringField(TEXT("managedName"), Spec.ManagedName) || Spec.ManagedName.IsEmpty() ||
            (Item->HasField(TEXT("parent")) && (!Item->TryGetStringField(TEXT("parent"), Spec.ManagedParent) ||
                                                Spec.ManagedParent.IsEmpty())) ||
            (Item->HasField(TEXT("abstract")) && !Item->TryGetBoolField(TEXT("abstract"), Spec.bAbstract)) ||
            !Item->TryGetStringField(TEXT("schema"), Hash) || Hash.Len() != 16 ||
            !Item->TryGetArrayField(TEXT("fields"), Fields) || Spec.NativeName.Len() < 2 ||
            Spec.NativeName.Len() >= NAME_SIZE - 64 || Spec.NativeName[0] != (bActor ? 'A' : 'U') ||
            Names.Contains(FName(*Spec.NativeName.RightChop(1))) || Layouts.Contains(Spec.ManagedName))
        {
            Error = TEXT("Invalid or duplicate C# class description.");
            return false;
        }
        if (!bActor || Item->HasField(TEXT("kind")))
        {
            FString Kind;
            Item->TryGetStringField(TEXT("kind"), Kind);
            if (Group == TEXT("objects") && Kind == TEXT("Object"))
                Spec.Kind = EUnrealNetClassKind::Object;
            else if (Group == TEXT("components") && Kind == TEXT("ActorComponent"))
                Spec.Kind = EUnrealNetClassKind::ActorComponent;
            else if (Group == TEXT("components") && Kind == TEXT("SceneComponent"))
                Spec.Kind = EUnrealNetClassKind::SceneComponent;
            else
            {
                Error = TEXT("Invalid C# class kind on ") + Spec.ManagedName;
                return false;
            }
        }
        if (Item->HasField(TEXT("managedDamage")) &&
            (!bActor || !Item->TryGetBoolField(TEXT("managedDamage"), Spec.bManagedDamage) || !Spec.bManagedDamage))
        {
            Error = TEXT("Invalid managed damage declaration on ") + Spec.ManagedName;
            return false;
        }
        if (Item->HasField(TEXT("actorBase")) || Item->HasField(TEXT("defaultPlayer")))
        {
            FString Base;
            if (!bActor || !Item->TryGetStringField(TEXT("actorBase"), Base) ||
                (Item->HasField(TEXT("defaultPlayer")) &&
                 (!Item->TryGetBoolField(TEXT("defaultPlayer"), Spec.bDefaultPlayer) ||
                  !Spec.bDefaultPlayer || Spec.bAbstract)))
            {
                Error = TEXT("Invalid player declaration on ") + Spec.ManagedName;
                return false;
            }
            if (Base == TEXT("CameraActor") && !Spec.bDefaultPlayer)
                Spec.ActorBase = EUnrealNetActorBase::CameraActor;
            else if (Base == TEXT("StaticMeshActor") && !Spec.bDefaultPlayer)
                Spec.ActorBase = EUnrealNetActorBase::StaticMeshActor;
            else if (Base == TEXT("Pawn"))
                Spec.ActorBase = EUnrealNetActorBase::Pawn;
            else if (Base == TEXT("Character"))
                Spec.ActorBase = EUnrealNetActorBase::Character;
            else if (Base == TEXT("PlayerController"))
                Spec.ActorBase = EUnrealNetActorBase::PlayerController;
            else
            {
                Error = TEXT("Unknown C# Actor base on ") + Spec.ManagedName;
                return false;
            }
        }
        Names.Add(FName(*Spec.NativeName.RightChop(1)));
        Spec.Schema = FCString::Strtoui64(*Hash, nullptr, 16);
        if (!ReadReferences(*Item, Spec, false) || !ReadReferences(*Item, Spec, true))
        {
            Error = TEXT("Invalid C# class references on ") + Spec.ManagedName;
            return false;
        }
        if (!ReadEnums(*Item, Spec) || !ReadStructs(*Item, Spec))
        {
            Error = TEXT("Invalid C# enum or struct list on ") + Spec.ManagedName;
            return false;
        }
        if (!UnrealNetStructs::Validate(Spec, Error))
            return false;
        TSet<FName> FieldNames;
        if (!UnrealNetDefaults::Read(*Item, Spec, FieldNames, Error))
            return false;
        for (const auto& Value : *Fields)
        {
            const TSharedPtr<FJsonObject>& Field = Value->AsObject();
            FUnrealNetFieldSpec Member;
            FString Name;
            if (!Field.IsValid() || !Field->TryGetStringField(TEXT("name"), Name) || Name.Len() >= NAME_SIZE ||
                !Field->TryGetStringField(TEXT("kind"), Member.Kind) ||
                !Field->TryGetStringField(TEXT("defaultValue"), Member.DefaultValue) ||
                !Field->TryGetBoolField(TEXT("live"), Member.bLive) || !IsPropertyType(Member, Spec))
            {
                Error = TEXT("Unsupported field on ") + Spec.ManagedName;
                return false;
            }
            Member.Name = FName(*Name);
            if (Field->HasField(TEXT("formerName")))
            {
                FString Former;
                if (!Field->TryGetStringField(TEXT("formerName"), Former) || Former.Len() >= NAME_SIZE ||
                    FName(*Former).IsNone() || FieldNames.Contains(FName(*Former)) ||
                    Spec.NativeRoot()->FindPropertyByName(FName(*Former)) ||
                    Spec.NativeRoot()->FindFunctionByName(FName(*Former)))
                {
                    Error = TEXT("Invalid or ambiguous former property on ") + Spec.ManagedName + TEXT(".") + Name;
                    return false;
                }
                Member.FormerName = FName(*Former);
                FieldNames.Add(Member.FormerName);
            }
            if (!ReadPropertyMetadata(*Field, Member) || !ReadReplication(*Field, Spec, Member))
            {
                Error = TEXT("Invalid C# property metadata: ") + Spec.ManagedName + TEXT(".") + Name;
                return false;
            }
            if (Member.Name.IsNone() || FieldNames.Contains(Member.Name) ||
                Spec.NativeRoot()->FindPropertyByName(Member.Name) ||
                Spec.NativeRoot()->FindFunctionByName(Member.Name))
            {
                Error = FString::Printf(TEXT("Conflicting field %s.%s"), *Spec.ManagedName, *Name);
                return false;
            }
            FieldNames.Add(Member.Name);
            Spec.Fields.Add(MoveTemp(Member));
        }
        // Conditions name a reflected bool in the flattened layout, which may be declared later.
        TMap<FName, FName> Conditions;
        for (const auto& Member : Spec.Fields)
        {
            if (Member.EditCondition.IsEmpty())
                continue;
            const FString Target = Member.EditCondition.StartsWith(TEXT("!")) ? Member.EditCondition.Mid(1)
                                                                               : Member.EditCondition;
            const auto* Control = Spec.Fields.FindByPredicate([&Target](const FUnrealNetFieldSpec& Other) {
                return Other.Kind == TEXT("bool") && Other.Name.ToString().Equals(Target, ESearchCase::CaseSensitive);
            });
            if (!Control)
            {
                Error = TEXT("Invalid EditCondition on ") + Spec.ManagedName + TEXT(".") + Member.Name.ToString();
                return false;
            }
            Conditions.Add(Member.Name, Control->Name);
            for (FName Check = Control->Name; !Check.IsNone(); Check = Conditions.FindRef(Check))
            {
                if (Check == Member.Name)
                {
                    Error = TEXT("EditCondition cycle on ") + Spec.ManagedName + TEXT(".") + Member.Name.ToString();
                    return false;
                }
            }
        }
        if (Item->HasField(TEXT("editorPreview")) && !ReadEditorPreview(*Item, Spec))
        {
            Error = TEXT("Invalid C# editor preview or light scale property on ") + Spec.ManagedName;
            return false;
        }
        if (Item->HasField(TEXT("actorClasses")))
        {
            const TArray<TSharedPtr<FJsonValue>>* Choices = nullptr;
            if (Spec.Kind != EUnrealNetClassKind::Actor || !Item->TryGetArrayField(TEXT("actorClasses"), Choices) ||
                Choices->IsEmpty())
            {
                Error = TEXT("Invalid C# actor class selectors on ") + Spec.ManagedName;
                return false;
            }
            for (const auto& Row : *Choices)
            {
                const TSharedPtr<FJsonObject>* Choice = nullptr;
                FString Name, Constraint;
                if (!Row->TryGetObject(Choice) || !(*Choice)->HasTypedField<EJson::String>(TEXT("name")) ||
                    !(*Choice)->TryGetStringField(TEXT("name"), Name) || Name.Len() >= NAME_SIZE || FName(*Name).IsNone() ||
                    !(*Choice)->HasTypedField<EJson::String>(TEXT("baseType")) ||
                    !(*Choice)->TryGetStringField(TEXT("baseType"), Constraint) || Constraint.Len() >= NAME_SIZE ||
                    FieldNames.Contains(FName(*Name)) || Spec.NativeRoot()->FindPropertyByName(FName(*Name)) ||
                    Spec.NativeRoot()->FindFunctionByName(FName(*Name)))
                {
                    Error = TEXT("Invalid C# actor class selector on ") + Spec.ManagedName + TEXT(".") + Name;
                    return false;
                }
                FieldNames.Add(FName(*Name));
                Spec.ActorClasses.Add({FName(*Name), MoveTemp(Constraint)});
            }
        }
        if (!ReadFunctions(*Item, Spec, FieldNames, Error))
            return false;
        if (!ReadInterfaces(*Item, Spec))
        {
            Error = TEXT("Invalid managed interface description on ") + Spec.ManagedName;
            return false;
        }
        FString ClassJson;
        FJsonSerializer::Serialize(Item.ToSharedRef(), TJsonWriterFactory<>::Create(&ClassJson));
        Spec.Description = (bActor ? FString(TEXT("{\"actors\":[")) :
                            TEXT("{\"actors\":[],\"") + Group + TEXT("\":[")) + ClassJson + TEXT("]}");
        const FString Key = Spec.ManagedName;
        Layouts.Add(Key, MoveTemp(Spec));
    }
    return true;
}

template <typename T>
bool HasPrefix(const TArray<T>& Members, const TArray<T>& Base)
{
    if (Members.Num() < Base.Num())
        return false;
    for (int32 Index = 0; Index < Base.Num(); ++Index)
        if (Members[Index] != Base[Index])
            return false;
    return true;
}

bool ValidateRepNotifies(const FUnrealNetClassSpec& Spec, FString& Error)
{
    // The inherited prefix was validated when its declaring class was linked.
    for (const auto& Field : MakeArrayView(Spec.Fields).RightChop(Spec.InheritedFieldCount))
    {
        if (Field.RepNotify.IsNone())
            continue;
        const int32 Index = Spec.Functions.IndexOfByPredicate([&](const FUnrealNetFunctionSpec& Method)
        {
            return Method.Name.IsEqual(Field.RepNotify, ENameCase::CaseSensitive) && Method.Kind == TEXT("Callable") &&
                   !Method.bReturnsInt && Method.Argument.IsNone() && Method.Result.IsEmpty();
        });
        if (Index < Spec.InheritedFunctionCount)
        {
            Error = TEXT("Expected a parameterless void RepNotify on the declaring C# Actor: ") +
                    Spec.ManagedName + TEXT(".") + Field.RepNotify.ToString();
            return false;
        }
    }
    return true;
}

bool LinkLayout(FUnrealNetClassSpec& Spec, const FLayoutMap& Parents, FString& Error)
{
    if (Spec.ManagedParent.IsEmpty())
        return ValidateRepNotifies(Spec, Error);
    const auto* Parent = Parents.Find(Spec.ManagedParent);
    if (!Parent || Parent->Kind != Spec.Kind || Parent->ActorBase != Spec.ActorBase ||
        !HasPrefix(Spec.Fields, Parent->Fields) ||
        !HasPrefix(Spec.ActorClasses, Parent->ActorClasses) ||
        (!Parent->EditorPreview.IsEmpty() &&
         (!Spec.EditorPreview.Equals(Parent->EditorPreview, ESearchCase::CaseSensitive) ||
          Spec.PreviewLightScale != Parent->PreviewLightScale)) ||
        !HasPrefix(Spec.Functions, Parent->Functions) || !HasPrefix(Spec.Components, Parent->Components) ||
        Spec.HasExplicitRoot() != Parent->HasExplicitRoot() || !UnrealNetDefaults::Inherits(Spec, *Parent))
    {
        Error = TEXT("Mismatched C# class or inherited slots: ") + Spec.ManagedName + TEXT(" -> ") + Spec.ManagedParent;
        return false;
    }
    Spec.InheritedFieldCount = Parent->Fields.Num();
    Spec.InheritedActorClassCount = Parent->ActorClasses.Num();
    Spec.InheritedFunctionCount = Parent->Functions.Num();
    Spec.InheritedComponentCount = Parent->Components.Num();
    return ValidateRepNotifies(Spec, Error);
}

bool ValidateTargets(const FUnrealNetClassSpec& Spec, const FLayoutMap& Layouts, const TSet<FName>& DynamicNames,
                     FString& Error, bool bSaved = false)
{
    for (const auto& Reference : Spec.NativeReferences)
    {
        // A prepared editor may also contain UHT shells for dynamically described classes.
        // Neither their CLR identities nor their unprefixed UE names may use the native route.
        UClass* Class = FOrbitBridge::FindNativeReferenceClass(Reference.Value);
        const FString Name = Reference.Key.RightChop(1);
        if (!IsValid(Class) || !Class->HasAnyClassFlags(CLASS_Native) ||
            Class->HasAnyClassFlags(CLASS_Deprecated | CLASS_NewerVersionExists) ||
            !Class->GetName().Equals(Name, ESearchCase::CaseSensitive) ||
            Class->IsChildOf<AActor>() != (Reference.Key[0] == 'A') ||
            Layouts.Contains(Reference.Value) || NativeLayouts.Contains(Reference.Value) ||
            DynamicNames.Contains(FName(*Name)))
        {
            Error = TEXT("Missing or mismatched native C# reference: ") + Spec.ManagedName + TEXT(" -> ") +
                    Reference.Value + TEXT(". Run prepare after changing native types.");
            return false;
        }
        for (const auto& Part : Spec.Components)
            if (Part.Type == Reference.Key &&
                (!Part.Type.Equals(Reference.Key, ESearchCase::CaseSensitive) ||
                 !Class->IsChildOf<UActorComponent>() || Class->IsChildOf<USceneComponent>() != Part.bScene ||
                 Class->HasAnyClassFlags(CLASS_Abstract)))
            {
                Error = TEXT("Invalid native C# default component: ") + Spec.ManagedName + TEXT(".") + Part.Name.ToString();
                return false;
            }
    }
    for (const auto& Reference : Spec.References)
    {
        const auto* Target = Layouts.Find(Reference.Value);
        if (!Target || !Target->ManagedName.Equals(Reference.Value, ESearchCase::CaseSensitive) ||
            !Target->NativeName.Equals(Reference.Key, ESearchCase::CaseSensitive) ||
            (bSaved && (!FPaths::FileExists(UnrealNetAssets::DescriptionPath(*Target)) ||
                        !FPackageName::DoesPackageExist(UnrealNetAssets::ParentPath(*Target)))))
        {
            Error = TEXT("Missing or mismatched C# reference: ") + Spec.ManagedName + TEXT(" -> ") + Reference.Value;
            return false;
        }
    }
    return true;
}

// The exporter sorts by CLR name. Always construct, recompile and recover parents before children.
bool OrderLayouts(FLayoutMap& Layouts, const TSet<FName>& DynamicNames, FString& Error)
{
    TArray<FString> Queue;
    TMap<FString, TArray<FString>> Children;
    TMap<FName, FString> EnumSignatures;
    TSet<FString> PreviewNames;
    bool bPawn = false, bController = false;
    for (const auto& Pair : Layouts)
    {
        for (const auto& Enum : Pair.Value.Enums)
        {
            FString Signature;
            if (!UnrealNetEnums::Describe(Enum, Signature) ||
                !EnumSignatures.FindOrAdd(FName(*Enum.Name), Signature).Equals(Signature, ESearchCase::CaseSensitive))
            {
                Error = TEXT("Invalid or inconsistent C# enum declaration: ") + Enum.Name;
                return false;
            }
        }
        if (Pair.Value.bDefaultPlayer)
        {
            bool& Selected = Pair.Value.ActorBase == EUnrealNetActorBase::PlayerController ? bController : bPawn;
            if (Selected)
            {
                Error = TEXT("Duplicate default C# player selection: ") + Pair.Key;
                return false;
            }
            Selected = true;
        }
        if (!ValidateTargets(Pair.Value, Layouts, DynamicNames, Error))
            return false;
        if (Pair.Value.ManagedParent.IsEmpty())
            Queue.Add(Pair.Key);
        else
            Children.FindOrAdd(Pair.Value.ManagedParent).Add(Pair.Key);
    }
    FLayoutMap Ordered;
    for (int32 Index = 0; Index < Queue.Num(); ++Index)
    {
        const FString Key = Queue[Index];
        auto& Spec = Layouts.FindChecked(Key);
        if (!LinkLayout(Spec, Ordered, Error))
            return false;
        if (!Spec.EditorPreview.IsEmpty() &&
            (Spec.ManagedParent.IsEmpty() || Ordered.FindChecked(Spec.ManagedParent).EditorPreview.IsEmpty()))
        {
            bool bDuplicate;
            PreviewNames.Add(Spec.EditorPreview, &bDuplicate);
            if (bDuplicate)
            {
                Error = TEXT("Duplicate C# editor preview name: ") + Spec.EditorPreview;
                return false;
            }
        }
        Ordered.Add(Key, MoveTemp(Spec));
        if (auto* Derived = Children.Find(Key))
            Queue.Append(*Derived);
    }
    if (Ordered.Num() != Layouts.Num())
    {
        Error = TEXT("A C# base class is missing or the inheritance hierarchy contains a cycle.");
        return false;
    }
    // SCS creates real component templates from the class defaults. Finish compiling
    // component hierarchies before any Actor can instantiate one of those templates.
    Ordered.ValueStableSort([](const auto& A, const auto& B) { return A.IsComponent() && !B.IsComponent(); });
    Layouts = MoveTemp(Ordered);
    return true;
}

bool ReadLayouts(const FString& Path, FLayoutMap& Layouts, FString& Error, bool bSingleAsset = false)
{
    FString Source;
    TSharedPtr<FJsonObject> Data;
    if (!FFileHelper::LoadFileToString(Source, *Path) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Data) || !Data.IsValid())
    {
        Error = TEXT("Cannot load C# type descriptions. Run prepare again.");
        return false;
    }
    // UE strips the class prefix, so AWidget and UWidget also share a generated asset path.
    TSet<FName> Names;
    if (!ReadClassGroup(*Data, TEXT("actors"), Names, Layouts, Error) ||
        !ReadClassGroup(*Data, TEXT("components"), Names, Layouts, Error) ||
        !ReadClassGroup(*Data, TEXT("objects"), Names, Layouts, Error))
        return false;
    if (!bSingleAsset)
        return OrderLayouts(Layouts, Names, Error);
    if (Layouts.Num() != 1)
    {
        Error = TEXT("Expected one C# class in generated Blueprint description: ") + Path;
        return false;
    }
    return true;
}

bool HasEditorInstances(UClass* Class, UWorld* World, const TSet<FString>& Replacing)
{
    if (Class->IsChildOf<AActor>())
        return World && TActorIterator<AActor>(World, Class);

    // A UObject can be owned by an asset instead of the current level. Never replace its live schema.
    TArray<UObject*> Instances;
    GetObjectsOfClass(Class, Instances, true, RF_ClassDefaultObject);
    if (Class->ImplementsInterface(UOrbitObjectBinding::StaticClass()))
        return !Instances.IsEmpty();
    return Instances.ContainsByPredicate([&](const UObject* Component)
    {
        // The preview and its own SCS templates are promoted to saved classes
        // together. Templates in unrelated Blueprints must still block promotion.
        if (Component->IsTemplate() && Component->GetOutermost() == GetTransientPackage())
        {
            for (const FString& Key : Replacing)
            {
                const UClass* Owner = FUnrealNetReflection::Find(Key);
                if (Owner && Component->GetOuter() == Owner && Owner->IsChildOf<AActor>())
                    return false;
            }
        }
        return Component->IsTemplate() || (World && Component->GetWorld() == World);
    });
}

bool ValidateChanges(const FLayoutMap& Proposed, FString& Error)
{
    for (const auto& Pair : ActiveLayouts)
    {
        if (!Proposed.Contains(Pair.Key))
        {
            Error = TEXT("Removing or renaming a C# class requires prepare: ") + Pair.Key;
            return false;
        }
        const auto& Next = Proposed.FindChecked(Pair.Key);
        if ((Pair.Value.HasNamedRoot() || Next.HasNamedRoot()) &&
            !Pair.Value.RootName.IsEqual(Next.RootName, ENameCase::CaseSensitive))
        {
            Error = TEXT("Changing an existing C# actor root requires prepare: ") + Pair.Key;
            return false;
        }
        if (Pair.Value.Kind != Next.Kind || Pair.Value.ActorBase != Next.ActorBase || Pair.Value.NativeName != Next.NativeName ||
            Pair.Value.ManagedParent != Next.ManagedParent || Pair.Value.bAbstract != Next.bAbstract)
        {
            Error = TEXT("Changing a C# class name, base or abstract flag requires prepare: ") + Pair.Key;
            return false;
        }
        for (const auto& Contract : Pair.Value.Interfaces)
            if (!Next.Interfaces.Contains(Contract))
            {
                Error = TEXT("Changing an existing interface requires prepare: ") + Contract.Name;
                return false;
            }
        if (!UnrealNetEnums::ValidateChanges(Pair.Value, Next, Error) ||
            !UnrealNetStructs::ValidateRenames(Pair.Value, Next, Error))
            return false;
        for (const auto& Field : Next.Fields)
        {
            if (Field.FormerName.IsNone())
                continue;
            const auto* Source = Pair.Value.Fields.FindByPredicate(
                [&Field](const auto& Old) { return Old.Name == Field.FormerName; });
            const auto* Target = Pair.Value.Fields.FindByPredicate(
                [&Field](const auto& Old) { return Old.Name == Field.Name; });
            // Keep the declaring class and UE property type stable. Two existing
            // values cannot both migrate into the same destination.
            if ((!Source && !Target) ||
                (Source && (Target || !Source->FormerName.IsNone() ||
                            !Source->Name.IsEqual(Field.FormerName, ENameCase::CaseSensitive) ||
                            !Source->Kind.Equals(Field.Kind, ESearchCase::CaseSensitive) ||
                            (Source - Pair.Value.Fields.GetData() < Pair.Value.InheritedFieldCount) !=
                                (&Field - Next.Fields.GetData() < Next.InheritedFieldCount))) ||
                (Target && !Target->FormerName.IsNone() && Target->FormerName != Field.FormerName))
            {
                Error = TEXT("Ambiguous or incompatible C# property rename: ") + Pair.Key + TEXT(".") +
                        Field.FormerName.ToString() + TEXT(" -> ") + Field.Name.ToString();
                return false;
            }
        }
        for (const auto& Old : Pair.Value.Functions)
        {
            const auto* Method = Next.Functions.FindByPredicate([&Old](const FUnrealNetFunctionSpec& Entry)
                                                                { return Entry.Name == Old.Name; });
            if (!Method || !UnrealNetFunctions::CanMigrate(Old, *Method))
            {
                Error =
                    TEXT("Incompatible C# function change. Keep existing pins and result, or migrate to a new name: ") +
                    Pair.Key + TEXT(".") + Old.Name.ToString();
                return false;
            }
        }
    }
    for (const auto& Pair : Proposed)
    {
        if (!NativeLayouts.Contains(Pair.Key) &&
            FindFirstObject<UClass>(FStringView(Pair.Value.NativeName).RightChop(1), EFindFirstObjectOptions::NativeFirst))
        {
            Error = TEXT("A UE class already uses the name ") + Pair.Value.NativeName;
            return false;
        }
    }
    return true;
}

bool LoadParents(const FLayoutMap& Proposed, FString& Error)
{
    TSet<FName> DynamicNames;
    for (const auto& Pair : Proposed)
        DynamicNames.Add(FName(*Pair.Value.NativeName.RightChop(1)));
    for (const auto& Pair : Proposed)
    {
        const FString Json = UnrealNetAssets::DescriptionPath(Pair.Value);
        if (!FPaths::FileExists(Json))
            continue;
        FLayoutMap Saved;
        if (!ReadLayouts(Json, Saved, Error, true))
            return false;
        auto* Old = Saved.Find(Pair.Key);
        if (!Old || Old->NativeName != Pair.Value.NativeName || Old->Kind != Pair.Value.Kind ||
            Old->ActorBase != Pair.Value.ActorBase ||
            Old->ManagedParent != Pair.Value.ManagedParent || Old->bAbstract != Pair.Value.bAbstract)
        {
            Error = TEXT("Conflicting generated C# description: ") + Json;
            return false;
        }
        if (!ValidateTargets(*Old, Proposed, DynamicNames, Error, true) || !LinkLayout(*Old, ActiveLayouts, Error))
            return false;
        if (!Old->ManagedParent.IsEmpty())
        {
            const auto* Parent = DynamicClasses.Find(Old->ManagedParent);
            if (!Parent)
            {
                Error = TEXT("Missing saved C# ancestor: ") + Old->ManagedParent;
                return false;
            }
            Old->ParentBlueprint = (*Parent)->GetBlueprint();
        }
        UBlueprint* Asset = UnrealNetAssets::OpenParent(*Old, Error);
        if (!Asset)
            return false;
        auto Dynamic = MakeUnique<FUnrealNetDynamicClass>();
        Dynamic->Attach(Asset, *Old);
        DynamicClasses.Add(Pair.Key, MoveTemp(Dynamic));
        ActiveLayouts.Add(Pair.Key, *Old);
    }
    // A saved asset can still use a native pin removed by a newer editor layout.
    IndexReferences(ActiveLayouts);
    // Check class selectors after all saved class shells are available. A selector
    // may refer to its own class or to a class loaded after this asset.
    for (const auto& Pair : DynamicClasses)
    {
        const auto& Spec = ActiveLayouts.FindChecked(Pair.Key);
        const UClass* Class = Pair.Value->GetClass();
        for (const auto& Field : Spec.Fields)
        {
            if (!FUnrealNetClassSpec::WeakTarget(Field.Kind).IsEmpty())
            {
                const auto* Weak = FindFProperty<FWeakObjectProperty>(Class, Field.Name);
                if (!Weak || !Weak->PropertyClass || Weak->PropertyClass != FUnrealNetReflection::ResolveWeakTarget(Field.Kind))
                {
                    Error = TEXT("Saved C# weak reference has a different target: ") + Pair.Key + TEXT(".") + Field.Name.ToString();
                    return false;
                }
                continue;
            }
            if (FUnrealNetClassSpec::ClassConstraint(Field.Kind).IsEmpty())
                continue;
            if (!FUnrealNetReflection::MatchesClassConstraint(Class->FindPropertyByName(Field.Name), Field.Kind))
            {
                Error = TEXT("Saved C# reference has a different type: ") + Pair.Key + TEXT(".") + Field.Name.ToString();
                return false;
            }
        }
    }
    return true;
}

bool EnsureTypes(const FUnrealNetClassSpec& Spec, bool bPersistent, FUnrealNetAssetWrites& Writes, FString& Error)
{
    return UnrealNetEnums::Ensure(Spec, bPersistent, Writes, Error) &&
           UnrealNetStructs::Ensure(Spec, bPersistent, Writes, Error);
}

// Inheritance orders class creation. Object references only connect classes, so
// mutual references and references to self never participate in that ordering.
struct FClassLinks
{
    TMap<FString, TArray<FString>> Dependencies;
    TMap<FString, TArray<FString>> Users;

    explicit FClassLinks(const FLayoutMap& Layouts)
    {
        for (const auto& Pair : Layouts)
        {
            const auto Link = [&](const FString& Target)
            {
                Dependencies.FindOrAdd(Pair.Key).Add(Target);
                Users.FindOrAdd(Target).Add(Pair.Key);
            };
            if (!Pair.Value.ManagedParent.IsEmpty())
                Link(Pair.Value.ManagedParent);
            for (const auto& Reference : Pair.Value.References)
                Link(Reference.Value);
        }
    }

    void Expand(TSet<FString>& Names, bool bDependencies, bool bUsers) const
    {
        TArray<FString> Queue = Names.Array();
        const auto Visit = [&](const TArray<FString>* Adjacent)
        {
            if (Adjacent)
                for (const FString& Name : *Adjacent)
                    if (!Names.Contains(Name))
                    {
                        Names.Add(Name);
                        Queue.Add(Name);
                    }
        };
        for (int32 Index = 0; Index < Queue.Num(); ++Index)
        {
            const FString Current = Queue[Index];
            if (bDependencies)
                Visit(Dependencies.Find(Current));
            if (bUsers)
                Visit(Users.Find(Current));
        }
    }
};

bool ApplyLayouts(FLayoutMap& Proposed, FClassMap& Replaced, FUnrealNetAssetWrites& Writes, FString& Error,
                  const FString& SaveTarget = {})
{
    TGuardValue<bool> Applying(bApplyingLayouts, true);
    const FClassLinks Links(Proposed);
    TSet<FString> Dynamic, Saved, Persistent;
    for (const auto& Pair : Proposed)
    {
        const auto* Native = NativeLayouts.Find(Pair.Key);
        const auto* Current = DynamicClasses.Find(Pair.Key);
        if (!Native || Native->Schema != Pair.Value.Schema || Current || Pair.Key == SaveTarget)
            Dynamic.Add(Pair.Key);
        if (Current && (*Current)->GetBlueprint()->GetOutermost() != GetTransientPackage())
            Persistent.Add(Pair.Key);
    }
    // Both PIE and Shipping need one UClass per managed type. A native holder
    // cannot store a CS_ instance, nor can a native child inherit a CS_ base.
    // Save all connected generated classes, but only the requested BP_ child.
    Links.Expand(Dynamic, true, true);
    Saved = Persistent;
    if (!SaveTarget.IsEmpty())
        Saved.Add(SaveTarget);
    Links.Expand(Saved, true, true);
    for (const FString& Key : Saved)
        if (!Proposed.FindChecked(Key).Interfaces.IsEmpty())
        {
            Error = TEXT("Saving interface implementations requires a native prepare: ") + Key;
            return false;
        }

    TSet<FString> Replace, Changed;
    for (const FString& Key : Dynamic)
    {
        const auto* Previous = ActiveLayouts.Find(Key);
        if (!DynamicClasses.Contains(Key) || !Previous || Previous->Schema != Proposed.FindChecked(Key).Schema)
            Changed.Add(Key);
        if (Saved.Contains(Key) && !Persistent.Contains(Key) && DynamicClasses.Contains(Key))
            Replace.Add(Key);
    }
    // Promoting a transient class changes its identity. Its old transient
    // descendants and holders must be rebuilt against the new packages.
    if (!Replace.IsEmpty())
    {
        FClassLinks(ActiveLayouts).Expand(Replace, false, true);
        Changed.Append(Replace);
    }
    Links.Expand(Changed, false, true);
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    for (const auto& Pair : Proposed)
    {
        if (!Dynamic.Contains(Pair.Key))
            continue;
        // Even an unchanged native target can be pulled into a dynamic graph.
        // Existing native instances cannot be assigned to the new Blueprint class.
        const auto* Native = NativeLayouts.Find(Pair.Key);
        if (GEditor && Native && (!DynamicClasses.Contains(Pair.Key) || Native->Schema != Pair.Value.Schema))
        {
            const FString Path = TEXT("/Script/OrbitBridge.") + Native->NativeName.RightChop(1);
            UClass* Old = FindObject<UClass>(nullptr, *Path);
            if (Old && HasEditorInstances(Old, World, {}))
            {
                Error = TEXT("A level or Blueprint uses the native class. Run prepare to migrate: ") + Pair.Key;
                return false;
            }
        }
        if (!Changed.Contains(Pair.Key))
            continue;
        if (Persistent.Contains(Pair.Key))
        {
            UBlueprint* Asset = DynamicClasses.FindChecked(Pair.Key)->GetBlueprint();
            if (Replace.Contains(Pair.Key) || !Writes.Prepare(Asset, Pair.Value, Error))
            {
                if (Error.IsEmpty())
                    Error = TEXT("Cannot replace an existing generated asset: ") + Pair.Key;
                return false;
            }
        }
        else if (Saved.Contains(Pair.Key) &&
                 (UnrealNetAssets::Exists(UnrealNetAssets::ParentPath(Pair.Value)) ||
                  FPaths::FileExists(UnrealNetAssets::DescriptionPath(Pair.Value))))
        {
            Error = TEXT("A generated C# asset already exists for ") + Pair.Key;
            return false;
        }
        if (Replace.Contains(Pair.Key))
        {
            UClass* Old = FUnrealNetReflection::Find(Pair.Key);
            if (Old && HasEditorInstances(Old, World, Replace))
            {
                Error = TEXT("Remove temporary instances before saving the referenced class: ") + Pair.Key;
                return false;
            }
        }
    }

    // Allocate every class before populating any pin. Use the current generated
    // class of the target's Blueprint on each lookup, including after a compile.
    IndexReferences(Proposed, true);
    for (auto& Pair : Proposed)
    {
        if (!Dynamic.Contains(Pair.Key))
            continue;
        auto& Spec = Pair.Value;
        if (!Spec.ManagedParent.IsEmpty())
            Spec.ParentBlueprint = DynamicClasses.FindChecked(Spec.ManagedParent)->GetBlueprint();
        auto& Class = DynamicClasses.FindOrAdd(Pair.Key);
        if (!Class || Replace.Contains(Pair.Key))
        {
            Replaced.Add(Pair.Key, MoveTemp(Class));
            Class = MakeUnique<FUnrealNetDynamicClass>();
            if (Saved.Contains(Pair.Key))
            {
                UBlueprint* Asset = Writes.Create(UnrealNetAssets::ParentPath(Spec), Spec.ParentClass(), Error);
                if (!Asset)
                    return false;
                Class->Attach(Asset, {});
            }
            if (!Class->EnsureClass(Spec, Error))
                return false;
        }
    }
    // Snapshot actor overrides against the original superclass CDO. Compiling
    // a parent first would make inherited defaults look like local edits.
    bool bActorSettings = false;
    for (const auto& Pair : Proposed)
    {
        if (!Changed.Contains(Pair.Key))
            continue;
        const auto* Previous = ActiveLayouts.Find(Pair.Key);
        bActorSettings |= Pair.Value.HasActorSettings() || Pair.Value.HasPlayerSettings() ||
                          (Previous && (Previous->HasActorSettings() || Previous->HasPlayerSettings()));
        const auto* Replacement = Replaced.Find(Pair.Key);
        if (Replacement && !*Replacement)
            continue; // A new dynamic class has no existing generated assets.
        if (Previous && (!UnrealNetEnums::PrepareChanges(*Previous, Pair.Value, Writes, Error) ||
                         (!Replacement && !UnrealNetStructs::PrepareChanges(*Previous, Pair.Value, Writes, Error))))
            return false;
    }
    const bool bPrepareAll = bActorSettings || Writes.HasMigrations();
    if (bPrepareAll)
        for (const auto& Pair : Proposed)
            if (Changed.Contains(Pair.Key) && !DynamicClasses.FindChecked(Pair.Key)->PrepareUpdate(Pair.Value, Error))
                return false;
    for (const auto& Pair : Proposed)
    {
        if (!Dynamic.Contains(Pair.Key))
            continue;
        // Cold-loaded struct properties also need the full class index above.
        const bool bChanged = Changed.Contains(Pair.Key);
        if (!EnsureTypes(Pair.Value, bChanged && Saved.Contains(Pair.Key), Writes, Error))
            return false;
    }
    for (const auto& Pair : Proposed)
    {
        if (!Changed.Contains(Pair.Key))
            continue;
        auto& Class = *DynamicClasses.FindChecked(Pair.Key);
        if (!(bPrepareAll ? Class.ApplyUpdate(Error) : Class.Update(Pair.Value, Error)))
            return false;
    }
    if (!Writes.SaveStructs(Error))
        return false;
    for (const auto& Pair : Proposed)
    {
        if (!Changed.Contains(Pair.Key) || !Saved.Contains(Pair.Key))
            continue;
        if (!Writes.Save(DynamicClasses.FindChecked(Pair.Key)->GetBlueprint(), &Pair.Value, Error))
            return false;
    }
    return true;
}

void CommitLayouts(FLayoutMap&& Proposed)
{
    for (auto& Pair : DynamicClasses)
        Pair.Value->Commit();
    TSet<FString> Removed;
    for (const auto& Pair : ActiveLayouts)
        if (!Pair.Value.EditorPreview.IsEmpty())
            if (const auto* Next = Proposed.Find(Pair.Key); Next && Next->EditorPreview.IsEmpty())
                Removed.Add(Pair.Key);
    ActiveLayouts = MoveTemp(Proposed);
    IndexReferences(ActiveLayouts);
    RefreshEditorPreviews(Removed);
}

void RestoreLayouts(FClassMap& Replaced, FUnrealNetAssetWrites& Writes)
{
    IndexReferences(ActiveLayouts);
    for (auto& Pair : Replaced)
    {
        if (Pair.Value)
            DynamicClasses.Add(Pair.Key, MoveTemp(Pair.Value));
        else
            DynamicClasses.Remove(Pair.Key);
    }
    Writes.RollbackTypes();
    for (const auto& Pair : ActiveLayouts)
    {
        if (auto* Dynamic = DynamicClasses.Find(Pair.Key))
        {
            FString Error;
            if (!(*Dynamic)->Rollback(Error))
            {
                UE_LOG(LogTemp, Error, TEXT("C# layout recovery failed: %s"), *Error);
            }
        }
    }
}
} // namespace

void FUnrealNetReflection::Initialize()
{
    FOrbitBridge::EditorActorResolver().BindStatic(&FUnrealNetReflection::Find);
    FOrbitBridge::EditorActorPreview().BindStatic(&ConstructEditorPreview);
    FOrbitBridge::EditorPlayerDefaults().BindStatic(&SelectPlayers);
    FOrbitBridge::EditorComponentResolver().BindStatic(&FUnrealNetReflection::Find);
    FOrbitBridge::EditorObjectResolver().BindStatic(&FUnrealNetReflection::Find);
    if (!FPaths::FileExists(ManagedRoot() / TEXT("NativeTypes.json")))
        return;
    FString Error;
    if (!ReadLayouts(ManagedRoot() / TEXT("NativeTypes.json"), NativeLayouts, Error))
    {
        UE_LOG(LogTemp, Error, TEXT("%s"), *Error);
        return;
    }
    ActiveLayouts = NativeLayouts;
    FLayoutMap Saved;
    FClassMap Replaced;
    FUnrealNetAssetWrites Writes;
    if (ReadLayouts(ManagedRoot() / TEXT("EditorTypes.json"), Saved, Error) && LoadParents(Saved, Error) &&
        ValidateChanges(Saved, Error) && ApplyLayouts(Saved, Replaced, Writes, Error))
    {
        Writes.Commit();
        CommitLayouts(MoveTemp(Saved));
        return;
    }
    RestoreLayouts(Replaced, Writes);
    DynamicClasses.Empty();
    ActiveLayouts = NativeLayouts;
    IndexReferences(ActiveLayouts);
    UE_LOG(LogTemp, Error, TEXT("C# editor layout initialization failed: %s"), *Error);
}

void FUnrealNetReflection::Shutdown()
{
    FOrbitBridge::EditorActorResolver().Unbind();
    FOrbitBridge::EditorActorPreview().Unbind();
    FOrbitBridge::EditorPlayerDefaults().Unbind();
    FOrbitBridge::EditorComponentResolver().Unbind();
    FOrbitBridge::EditorObjectResolver().Unbind();
    DynamicClasses.Empty();
    UnrealNetEnums::Reset();
    UnrealNetStructs::Reset();
    ActiveLayouts.Empty();
    NativeLayouts.Empty();
    ReferenceRoutes.Empty();
    NativeReferenceRoutes.Empty();
}

UClass* FUnrealNetReflection::Find(const FString& ManagedName)
{
    const auto* Dynamic = DynamicClasses.Find(ManagedName);
    return Dynamic ? (*Dynamic)->GetClass() : nullptr;
}

UClass* FUnrealNetReflection::ResolveClassConstraint(const FString& Type)
{
    const FString Name = FUnrealNetClassSpec::ClassConstraint(Type);
    if (Name.IsEmpty())
        return nullptr;
    if (UClass* Engine = EngineClassConstraint(Name, Type))
        return Engine;
    return ResolveReference(Name + TEXT("*"));
}

bool FUnrealNetReflection::MatchesClassConstraint(const FProperty* Property, const FString& Type)
{
    UClass* Base = ResolveClassConstraint(Type);
    if (!Base)
        return false;
    if (const auto* SoftClass = CastField<FSoftClassProperty>(Property))
        return Type.StartsWith(TEXT("TSoftClassPtr<")) && SoftClass->MetaClass == Base;
    if (const auto* SoftObject = CastField<FSoftObjectProperty>(Property))
        return Type.StartsWith(TEXT("TSoftObjectPtr<")) && SoftObject->PropertyClass == Base;
    const auto* Picker = CastField<FClassProperty>(Property);
    return Picker && Type.StartsWith(TEXT("TSubclassOf<")) && Picker->MetaClass == Base;
}

UClass* FUnrealNetReflection::ResolveWeakTarget(const FString& Type)
{
    const FString Name = FUnrealNetClassSpec::WeakTarget(Type);
    if (Name.IsEmpty())
        return nullptr;
    if (UClass* Engine = WeakEngineTarget(Name))
        return Engine;
    return ResolveReference(Name + TEXT("*"));
}

UClass* FUnrealNetReflection::ResolveReference(const FString& Type)
{
    const FString Name = FUnrealNetClassSpec::ReferenceName(Type, Type.EndsWith(TEXT("*")));
    if (Name == TEXT("UObject"))
        return UObject::StaticClass();
    if (Name == TEXT("AActor"))
        return AActor::StaticClass();
    const FString* Managed = ReferenceRoutes.Find(Name);
    if (Managed)
        return Find(*Managed);
    const auto* Native = NativeReferenceRoutes.Find(Name);
    return Native ? Native->Get() : nullptr;
}

namespace
{
// A compile may finish after PIE starts or after an asset migration is rejected.
// Keep preview files beside the candidate until the layout is ready to commit.
struct FPreviewPublication
{
    FString Source;
    FString Backup;
    FString Destination = FPaths::ProjectIntermediateDir() / TEXT("UnrealNet");
    TArray<FString> Replaced;
    IFileManager& Files = IFileManager::Get();

    explicit FPreviewPublication(const FString& Stage)
        : Source(Stage / TEXT("Previews")), Backup(Stage / TEXT("PreviousPreviews")) {}

    bool Install(const FLayoutMap& Layouts)
    {
        TArray<FString> Names;
        Files.FindFiles(Names, *(Source / TEXT("*.preview")), true, false);
        for (const auto& Pair : Layouts)
            if (!Pair.Value.EditorPreview.IsEmpty() && !Names.Contains(Pair.Value.EditorPreview + TEXT(".preview")))
                return false;
        if (Names.IsEmpty())
            return true;
        if (!Files.MakeDirectory(*Backup, true))
            return false;
        for (const FString& File : Names)
        {
            const FString Target = Destination / File;
            if (Files.FileExists(*Target) && Files.Copy(*(Backup / File), *Target) != COPY_OK)
                return false;
            Replaced.Add(File);
            if (!Files.Move(*Target, *(Source / File), true))
                return false;
        }
        return true;
    }

    void Restore(FString& Error)
    {
        bool bRestored = true;
        for (const FString& File : Replaced)
        {
            const FString Original = Backup / File;
            const FString Target = Destination / File;
            bRestored &= Files.FileExists(*Original) ? Files.Move(*Target, *Original, true) : Files.Delete(*Target);
        }
        if (bRestored)
            Files.DeleteDirectory(*Backup, false, true);
        else
            Error += TEXT(" Could not restore preview data. Check ") + Backup;
    }
};
}

bool FUnrealNetReflection::Publish(const FString& Candidate, FString& Error)
{
    check(IsInGameThread());
    const FString Root = ManagedRoot();
    const FString Stage = Root / TEXT("Stage") / Candidate;
    const FString Types = TEXT("EditorTypes.json");
    const FString DLL = TEXT("Orbit.Game.dll");
    const FString Catalog = TEXT("Orbit.Features.json");
    FLayoutMap Proposed;
    if (!ReadLayouts(Stage / Types, Proposed, Error) || !ValidateChanges(Proposed, Error))
        return false;
    auto& Files = IFileManager::Get();
    const bool bFeatures = Files.FileExists(*(Stage / Catalog));
    if (bFeatures && Files.Copy(*(Stage / TEXT("PreviousFeatures.json")), *(Root / Catalog)) != COPY_OK)
    {
        Error = TEXT("Could not back up the gameplay catalog. Run prepare again.");
        return false;
    }
    if (!Files.FileExists(*(Stage / DLL)) || Files.Copy(*(Stage / TEXT("Previous.json")), *(Root / Types)) != COPY_OK)
    {
        Error = TEXT("Incomplete C# candidate. Run prepare again.");
        return false;
    }
    FClassMap Replaced;
    FUnrealNetAssetWrites Writes;
    if (!ApplyLayouts(Proposed, Replaced, Writes, Error))
    {
        RestoreLayouts(Replaced, Writes);
        return false;
    }
    FPreviewPublication Previews(Stage);
    const bool bInstalled = Previews.Install(Proposed);
    // Each catalog references a complete, immutable build. Publish its pointer alongside the lobby.
    if (!bInstalled || (bFeatures && !Files.Move(*(Root / Catalog), *(Stage / Catalog), true)) ||
        !Files.Move(*(Root / Types), *(Stage / Types), true) ||
        !Files.Move(*(Root / DLL), *(Stage / DLL), true))
    {
        if (bInstalled)
        {
            if (bFeatures) Files.Move(*(Root / Catalog), *(Stage / TEXT("PreviousFeatures.json")), true);
            Files.Move(*(Root / Types), *(Stage / TEXT("Previous.json")), true);
        }
        Error = bInstalled ? TEXT("Could not activate the C# module. Check write access.")
                           : TEXT("Could not install the C# previews. Check the staged files and write access.");
        Previews.Restore(Error);
        RestoreLayouts(Replaced, Writes);
        return false;
    }
    Files.DeleteDirectory(*Previews.Backup, false, true);
    Writes.Commit();
    CommitLayouts(MoveTemp(Proposed));
    // Navigation data never changes the reflection schema. Install it only
    // after activation and do not expose the locations of a rejected build.
    const FString Index = TEXT("EditorIndex.json");
    if (!Files.FileExists(*(Stage / Index)) || !Files.Move(*(Root / Index), *(Stage / Index), true))
        Files.Delete(*(Root / Index));
    Files.Delete(*(Stage / TEXT("Previous.json")));
    if (bFeatures) Files.Delete(*(Stage / TEXT("PreviousFeatures.json")));
    Files.DeleteDirectory(*Stage, false, false);
    return true;
}

UClass* FUnrealNetReflection::Persist(const FString& ClassName, FString& Error)
{
    check(IsInGameThread());
    if (!GEditor || GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
    {
        Error = TEXT("Stop PIE before creating a C# Blueprint.");
        return nullptr;
    }
    const FUnrealNetClassSpec* Target = nullptr;
    for (const auto& Pair : ActiveLayouts)
        if (Pair.Value.NativeName == ClassName)
        {
            Target = &Pair.Value;
            break;
        }
    if (!Target)
    {
        Error = TEXT("请先编译 C# Actor、组件或 UObject，并输入完整类名，例如 AMyPickup 或 UMyItem。");
        return nullptr;
    }
    if (Target->bAbstract)
    {
        Error = TEXT("Select a concrete C# class. Its abstract ancestors are saved automatically.");
        return nullptr;
    }
    const FString ChildPath = UnrealNetAssets::ChildPath(*Target);
    if (UnrealNetAssets::Exists(ChildPath))
    {
        Error = TEXT("A Blueprint already exists. No files were replaced: ") + ChildPath;
        return nullptr;
    }
    FUnrealNetAssetWrites Writes;
    FClassMap Replaced;
    FLayoutMap Proposed = ActiveLayouts;
    if (!ApplyLayouts(Proposed, Replaced, Writes, Error, Target->ManagedName))
    {
        RestoreLayouts(Replaced, Writes);
        return nullptr;
    }
    UBlueprint* Child = Writes.Create(ChildPath, Find(Target->ManagedName), Error);
    if (!Child || !Writes.Save(Child, nullptr, Error))
    {
        RestoreLayouts(Replaced, Writes);
        return nullptr;
    }
    Writes.Commit();
    CommitLayouts(MoveTemp(Proposed));
    return Child->GeneratedClass.Get();
}

bool FUnrealNetReflection::Preview(const FString& ActorName, FString& Error)
{
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!World || GEditor->IsPlaySessionInProgress())
    {
        Error = TEXT("Stop PIE and open an editor level first.");
        return false;
    }
    if (World->IsPartitionedWorld())
    {
        Error = TEXT("Transient C# previews need a non-partitioned level for PIE.");
        return false;
    }
    for (const auto& Pair : ActiveLayouts)
    {
        if (Pair.Value.Kind != EUnrealNetClassKind::Actor || Pair.Value.bAbstract || Pair.Value.NativeName != ActorName)
            continue;
        if (Pair.Value.ActorBase == EUnrealNetActorBase::PlayerController)
        {
            Error = TEXT("A PlayerController is created by the GameMode. Set DefaultPlayerController and start PIE.");
            return false;
        }
        UClass* Class = Find(Pair.Key);
        if (!Class)
            break;
        FActorSpawnParameters Params;
        Params.ObjectFlags = RF_Transient | RF_NonPIEDuplicateTransient | RF_Transactional;
        Params.bCreateActorPackage = false;
        AActor* Actor = World->SpawnActor<AActor>(Class, FVector::ZeroVector, FRotator::ZeroRotator, Params);
        if (!Actor)
            break;
        Actor->SetActorLabel(ActorName + TEXT(" (C# Preview)"));
        GEditor->SelectNone(false, true);
        GEditor->SelectActor(Actor, true, true);
        return true;
    }
    Error = TEXT("Enter the full C# class name of a dynamic Actor, e.g. AMyPickup.");
    return false;
}
