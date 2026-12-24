#pragma once

#include "CoreMinimal.h"
#include "OrbitManagedActor.h"
#include "OrbitScriptComponent.h"
#include "OrbitBlueprintComponent.generated.h"

UCLASS(Abstract, Blueprintable, BlueprintType, ClassGroup = (Orbit), meta = (BlueprintSpawnableComponent))
class ORBITBRIDGE_API UOrbitBlueprintComponent : public UOrbitScriptComponent
{
    GENERATED_BODY()

  public:
    void ConfigureScript(const FString& Name, uint64 Schema, const TArray<FName>& Slots,
                         const TArray<FOrbitBlueprintFunction>& Functions,
                         const TMap<FName, FOrbitBlueprintEnum>& Enums, UClass* DeclaringClass = nullptr);
    const FString& GetManagedName() const;
    uint64 GetManagedSchema() const;
    virtual const TCHAR* OrbitComponentType() const override { return *GetManagedName(); }

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    int32 DispatchManagedFunction(FName Method, int32 Argument);

    UFUNCTION(BlueprintCallable, Category = "C#",
              meta = (BlueprintInternalUseOnly = "true", AutoCreateRefTerm = "Inputs"))
    FOrbitBlueprintPacket DispatchManagedFrame(FName Method, const TArray<FOrbitBlueprintValue>& Inputs);

    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const override;
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) override;
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite) override;

  protected:
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out) override;
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame) override;

  private:
    friend struct FOrbitBlueprintBinding;
    virtual const FString& ScriptName() const override { return GetManagedName(); }

    UPROPERTY()
    TObjectPtr<UClass> ManagedDeclaringClass;

    UPROPERTY()
    FString ManagedClassName;

    UPROPERTY()
    uint64 ManagedSchema = 0;

    UPROPERTY()
    TArray<FName> ManagedPropertySlots;

#if !WITH_EDITORONLY_DATA
    mutable TArray<const FProperty*> CookedProperties;
#endif

    UPROPERTY()
    TMap<FName, FOrbitBlueprintEnum> ManagedPropertyEnums;

    UPROPERTY()
    TArray<FOrbitBlueprintFunction> ManagedFunctionSlots;
};

UCLASS(Abstract, Blueprintable, BlueprintType, ClassGroup = (Orbit), meta = (BlueprintSpawnableComponent))
class ORBITBRIDGE_API UOrbitBlueprintSceneComponent : public UOrbitScriptSceneComponent
{
    GENERATED_BODY()

  public:
    void ConfigureScript(const FString& Name, uint64 Schema, const TArray<FName>& Slots,
                         const TArray<FOrbitBlueprintFunction>& Functions,
                         const TMap<FName, FOrbitBlueprintEnum>& Enums, UClass* DeclaringClass = nullptr);
    const FString& GetManagedName() const;
    uint64 GetManagedSchema() const;
    virtual const TCHAR* OrbitComponentType() const override { return *GetManagedName(); }

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    int32 DispatchManagedFunction(FName Method, int32 Argument);

    UFUNCTION(BlueprintCallable, Category = "C#",
              meta = (BlueprintInternalUseOnly = "true", AutoCreateRefTerm = "Inputs"))
    FOrbitBlueprintPacket DispatchManagedFrame(FName Method, const TArray<FOrbitBlueprintValue>& Inputs);

    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const override;
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) override;
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite) override;

  protected:
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out) override;
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame) override;

  private:
    friend struct FOrbitBlueprintBinding;
    virtual const FString& ScriptName() const override { return GetManagedName(); }

    UPROPERTY()
    TObjectPtr<UClass> ManagedDeclaringClass;

    UPROPERTY()
    FString ManagedClassName;

    UPROPERTY()
    uint64 ManagedSchema = 0;

    UPROPERTY()
    TArray<FName> ManagedPropertySlots;

#if !WITH_EDITORONLY_DATA
    mutable TArray<const FProperty*> CookedProperties;
#endif

    UPROPERTY()
    TMap<FName, FOrbitBlueprintEnum> ManagedPropertyEnums;

    UPROPERTY()
    TArray<FOrbitBlueprintFunction> ManagedFunctionSlots;
};
