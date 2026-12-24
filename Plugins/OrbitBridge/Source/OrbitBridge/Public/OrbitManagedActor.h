#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrbitBlueprintCalls.h"
#include "OrbitComponentReference.h"
#include "OrbitManagedActor.generated.h"

class UOrbitScriptComponent;
struct FOrbitCallFrame;

UCLASS(Abstract, Blueprintable, BlueprintType)
class ORBITBRIDGE_API AOrbitManagedActor : public AActor
{
    GENERATED_BODY()

  public:
    AOrbitManagedActor();
    int32 CallParentDamage(uint32 ScriptId, float Amount, float& Out);

  protected:
    void SetScriptType(const TCHAR* ManagedType);
    int32 CallScriptFunction(int32 Index, int32 Value);
    int32 CallScriptFrame(int32 Index, FOrbitCallFrame& Frame);
    void PreserveScriptFailure(int32 Error);
    int32 ReadReference(const FOrbitComponentReference& Reference, uint64& Out) const;
    int32 ReadDefaultComponent(UActorComponent* Component, uint64& Out) const;
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const;
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits);
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite);
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out);
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame);
    float DispatchManagedDamage(float Amount, const FDamageEvent& Event, AController* Controller, AActor* Causer);

  private:
    friend class UOrbitScriptComponent;
    struct FDamageCall;
    FDamageCall* ActiveDamage = nullptr;

    UPROPERTY()
    TObjectPtr<UOrbitScriptComponent> ScriptBridge;
};

USTRUCT()
struct ORBITBRIDGE_API FOrbitBlueprintFunction
{
    GENERATED_BODY()

    UPROPERTY()
    FName Name;

    UPROPERTY()
    FName Argument;

    UPROPERTY()
    bool bReturnsInt = false;

    UPROPERTY()
    bool bEvent = false;

    UPROPERTY()
    bool bDispatch = false;

    UPROPERTY()
    FName Result;

    UPROPERTY()
    FOrbitBlueprintEnum ResultEnum;

    UPROPERTY()
    TObjectPtr<UScriptStruct> ResultStructure;

    UPROPERTY()
    bool bDelegate = false;

    UPROPERTY()
    TArray<FOrbitBlueprintParameter> Parameters;

    bool Matches(const UFunction* Function) const;
    bool MatchesFrame(const UFunction* Function, TArrayView<const FProperty*> Fields = {}) const;
    bool MatchesDelegate(const FMulticastDelegateProperty* Property) const;
};

UCLASS(Abstract, Blueprintable, BlueprintType)
class ORBITBRIDGE_API AOrbitBlueprintActor : public AOrbitManagedActor
{
    GENERATED_BODY()

  public:
    void ConfigureScript(const FString& Name, uint64 Schema, const TArray<FName>& Slots,
                         const TArray<FOrbitBlueprintFunction>& Functions,
                         const TMap<FName, FOrbitBlueprintEnum>& Enums);
    const FString& GetManagedName() const;
    uint64 GetManagedSchema() const;

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    int32 DispatchManagedFunction(FName Method, int32 Argument);

    UFUNCTION(BlueprintCallable, Category = "C#",
              meta = (BlueprintInternalUseOnly = "true", AutoCreateRefTerm = "Inputs"))
    FOrbitBlueprintPacket DispatchManagedFrame(FName Method, const TArray<FOrbitBlueprintValue>& Inputs);

  protected:
    virtual void PostInitializeComponents() override;
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite) override;
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out) override;
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame) override;
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const override;
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) override;

  private:
    const AOrbitBlueprintActor* FindScriptDefaults() const;
    bool TryDispatchFrame(FName Method, const TArray<FOrbitBlueprintValue>& Inputs, FOrbitBlueprintPacket& Packet);
    int32 Broadcast(const FOrbitBlueprintFunction& Entry, const FOrbitCallFrame& Frame);
    const FProperty* FindScriptProperty(int32 Slot) const;

    UPROPERTY()
    FString ManagedClassName;

    UPROPERTY()
    uint64 ManagedSchema = 0;

    UPROPERTY()
    TArray<FName> ManagedPropertySlots;

#if !WITH_EDITORONLY_DATA
    // Only the generated parent CDO populates this table. Cooked classes cannot be recompiled by Kismet.
    mutable TArray<const FProperty*> CookedProperties;
#endif

    UPROPERTY()
    TMap<FName, FOrbitBlueprintEnum> ManagedPropertyEnums;

    UPROPERTY()
    TArray<FOrbitBlueprintFunction> ManagedFunctionSlots;
};
