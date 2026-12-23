#include "UnrealNetDynamicActor.h"
#include "UnrealNetClassSpec.h"
#include "UObject/UnrealType.h"

void AUnrealNetDynamicActor::Configure(const FUnrealNetClassSpec& Spec)
{
    ManagedClassName = Spec.ManagedName;
    ManagedSchema = Spec.Schema;
    ManagedPropertySlots.Reset(Spec.Fields.Num());
    for (const auto& Field : Spec.Fields)
        ManagedPropertySlots.Add(Field.Name);
    SetScriptType(*ManagedClassName);
}

void AUnrealNetDynamicActor::PostInitializeComponents()
{
    Super::PostInitializeComponents();
    SetScriptType(*ManagedClassName);
}

int32 AUnrealNetDynamicActor::ReadScriptValue(int32 Slot, uint64& Out) const
{
    Out = 0;
    if (Slot == -1)
    {
        Out = ManagedSchema;
        return 0;
    }
    if (!ManagedPropertySlots.IsValidIndex(Slot))
        return -2;
    // Blueprint reinstancing can replace the property objects even when names survive.
    const auto* Property = FindFProperty<FProperty>(GetClass(), ManagedPropertySlots[Slot]);
    if (const auto* Int = CastField<FIntProperty>(Property))
        Out = static_cast<uint32>(Int->GetPropertyValue_InContainer(this));
    else if (const auto* Bool = CastField<FBoolProperty>(Property))
        Out = Bool->GetPropertyValue_InContainer(this) ? 1u : 0u;
    else if (const auto* Float = CastField<FFloatProperty>(Property))
    {
        const float Value = Float->GetPropertyValue_InContainer(this);
        uint32 Bits;
        FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
        Out = Bits;
    }
    else
        return -2;
    return 0;
}

int32 AUnrealNetDynamicActor::WriteScriptValue(int32 Slot, uint32 Bits)
{
    if (!ManagedPropertySlots.IsValidIndex(Slot))
        return -2;
    const auto* Property = FindFProperty<FProperty>(GetClass(), ManagedPropertySlots[Slot]);
    if (!Property || Property->HasAnyPropertyFlags(CPF_BlueprintReadOnly))
        return -2;
    if (const auto* Int = CastField<FIntProperty>(Property))
        Int->SetPropertyValue_InContainer(this, static_cast<int32>(Bits));
    else if (const auto* Bool = CastField<FBoolProperty>(Property))
        Bool->SetPropertyValue_InContainer(this, Bits != 0);
    else if (const auto* Float = CastField<FFloatProperty>(Property))
    {
        float Value;
        FMemory::Memcpy(&Value, &Bits, sizeof(Value));
        Float->SetPropertyValue_InContainer(this, Value);
    }
    else
        return -2;
    return 0;
}
