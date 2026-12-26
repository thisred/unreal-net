#pragma once

#include "Components/ActorComponent.h"
#include "Net/NetPushModelHelpers.h"
#include "OrbitManagedActor.h"
#include "OrbitCallFrame.h"
#include "OrbitScriptBuffer.h"
#include "UObject/UnrealType.h"

// Actors, components and UObjects keep their reflected layouts on their CDOs.
// Templates only adapt that storage and the per-instance managed call bridge.
// Property and K2 marshalling operate on the actual UObject, including Blueprint children.
struct FOrbitBlueprintBinding
{
  private:
    template <typename T> static auto& Layout(T* Instance)
    {
        if constexpr (requires { Instance->ManagedPlayerLayout; })
            return Instance->ManagedPlayerLayout;
        else
            return *Instance;
    }

  public:
    template <typename T>
    static const FString& Configure(T* Instance, const FString& Name, uint64 Schema, const TArray<FName>& Slots,
                                    const TArray<FOrbitBlueprintFunction>& Functions,
                                    const TMap<FName, FOrbitBlueprintEnum>& Enums, UClass* DeclaringClass,
                                    int32 DefaultComponentCount = 0)
    {
        // Parent recompilation visits every descendant. Keep each generated class's own flattened
        // layout and refresh the script bridge from the nearest generated CDO on descendants.
        UClass* Type = Instance->GetClass();
        if (Type->HasAnyClassFlags(CLASS_Native) ||
            (DeclaringClass ? Type != DeclaringClass : !Type->GetSuperClass()->HasAnyClassFlags(CLASS_Native)))
            return Instance->GetManagedName();
        auto& Data = Layout(Instance);
        Data.ManagedDeclaringClass = Type;
        Data.ManagedClassName = Name;
        Data.ManagedSchema = Schema;
        Data.ManagedPropertySlots = Slots;
        if constexpr (std::is_base_of_v<AActor, T>)
            Data.ManagedDefaultComponentCount = DefaultComponentCount;
#if !WITH_EDITORONLY_DATA
        Data.CookedProperties.Reset();
#endif
        Data.ManagedPropertyEnums = Enums;
        Data.ManagedFunctionSlots = Functions;
        return Data.ManagedClassName;
    }

    template <typename T> static const FString& GetManagedName(const T* Instance)
    {
        static const FString Empty;
        const auto* Defaults = FindDefaults(Instance);
        return Defaults ? Layout(Defaults).ManagedClassName : Empty;
    }

    template <typename T> static uint64 GetManagedSchema(const T* Instance)
    {
        const auto* Defaults = FindDefaults(Instance);
        return Defaults ? Layout(Defaults).ManagedSchema : 0;
    }

    template <typename T> static int32 Read(const T* Instance, int32 Slot, uint64& Out)
    {
        Out = 0;
        if (Slot == -1)
        {
            Out = GetManagedSchema(Instance);
            return Out ? 0 : -2;
        }
        bool bComponent = false;
        const FProperty* Field = FindProperty(FindDefaults(Instance), Slot, &bComponent);
        if constexpr (std::is_base_of_v<AActor, T>)
        {
            if (bComponent)
            {
                const auto* Property = CastField<FObjectProperty>(Field);
                if (!Property || !Property->PropertyClass || !Property->PropertyClass->IsChildOf<UActorComponent>())
                    return -2;
                auto* Component = Cast<UActorComponent>(Property->GetObjectPropertyValue_InContainer(Instance));
                return Instance->ReadDefaultComponent(Component, Out);
            }
        }
        return ReadProperty(Instance, Field, Out);
    }

    template <typename T> static int32 Write(T* Instance, int32 Slot, uint32 Bits)
    {
        const FProperty* Field = FindProperty(FindDefaults(Instance), Slot);
        const int32 Result = WriteProperty(Instance, Field, Bits);
        if (Result == 0)
            MarkReplicationDirty(Instance, Field);
        return Result;
    }

    template <typename T> static int32 Transfer(T* Instance, int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite)
    {
        if (!IsInGameThread())
            return -2;
        const auto* Defaults = FindDefaults(Instance);
        const FProperty* Field = FindProperty(Defaults, Slot);
        if (!Field || (bWrite && !CanWrite(Field)))
            return -2;
        int32 Result;
        if ((Kind == 15 || Kind == 16) && (IsVisibleInstanceOnly(Field) || Field->HasAnyPropertyFlags(CPF_Net)))
            Result = FOrbitScriptBuffer::TransferInstanceElement(Field, Field->ContainerPtrToValuePtr<void>(Instance),
                                                                 Kind, Data, Count, bWrite);
        else
            Result = TransferProperty(Instance, Field, Layout(Defaults).ManagedPropertyEnums, Kind, Data, Count, bWrite);
        if (bWrite && Result >= 0)
            MarkReplicationDirty(Instance, Field);
        return Result;
    }

