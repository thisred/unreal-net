#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraActor.h"
#include "Engine/StaticMeshActor.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "OrbitBlueprintCalls.h"
#include "OrbitComponentReference.h"
#include "UObject/Interface.h"
#include "OrbitManagedActor.generated.h"

class AGameModeBase;
class UOrbitScriptComponent;
struct FOrbitCallFrame;

UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UOrbitManagedOwner : public UInterface
{
    GENERATED_BODY()
};

// Generated actor classes share one dispatch contract while retaining their native UE parent.
class ORBITBRIDGE_API IOrbitManagedOwner
{
    GENERATED_BODY()

  public:
    int32 CallParentDamage(uint32 ScriptId, float Amount, float& Out);
    bool SetNetworkObject(UObject* Object, bool bRegister);

  protected:
    static UOrbitScriptComponent* CreateOrbitScriptBridge(AActor& Owner, FName RootName = TEXT("OrbitRoot"));
    void SetScriptType(const TCHAR* ManagedType);
    void SetScriptTickGroup(ETickingGroup Group);
    void NotifyScriptReplication(int32 Index);
    void NotifyScriptReplication(int32 Index, TFunction<void()> Callback);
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
    friend class FOrbitComponentBinding;
    friend struct FOrbitScriptBuffer;
    virtual UOrbitScriptComponent* GetOrbitScriptBridge() const = 0;
    virtual float InvokeOrbitParentDamage(float Amount, const FDamageEvent& Event, AController* InstigatorController,
                                          AActor* Causer) = 0;

    struct FDamageCall;
    FDamageCall* ActiveDamage = nullptr;
};

UCLASS(Abstract, Blueprintable, BlueprintType)
class ORBITBRIDGE_API AOrbitManagedActor : public AActor, public IOrbitManagedOwner
{
    GENERATED_BODY()

  public:
    AOrbitManagedActor();

  protected:
    explicit AOrbitManagedActor(FName RootName);

  private:
    virtual UOrbitScriptComponent* GetOrbitScriptBridge() const override final { return ScriptBridge.Get(); }
    virtual float InvokeOrbitParentDamage(float Amount, const FDamageEvent& Event, AController* InstigatorController,
                                          AActor* Causer) override final;

    UPROPERTY()
    TObjectPtr<UOrbitScriptComponent> ScriptBridge;
};

UCLASS(Abstract, Blueprintable, BlueprintType)
class ORBITBRIDGE_API AOrbitManagedPawn : public APawn, public IOrbitManagedOwner
{
    GENERATED_BODY()

  public:
    AOrbitManagedPawn();

  protected:
    explicit AOrbitManagedPawn(FName RootName);

  private:
    virtual UOrbitScriptComponent* GetOrbitScriptBridge() const override final { return ScriptBridge.Get(); }
    virtual float InvokeOrbitParentDamage(float Amount, const FDamageEvent& Event, AController* InstigatorController,
                                          AActor* Causer) override final;

    UPROPERTY()
    TObjectPtr<UOrbitScriptComponent> ScriptBridge;
};

UCLASS(Abstract, Blueprintable, BlueprintType)
class ORBITBRIDGE_API AOrbitManagedCharacter : public ACharacter, public IOrbitManagedOwner
{
    GENERATED_BODY()

  public:
    AOrbitManagedCharacter();

  private:
    virtual UOrbitScriptComponent* GetOrbitScriptBridge() const override final { return ScriptBridge.Get(); }
    virtual float InvokeOrbitParentDamage(float Amount, const FDamageEvent& Event, AController* InstigatorController,
                                          AActor* Causer) override final;

    UPROPERTY()
    TObjectPtr<UOrbitScriptComponent> ScriptBridge;
};

UCLASS(Abstract, Blueprintable, BlueprintType)
class ORBITBRIDGE_API AOrbitManagedPlayerController : public APlayerController, public IOrbitManagedOwner
{
    GENERATED_BODY()

  public:
    AOrbitManagedPlayerController();

  private:
    virtual UOrbitScriptComponent* GetOrbitScriptBridge() const override final { return ScriptBridge.Get(); }
    virtual float InvokeOrbitParentDamage(float Amount, const FDamageEvent& Event, AController* InstigatorController,
                                          AActor* Causer) override final;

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
    bool bRepNotify = false;

    UPROPERTY()
    FName Result;

    UPROPERTY()
    FOrbitBlueprintEnum ResultEnum;

    UPROPERTY()
    TObjectPtr<UScriptStruct> ResultStructure;

