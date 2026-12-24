#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameModeBase.h"
#include "PowerLab.generated.h"

class UStaticMeshComponent;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPhysicsHandleComponent;
class USoundBase;
class UBoxComponent;
class AShiftPlayer;

UCLASS(Blueprintable)
class AShiftGameMode : public AGameModeBase
{
    GENERATED_BODY()
  public:
    AShiftGameMode();
    virtual void StartPlay() override;
};

UCLASS(Blueprintable)
class APowerLab : public AActor
{
    GENERATED_BODY()
  public:
    APowerLab();
    virtual void BeginPlay() override;
    virtual void OnConstruction(const FTransform &Transform) override;
    virtual void Tick(float Dt) override;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Power Shift",
              meta = (ClampMin = "150", ClampMax = "450"))
    float Reach = 280.f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Power Shift")
    TSubclassOf<AActor> RulesClass;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Power Shift")
    TSubclassOf<AActor> GateClass;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Power Shift",
              meta = (ClampMin = "0.0", ClampMax = "3.0"))
    float LightScale = 1.f;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Power Shift")
    int32 Flags = 0;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Power Shift")
    TObjectPtr<AActor> Logic;
    UFUNCTION(BlueprintImplementableEvent, Category = "Power Shift")
    void OnCircuitChanged(int32 PreviousState, int32 CurrentState);
    UFUNCTION(BlueprintCallable, Category = "Power Shift")
    void RestartChamber() { bRequestReset = true; }

  private:
    UPROPERTY()
    TObjectPtr<UPhysicsHandleComponent> Handle;
    UPROPERTY()
    TObjectPtr<AShiftPlayer> Player;
    UPROPERTY()
    TObjectPtr<UStaticMesh> UnitCube;
    UPROPERTY()
    TObjectPtr<UStaticMesh> UnitCylinder;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> Surface;
    UPROPERTY()
    TMap<FName, TObjectPtr<USoundBase>> Samples;
    UPROPERTY(Transient)
    TMap<FString, TObjectPtr<UMaterialInstanceDynamic>> Palette;

    // Owned scene components are reconstructed with the lab, never serialized as level content.
    TMap<FString, UInstancedStaticMeshComponent *> Batches;
    struct FGate
    {
        USceneComponent *Root = nullptr;
        AActor *Motor = nullptr;
        FVector Base = FVector::ZeroVector;
        float Travel = 0;
        bool bRising = false;
    };
    FGate Gates[4];
    UStaticMeshComponent *Cube = nullptr;
    USceneComponent *Caps[2]{};
    UBoxComponent *Buttons[2]{};
    USceneComponent *Pad = nullptr;
    TArray<UStaticMeshComponent *> Indicators[4];
    TArray<UStaticMeshComponent *> Cables[3];
    TArray<UStaticMeshComponent *> Corners;
    FVector PlaceAt = FVector::ZeroVector;
    float ResetTime = 0, HintTime = 0, Age = 0, CabinetHint = 0;
    float Pulse[2]{};
    int32 ExitCount = 0;
    bool bHintWasLit = false;
    bool bLastAligned = false;
    bool bRequestReset = false, bSeated = false, bBlocked = false, bHasMoved = false, bStarted = false;
    bool bBindingError = false;
    bool bReplay = false, bBeginWalk = false, bUsePressed = false, bWaitingPatch = false;
    int32 Step = 0;
    float StepTime = 0.f;
    void Walkthrough(float Dt);
    void Snapshot(const FString &Id);
    void Generate();
    void BuildArchitecture();
    void BuildDevices();
    void BuildGate(int32 I, FVector Base);
    void BuildSwitch(int32 I, FVector P);
    void BuildCrate();
    void Cable(int32 I, FVector A, FVector B);
    void UpdateVisuals(int32 Old, float Dt, bool bReset);
    void UpdateGate(int32 I, bool bOpen, float Dt, bool bReset);
    void Sound(FName Name, float Pitch = 1.f);
    void RespawnCrate();
    int32 CheckInteraction(bool bUse, int32 &Inputs);
    void ApplyGrab(int32 Inputs, int32 Old);
    void Carry();
    UMaterialInstanceDynamic *Finish(FLinearColor Color, float Glow = 0.f);
    void Shape(bool bCylinder, FVector P, FVector Size, FLinearColor Color, bool Solid, float Glow,
               FRotator Rotation);
    void Box(FVector P, FVector Size, FLinearColor Color, bool Solid = false, float Glow = 0.f,
             FRotator Rotation = FRotator::ZeroRotator);
    void Cyl(FVector P, FVector Size, FLinearColor Color, bool Solid = false, float Glow = 0.f,
             FRotator Rotation = FRotator::ZeroRotator);
    void Label(FVector P, float Yaw, const FString &Text, float Height, FLinearColor Color);
    void Light(FVector P, FLinearColor Color, float Intensity, float Radius);
    USceneComponent *Pivot(FVector P, FRotator Rotation = FRotator::ZeroRotator);
    UStaticMeshComponent *Part(USceneComponent *Parent, FVector P, FVector Size, FLinearColor Color,
                               bool Solid = false, float Glow = 0.f, FRotator Rotation = FRotator::ZeroRotator,
                               bool bCylinder = false);
    template <class T> T *Element(USceneComponent *Parent, FVector Offset);
};
