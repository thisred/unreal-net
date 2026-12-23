#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "OrbitMode.generated.h"

class AMonster;
class UDamageType;
class UOrbitPanel;

UCLASS()
class AOrbitMode final : public AGameModeBase
{
    GENERATED_BODY()

  public:
    AOrbitMode();
    virtual void BeginPlay() override;

  private:
    UOrbitPanel* ShowPanel();
    void RunMonsterProbe();
    bool SampleMonsterEvents();
    bool SampleLoot(AMonster& Monster, AActor& Source, bool bArmored, FString& Rows);

    UFUNCTION()
    void RecordLoot(int32 Total);

    UFUNCTION()
    void RecordParentDamage(AActor* DamagedActor, float Damage, const UDamageType* DamageType,
                            AController* EventInstigator, AActor* DamageCauser);

    FString MonsterProbeDir;
    TArray<TWeakObjectPtr<AMonster>> Monsters;
    TWeakObjectPtr<AMonster> NativeProbe;
    TWeakObjectPtr<AMonster> ArmoredProbe;
    TWeakObjectPtr<AActor> DamageVictim;
    TWeakObjectPtr<AActor> DamageSource;
    float ParentDamage = 0.f;
    int32 ParentCalls = 0;
    int32 LootCalls = 0;
    int32 LootTotal = 0;
    TWeakObjectPtr<UOrbitPanel> ProbePanel;
    int32 MonsterStep = -1;
};