    UPROPERTY()
    TObjectPtr<UClass> ResultReferenceClass;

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
    AOrbitBlueprintActor();
    void ConfigureScript(const FString& Name, uint64 Schema, const TArray<FName>& Slots,
                         const TArray<FOrbitBlueprintFunction>& Functions,
                         const TMap<FName, FOrbitBlueprintEnum>& Enums, UClass* DeclaringClass = nullptr,
                         int32 DefaultComponentCount = 0, bool bDispatchDamage = false);
    const FString& GetManagedName() const;
    uint64 GetManagedSchema() const;
    virtual float TakeDamage(float Amount, const FDamageEvent& Event, AController* InstigatorController,
                             AActor* Causer) override;

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    int32 DispatchManagedFunction(FName Method, int32 Argument);

    UFUNCTION(BlueprintCallable, Category = "C#",
              meta = (BlueprintInternalUseOnly = "true", AutoCreateRefTerm = "Inputs"))
    FOrbitBlueprintPacket DispatchManagedFrame(FName Method, const TArray<FOrbitBlueprintValue>& Inputs);

  protected:
    explicit AOrbitBlueprintActor(FName RootName);
    virtual void PostInitializeComponents() override;
#if WITH_EDITOR
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void BeginPlay() override;
#endif
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite) override;
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out) override;
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame) override;
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const override;
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) override;

  private:
    friend struct FOrbitBlueprintBinding;

    UPROPERTY()
    bool bOrbitManagedDamage = false;

    UPROPERTY()
    TObjectPtr<UClass> ManagedDeclaringClass;

    UPROPERTY()
    FString ManagedClassName;

    UPROPERTY()
    uint64 ManagedSchema = 0;

    UPROPERTY()
    TArray<FName> ManagedPropertySlots;

    // The tail of the flattened slot list binds SCS components, including inherited nodes.
    UPROPERTY()
    int32 ManagedDefaultComponentCount = 0;

#if !WITH_EDITORONLY_DATA
    // Only the generated parent CDO populates this table. Cooked classes cannot be recompiled by Kismet.
    mutable TArray<const FProperty*> CookedProperties;
#endif

    UPROPERTY()
    TMap<FName, FOrbitBlueprintEnum> ManagedPropertyEnums;

    UPROPERTY()
    TArray<FOrbitBlueprintFunction> ManagedFunctionSlots;
};

// A Blueprint with an explicit C# scene root must enter SCS construction without a native root.
UCLASS(Abstract, Blueprintable, BlueprintType)
class ORBITBRIDGE_API AOrbitBlueprintRootActor : public AOrbitBlueprintActor
{
    GENERATED_BODY()

  public:
    AOrbitBlueprintRootActor();
};

// UE requires a reflected dispatch function on each native player parent. They share the
// serialized layout, while existing Actor Blueprints keep their original top-level fields.
USTRUCT()
struct ORBITBRIDGE_API FOrbitBlueprintPlayerLayout
{
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<UClass> ManagedDeclaringClass;

    UPROPERTY()
    FString ManagedClassName;

    UPROPERTY()
    uint64 ManagedSchema = 0;

    UPROPERTY()
    TArray<FName> ManagedPropertySlots;

    UPROPERTY()
    int32 ManagedDefaultComponentCount = 0;

    UPROPERTY()
    TMap<FName, FOrbitBlueprintEnum> ManagedPropertyEnums;

    UPROPERTY()
    TArray<FOrbitBlueprintFunction> ManagedFunctionSlots;

#if !WITH_EDITORONLY_DATA
    mutable TArray<const FProperty*> CookedProperties;
#endif
};

// Keep the engine-owned scene roots. UHT requires each unrelated parent to
// declare its K2 dispatch functions, while the forwarding code is shared.
UCLASS(Abstract, Blueprintable, BlueprintType)
class ORBITBRIDGE_API AOrbitBlueprintCameraActor : public ACameraActor, public IOrbitManagedOwner
{
    GENERATED_BODY()

  public:
    AOrbitBlueprintCameraActor();
    void ConfigureScript(const FString& Name, uint64 Schema, const TArray<FName>& Slots,
                         const TArray<FOrbitBlueprintFunction>& Functions,
                         const TMap<FName, FOrbitBlueprintEnum>& Enums, UClass* DeclaringClass = nullptr,
                         int32 DefaultComponentCount = 0, bool bDispatchDamage = false);
    const FString& GetManagedName() const;
    uint64 GetManagedSchema() const;
    virtual float TakeDamage(float Amount, const FDamageEvent& Event, AController* InstigatorController,
                             AActor* Causer) override;

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    int32 DispatchManagedFunction(FName Method, int32 Argument);