    template <typename T> static int32 DispatchFunction(T* Instance, FName Method, int32 Argument)
    {
        if (!IsInGameThread())
            return -1;
        const auto* Defaults = FindDefaults(Instance);
        if (!Defaults)
        {
            FOrbitCallFrame::Reject(Instance, *Method.ToString(), TEXT("dynamic receiver lookup"));
            return 0;
        }
        // Saved graphs name methods. Alphabetical slots can shift after recompilation.
        const int32 Slot = Layout(Defaults).ManagedFunctionSlots.IndexOfByPredicate(
            [Method](const FOrbitBlueprintFunction& Entry)
            { return Entry.Name == Method && Entry.bDispatch && Entry.Result.IsNone(); });
        if (Slot == INDEX_NONE)
        {
            FOrbitCallFrame::Reject(Instance, *Method.ToString(), TEXT("dynamic function lookup"));
            return 0;
        }
        if constexpr (std::is_base_of_v<AActor, T>)
        {
            if (Layout(Defaults).ManagedFunctionSlots[Slot].bRepNotify)
            {
                // Initial replication can precede BeginPlay. Use the same queue as a UHT OnRep thunk.
                Instance->NotifyScriptReplication(Slot);
                return 0;
            }
        }
        return Instance->CallScriptFunction(Slot, Argument);
    }

    template <typename T>
    static FOrbitBlueprintPacket DispatchFrame(T* Instance, FName Method, const TArray<FOrbitBlueprintValue>& Inputs)
    {
        if (!IsInGameThread())
            return {};
        const auto* Defaults = FindDefaults(Instance);
        FOrbitBlueprintPacket Packet;
        if (!Defaults || !TryDispatchFrame(Instance, Layout(Defaults).ManagedFunctionSlots, Method, Inputs, Packet,
                                           [Instance](int32 Slot, FOrbitCallFrame& Frame)
                                           { return Instance->CallScriptFrame(Slot, Frame); }))
        {
            Instance->PreserveScriptFailure(-2);
            FOrbitCallFrame::Reject(Instance, *Method.ToString(), TEXT("dynamic frame conversion or dispatch"));
            return {};
        }
        return Packet;
    }

    template <typename T> static int32 InvokeEvent(T* Instance, int32 Slot, int32 Argument, int32& Out)
    {
        Out = 0;
        const auto* Entry = FindEntry(Instance, Slot);
        return Entry ? InvokeBlueprintEvent(Instance, *Entry, Argument, Out) : -2;
    }

    template <typename T> static int32 InvokeFrame(T* Instance, int32 Slot, FOrbitCallFrame& Frame)
    {
        const auto* Entry = FindEntry(Instance, Slot);
        return Entry ? InvokeBlueprintFrame(Instance, *Entry, Frame) : -2;
    }

  private:
    template <typename T> static const T* FindDefaults(const T* Instance)
    {
        // Each generated CDO serializes its own class, distinct from its parent's default.
        // A user Blueprint inherits that pointer and may have stale copies of the other fields.
        for (const UClass* Type = Instance->GetClass(); Type && !Type->HasAnyClassFlags(CLASS_Native);
             Type = Type->GetSuperClass())
        {
            // Never force CDO construction while Kismet is reinstancing a class.
            const T* Defaults = Type == Instance->GetClass() && Instance->HasAnyFlags(RF_ClassDefaultObject)
                                    ? Instance
                                    : Cast<T>(Type->GetDefaultObject(false));
            if (!IsValid(Defaults) || Defaults->GetClass() != Type)
                return nullptr;
            // Assets saved before the class marker only supported a single generated layer.
            const UClass* DeclaringClass = Layout(Defaults).ManagedDeclaringClass.Get();
            if (DeclaringClass == Type || (!DeclaringClass && Type->GetSuperClass()->HasAnyClassFlags(CLASS_Native)))
                return Defaults;
        }
        return nullptr;
    }