    UFUNCTION(BlueprintCallable, Category = "C#",
              meta = (BlueprintInternalUseOnly = "true", AutoCreateRefTerm = "Inputs"))
    FOrbitBlueprintPacket DispatchManagedFrame(FName Method, const TArray<FOrbitBlueprintValue>& Inputs);

  protected:
    virtual void PostInitializeComponents() override;
#if WITH_EDITOR
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void BeginPlay() override;
#endif
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite) override;
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out) override;
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame) override;
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const override;
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) override;

  private:
    friend struct FOrbitBlueprintBinding;
    virtual UOrbitScriptComponent* GetOrbitScriptBridge() const override final { return ScriptBridge.Get(); }
    virtual float InvokeOrbitParentDamage(float Amount, const FDamageEvent& Event, AController* Controller,
                                         AActor* Causer) override final;

    UPROPERTY()
    TObjectPtr<UOrbitScriptComponent> ScriptBridge;

    UPROPERTY()
    bool bOrbitManagedDamage = false;

    UPROPERTY()
    FOrbitBlueprintPlayerLayout ManagedPlayerLayout;
};

UCLASS(Abstract, Blueprintable, BlueprintType)
class ORBITBRIDGE_API AOrbitBlueprintStaticMeshActor : public AStaticMeshActor, public IOrbitManagedOwner
{
    GENERATED_BODY()

  public:
    AOrbitBlueprintStaticMeshActor();
    void ConfigureScript(const FString& Name, uint64 Schema, const TArray<FName>& Slots,
                         const TArray<FOrbitBlueprintFunction>& Functions,
                         const TMap<FName, FOrbitBlueprintEnum>& Enums, UClass* DeclaringClass = nullptr,
                         int32 DefaultComponentCount = 0, bool bDispatchDamage = false);
    const FString& GetManagedName() const;
    uint64 GetManagedSchema() const;
    virtual float TakeDamage(float Amount, const FDamageEvent& Event, AController* InstigatorController,
                             AActor* Causer) override;

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    int32 DispatchManagedFunction(FName Method, int32 Argument);

    UFUNCTION(BlueprintCallable, Category = "C#",
              meta = (BlueprintInternalUseOnly = "true", AutoCreateRefTerm = "Inputs"))
    FOrbitBlueprintPacket DispatchManagedFrame(FName Method, const TArray<FOrbitBlueprintValue>& Inputs);

  protected:
    virtual void PostInitializeComponents() override;
#if WITH_EDITOR
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void BeginPlay() override;
#endif
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite) override;
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out) override;
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame) override;
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const override;
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) override;

  private:
    friend struct FOrbitBlueprintBinding;
    virtual UOrbitScriptComponent* GetOrbitScriptBridge() const override final { return ScriptBridge.Get(); }
    virtual float InvokeOrbitParentDamage(float Amount, const FDamageEvent& Event, AController* Controller,
                                         AActor* Causer) override final;

    UPROPERTY()
    TObjectPtr<UOrbitScriptComponent> ScriptBridge;

    UPROPERTY()
    bool bOrbitManagedDamage = false;

    UPROPERTY()
    FOrbitBlueprintPlayerLayout ManagedPlayerLayout;
};

UCLASS(Abstract, Blueprintable, BlueprintType)
class ORBITBRIDGE_API AOrbitBlueprintPawn : public AOrbitManagedPawn
{
    GENERATED_BODY()

  public:
    void ConfigureScript(const FString& Name, uint64 Schema, const TArray<FName>& Slots,
                         const TArray<FOrbitBlueprintFunction>& Functions,
                         const TMap<FName, FOrbitBlueprintEnum>& Enums, UClass* DeclaringClass = nullptr,
                         int32 DefaultComponentCount = 0, bool bDispatchDamage = false);
    const FString& GetManagedName() const;
    uint64 GetManagedSchema() const;
    virtual float TakeDamage(float Amount, const FDamageEvent& Event, AController* InstigatorController,
                             AActor* Causer) override;

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    int32 DispatchManagedFunction(FName Method, int32 Argument);

    UFUNCTION(BlueprintCallable, Category = "C#",
              meta = (BlueprintInternalUseOnly = "true", AutoCreateRefTerm = "Inputs"))
    FOrbitBlueprintPacket DispatchManagedFrame(FName Method, const TArray<FOrbitBlueprintValue>& Inputs);

  protected:
    virtual void PostInitializeComponents() override;
#if WITH_EDITOR
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void BeginPlay() override;
#endif
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite) override;
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out) override;
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame) override;
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const override;
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) override;

  private:
    friend struct FOrbitBlueprintBinding;

    UPROPERTY()
    bool bOrbitManagedDamage = false;

    UPROPERTY()
    FOrbitBlueprintPlayerLayout ManagedPlayerLayout;
};