    template <typename T> static const FOrbitBlueprintFunction* FindEntry(const T* Instance, int32 Slot)
    {
        if (!IsInGameThread())
            return nullptr;
        const auto* Defaults = FindDefaults(Instance);
        if (!Defaults)
            return nullptr;
        const auto& Functions = Layout(Defaults).ManagedFunctionSlots;
        return Functions.IsValidIndex(Slot) ? &Functions[Slot] : nullptr;
    }

    template <typename T> static const FProperty* FindManagedField(const T* Defaults, FName Name)
    {
        // Slots are flattened, but inherited properties live on the declaring class. Stop at
        // the native root and let the editor cache track each declaring class's field serial.
        for (UClass* Type = Defaults->GetClass(); Type && !Type->HasAnyClassFlags(CLASS_Native);
             Type = Type->GetSuperClass())
            if (const FProperty* Field = FOrbitScriptBuffer::FindDeclaredProperty(Type, Name))
                return Field;
        return nullptr;
    }

    template <typename T>
    static const FProperty* FindProperty(const T* Defaults, int32 Slot, bool* OutDefaultComponent = nullptr)
    {
        if (!Defaults)
            return nullptr;
        const auto& Data = Layout(Defaults);
        if (!Data.ManagedPropertySlots.IsValidIndex(Slot))
            return nullptr;
        if constexpr (std::is_base_of_v<AActor, T>)
        {
            // Only the initial binding may fetch SCS slots. Ordinary component references keep
            // their usual live transfer path, even when both properties have the same UE class.
            if (Slot >= Data.ManagedPropertySlots.Num() - Data.ManagedDefaultComponentCount)
            {
                if (!OutDefaultComponent)
                    return nullptr;
                *OutDefaultComponent = true;
            }
        }
#if !WITH_EDITORONLY_DATA
        if (IsInGameThread())
        {
            auto& Properties = Data.CookedProperties;
            if (Properties.IsEmpty())
                Properties.SetNumZeroed(Data.ManagedPropertySlots.Num());
            auto& Field = Properties[Slot];
            if (!Field)
                Field = FindManagedField(Defaults, Data.ManagedPropertySlots[Slot]);
            return Field;
        }
#endif
        return FindManagedField(Defaults, Data.ManagedPropertySlots[Slot]);
    }

    static bool IsVisibleInstanceOnly(const FProperty* Field)
    {
        return Field->HasAllPropertyFlags(CPF_Edit | CPF_EditConst | CPF_DisableEditOnTemplate |
                                          CPF_BlueprintVisible | CPF_BlueprintReadOnly) &&
               !Field->HasAnyPropertyFlags(CPF_DisableEditOnInstance);
    }

    static void MarkReplicationDirty(UObject* Instance, const FProperty* Field)
    {
        // Direct reflection writes bypass the K2 assignment node, including its push-model notification.
        if (Field->HasAnyPropertyFlags(CPF_Net))
            UNetPushModelHelpers::MarkPropertyDirtyFromRepIndex(Instance, Field->RepIndex, Field->GetFName());
    }

    static bool CanWrite(const FProperty* Field)
    {
        // Replicated and VisibleInstanceOnly managed slots always have live C# setters.
        // Other BlueprintReadOnly settings are immutable initialization snapshots.
        return !Field->HasAnyPropertyFlags(CPF_BlueprintReadOnly) || IsVisibleInstanceOnly(Field) ||
               Field->HasAnyPropertyFlags(CPF_Net);
    }

    static int32 ReadProperty(const UObject* Instance, const FProperty* Property, uint64& Out);
    static int32 WriteProperty(UObject* Instance, const FProperty* Property, uint32 Bits);
    static int32 TransferProperty(UObject* Instance, const FProperty* Field,
                                  const TMap<FName, FOrbitBlueprintEnum>& Enums, int32 Kind, void* Data, int32 Count,
                                  bool bWrite);
    static int32 InvokeBlueprintEvent(UObject* Instance, const FOrbitBlueprintFunction& Entry, int32 Argument, int32& Out);
    static int32 InvokeBlueprintFrame(UObject* Instance, const FOrbitBlueprintFunction& Entry, FOrbitCallFrame& Frame);
    static int32 Broadcast(UObject* Instance, const FOrbitBlueprintFunction& Entry, const FOrbitCallFrame& Frame);
    static bool TryDispatchFrame(UObject* Instance, const TArray<FOrbitBlueprintFunction>& Functions, FName Method,
                                 const TArray<FOrbitBlueprintValue>& Inputs, FOrbitBlueprintPacket& Packet,
                                 TFunctionRef<int32(int32, FOrbitCallFrame&)> CallManaged);
};