UCLASS(Abstract, Blueprintable, BlueprintType)
class ORBITBRIDGE_API AOrbitBlueprintCharacter : public AOrbitManagedCharacter
{
    GENERATED_BODY()

  public:
    void ConfigureScript(const FString& Name, uint64 Schema, const TArray<FName>& Slots,
                         const TArray<FOrbitBlueprintFunction>& Functions,
                         const TMap<FName, FOrbitBlueprintEnum>& Enums, UClass* DeclaringClass = nullptr,
                         int32 DefaultComponentCount = 0, bool bDispatchDamage = false);
    const FString& GetManagedName() const;
    uint64 GetManagedSchema() const;
    virtual float TakeDamage(float Amount, const FDamageEvent& Event, AController* InstigatorController,
                             AActor* Causer) override;

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    int32 DispatchManagedFunction(FName Method, int32 Argument);

    UFUNCTION(BlueprintCallable, Category = "C#",
              meta = (BlueprintInternalUseOnly = "true", AutoCreateRefTerm = "Inputs"))
    FOrbitBlueprintPacket DispatchManagedFrame(FName Method, const TArray<FOrbitBlueprintValue>& Inputs);

  protected:
    virtual void PostInitializeComponents() override;
#if WITH_EDITOR
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void BeginPlay() override;
#endif
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite) override;
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out) override;
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame) override;
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const override;
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) override;

  private:
    friend struct FOrbitBlueprintBinding;

    UPROPERTY()
    bool bOrbitManagedDamage = false;

    UPROPERTY()
    FOrbitBlueprintPlayerLayout ManagedPlayerLayout;
};

UCLASS(Abstract, Blueprintable, BlueprintType)
class ORBITBRIDGE_API AOrbitBlueprintPlayerController : public AOrbitManagedPlayerController
{
    GENERATED_BODY()

  public:
    void ConfigureScript(const FString& Name, uint64 Schema, const TArray<FName>& Slots,
                         const TArray<FOrbitBlueprintFunction>& Functions,
                         const TMap<FName, FOrbitBlueprintEnum>& Enums, UClass* DeclaringClass = nullptr,
                         int32 DefaultComponentCount = 0, bool bDispatchDamage = false);
    const FString& GetManagedName() const;
    uint64 GetManagedSchema() const;
    virtual float TakeDamage(float Amount, const FDamageEvent& Event, AController* InstigatorController,
                             AActor* Causer) override;

    UFUNCTION(BlueprintCallable, Category = "C#", meta = (BlueprintInternalUseOnly = "true"))
    int32 DispatchManagedFunction(FName Method, int32 Argument);

    UFUNCTION(BlueprintCallable, Category = "C#",
              meta = (BlueprintInternalUseOnly = "true", AutoCreateRefTerm = "Inputs"))
    FOrbitBlueprintPacket DispatchManagedFrame(FName Method, const TArray<FOrbitBlueprintValue>& Inputs);

  protected:
    virtual void PostInitializeComponents() override;
#if WITH_EDITOR
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void BeginPlay() override;
#endif
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite) override;
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out) override;
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame) override;
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const override;
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) override;

  private:
    friend struct FOrbitBlueprintBinding;

    UPROPERTY()
    bool bOrbitManagedDamage = false;

    UPROPERTY()
    FOrbitBlueprintPlayerLayout ManagedPlayerLayout;
};

template <typename TObject, typename TVisitor>
bool VisitOrbitBlueprintActor(TObject* Object, TVisitor&& Visit)
{
    if (auto* Host = Cast<AOrbitBlueprintActor>(Object))
        return Visit(Host);
    if (auto* Host = Cast<AOrbitBlueprintCameraActor>(Object))
        return Visit(Host);
    if (auto* Host = Cast<AOrbitBlueprintStaticMeshActor>(Object))
        return Visit(Host);
    if (auto* Host = Cast<AOrbitBlueprintPawn>(Object))
        return Visit(Host);
    if (auto* Host = Cast<AOrbitBlueprintCharacter>(Object))
        return Visit(Host);
    if (auto* Host = Cast<AOrbitBlueprintPlayerController>(Object))
        return Visit(Host);
    return false;
}

namespace OrbitNative
{
ORBITBRIDGE_API void ConfigurePlayerDefaults(AGameModeBase& Mode, const FString& NativePawn,
                                             const FString& NativeController, FString& Error);
}
