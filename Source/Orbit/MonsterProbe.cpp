#include "OrbitMode.h"

#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Engine/DamageEvents.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "OrbitBridge.h"
#include "OrbitPanel.h"
#include "OrbitScriptTypes.h"
#include "TimerManager.h"
#include "UObject/EnumProperty.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectArray.h"
#include "UObject/UnrealType.h"
#include "UnrealClient.h"

namespace
{
enum EMonsterStep
{
    Prepare = -1,
    Mounted,
    HitV1,
    LoadV2,
    HitV2,
    RestoreV1,
    HitRestored,
    Reopened,
    Survived
};

bool PrepareMonsters(UWorld* World, TArray<TWeakObjectPtr<AMonster>>& Monsters)
{
    AMonster* Placed = nullptr;
    AMonster* Managed = nullptr;
    for (TActorIterator<AMonster> It(World); It; ++It)
    {
        if (!Placed && It->ActorHasTag(TEXT("OrbitPlacedMonster")) &&
            It->GetClass()->GetSuperClass() == AMonster::StaticClass())
            Placed = *It;
        else if (!Managed && It->GetClass() == AMonster::StaticClass())
            Managed = *It;
        else
            return false;
    }
    if (!Placed || !Managed)
        return false;
    AMonster* Spawned = World->SpawnActor<AMonster>(Placed->GetClass(), FVector(450, 100, 0), FRotator::ZeroRotator);
    if (!IsValid(Spawned))
        return false;
    Monsters.Add(Placed);
    Monsters.Add(Managed);
    Monsters.Add(Spawned);
    return true;
}

int32 WriteAndReadBlueprintHealth(AMonster& Monster, int32 Health)
{
    UFunction* Function = Monster.FindFunction(TEXT("SetAndReadHealth"));
    if (!Function || Function->NumParms != 2 || Function->Script.IsEmpty() ||
        Function->GetOwnerClass() != Monster.GetClass())
        return -1;
    const FIntProperty* Value = FindFProperty<FIntProperty>(Function, TEXT("Value"));
    if (!Value || !Value->HasAnyPropertyFlags(CPF_Parm) || Value->HasAnyPropertyFlags(CPF_OutParm))
        return -1;
    // User-defined K2 functions can expose the result as an output pin rather than a C++ return parameter.
    for (TFieldIterator<FIntProperty> It(Function); It; ++It)
    {
        if (It->HasAnyPropertyFlags(CPF_ReturnParm | CPF_OutParm))
        {
            FStructOnScope Args(Function);
            Value->SetPropertyValue_InContainer(Args.GetStructMemory(), Health);
            Monster.ProcessEvent(Function, Args.GetStructMemory());
            return It->GetPropertyValue_InContainer(Args.GetStructMemory());
        }
    }
    return -1;
}

bool HasLootBindings(UClass* Type)
{
    const auto* Label = FindFProperty<FStrProperty>(Type, TEXT("LootLabel"));
    const auto* Offset = FindFProperty<FStructProperty>(Type, TEXT("LootOffset"));
    const auto* Counts = FindFProperty<FArrayProperty>(Type, TEXT("LootCounts"));
    const auto* Source = FindFProperty<FObjectProperty>(Type, TEXT("LootSource"));
    const auto* Stance = FindFProperty<FEnumProperty>(Type, TEXT("Stance"));
    const FProperty* Fields[] = {Label, Offset, Counts, Source, Stance};
    for (const FProperty* Field : Fields)
    {
        if (!Field || !Field->HasAnyPropertyFlags(CPF_BlueprintVisible) ||
            Field->HasAnyPropertyFlags(CPF_BlueprintReadOnly))
            return false;
    }
    const auto* Changed = FindFProperty<FMulticastDelegateProperty>(Type, TEXT("LootChanged"));
    return Offset->Struct == TBaseStructure<FVector>::Get() && CastField<FIntProperty>(Counts->Inner) &&
           Source->PropertyClass == AActor::StaticClass() && Stance->GetEnum() == StaticEnum<EMonsterStance>() &&
           Changed && Changed->HasAnyPropertyFlags(CPF_BlueprintAssignable) && Changed->SignatureFunction &&
           Changed->SignatureFunction->NumParms == 1 &&
           FindFProperty<FIntProperty>(Changed->SignatureFunction.Get(), TEXT("Total"));
}

FString LootSnapshot(const AMonster& Monster)
{
    const auto& Offset = Monster.LootOffset;
    const FString Counts =
        FString::JoinBy(Monster.LootCounts, TEXT("|"), [](int32 Count) { return FString::FromInt(Count); });
    return FString::Printf(TEXT("%s,%.17g|%.17g|%.17g,%s,%u,%d"), *Monster.LootLabel, Offset.X, Offset.Y, Offset.Z,
                           *Counts, Monster.LootSource ? Monster.LootSource->GetUniqueID() : 0u,
                           static_cast<int32>(Monster.Stance));
}
} // namespace

void AOrbitMode::RecordLoot(int32 Total)
{
    ++LootCalls;
    LootTotal = Total;
}

bool AOrbitMode::SampleLoot(AMonster& Monster, AActor& Source, bool bArmored, FString& Rows)
{
    UFunction* Function = Monster.FindFunction(TEXT("CollectLoot"));
    if (!Function || !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable) || Function->NumParms != 2)
        return false;
    const FIntProperty* Input = FindFProperty<FIntProperty>(Function, TEXT("Bonus"));
    const FIntProperty* Result = CastField<FIntProperty>(Function->GetReturnProperty());
    if (!Input || Input->HasAnyPropertyFlags(CPF_OutParm) || !Result)
        return false;

    const FString Before = LootSnapshot(Monster);
    Monster.LootLabel = TEXT("\u5B9D\u7BB1\U0001F4E6");
    Monster.LootOffset = FVector(1.25, -2.5, 65536.125);
    Monster.LootCounts = {2, 3, 5};
    Monster.LootSource = &Source;
    Monster.Stance = EMonsterStance::Alert;
    const int32 Bonus = bArmored ? 5 : 3;
    FStructOnScope Args(Function);
    Input->SetPropertyValue_InContainer(Args.GetStructMemory(), Bonus);
    LootCalls = 0;
    LootTotal = 0;
    Monster.LootChanged.AddDynamic(this, &AOrbitMode::RecordLoot);
    Monster.ProcessEvent(Function, Args.GetStructMemory());
    Monster.LootChanged.RemoveDynamic(this, &AOrbitMode::RecordLoot);
    const int32 Returned = Result->GetPropertyValue_InContainer(Args.GetStructMemory());
    const uint32 Id = Monster.GetUniqueID();
    Rows += FString::Printf(TEXT("%d,%u,%llu,%s,%u,%d,%s,%u,%d,%s,%d,%d,%d\n"), MonsterStep,
                            FPlatformProcess::GetCurrentProcessId(), static_cast<uint64>(GFrameCounter),
                            bArmored ? TEXT("Armored") : TEXT("Native"), Id,
                            GUObjectArray.AllocateSerialNumber(static_cast<int32>(Id)), *Before, Source.GetUniqueID(),
                            Bonus, *LootSnapshot(Monster), Returned, LootCalls, LootTotal);
    return true;
}

void AOrbitMode::RecordReward(const FString& Display, int32 Total, const TArray<int32>& Rewards)
{
    ++RewardCalls;
    RewardLabel = Display;
    RewardTotal = Total;
    RewardCounts = Rewards;
}

bool AOrbitMode::SampleRewardCall(AMonster& Monster, AActor& Source, bool bArmored, FString& Rows)
{
    UFunction* Function = Monster.FindFunction(TEXT("ResolveLoot"));
    UFunction* Decorate = Monster.FindFunction(TEXT("DecorateLoot"));
    if (!Function || !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable) || Function->NumParms != 7 || !Decorate ||
        bArmored != !Decorate->Script.IsEmpty())
        return false;
    const auto* Label = FindFProperty<FStrProperty>(Function, TEXT("ItemLabel"));
    const auto* Weights = FindFProperty<FStructProperty>(Function, TEXT("Weights"));
    const auto* Actor = FindFProperty<FObjectProperty>(Function, TEXT("SourceActor"));
    const auto* Mode = FindFProperty<FEnumProperty>(Function, TEXT("Mode"));
    const auto* Quantity = FindFProperty<FIntProperty>(Function, TEXT("Quantity"));
    const auto* Rewards = FindFProperty<FArrayProperty>(Function, TEXT("Rewards"));
    const auto* Result = CastField<FStrProperty>(Function->GetReturnProperty());
    if (!Label || !Weights || Weights->Struct != TBaseStructure<FVector>::Get() || !Actor ||
        Actor->PropertyClass != AActor::StaticClass() || !Mode || Mode->GetEnum() != StaticEnum<EMonsterStance>() ||
        !Quantity || !Quantity->HasAllPropertyFlags(CPF_OutParm | CPF_ReferenceParm) || !Rewards ||
        !Rewards->HasAnyPropertyFlags(CPF_OutParm) || Rewards->HasAnyPropertyFlags(CPF_ReferenceParm) ||
        !CastField<FIntProperty>(Rewards->Inner) || !Result)
        return false;

    const FVector InputWeights(2.25, 3.5, 5.125);
    const int32 Initial = bArmored ? 10 : 6;
    FStructOnScope Args(Function);
    void* Data = Args.GetStructMemory();
    Label->SetPropertyValue_InContainer(Data, TEXT("\u5B9D\u7BB1\U0001F4E6"));
    *Weights->ContainerPtrToValuePtr<FVector>(Data) = InputWeights;
    Actor->SetObjectPropertyValue_InContainer(Data, &Source);
    *Mode->ContainerPtrToValuePtr<EMonsterStance>(Data) = EMonsterStance::Alert;
    Quantity->SetPropertyValue_InContainer(Data, Initial);
    RewardCalls = 0;
    Monster.LootResolved.AddDynamic(this, &AOrbitMode::RecordReward);
    Monster.ProcessEvent(Function, Data);
    Monster.LootResolved.RemoveDynamic(this, &AOrbitMode::RecordReward);

    const FString Returned = Result->GetPropertyValue_InContainer(Data);
    const int32 Updated = Quantity->GetPropertyValue_InContainer(Data);
    const auto& Values = *Rewards->ContainerPtrToValuePtr<TArray<int32>>(Data);
    const FString Counts = FString::JoinBy(Values, TEXT("|"), [](int32 Count) { return FString::FromInt(Count); });
    const uint32 Id = Monster.GetUniqueID();
    Rows += FString::Printf(
        TEXT("%d,%u,%llu,%s,%u,%d,%d,%d,%s,%s,%d,%s,%d,%d,%d\n"), MonsterStep, FPlatformProcess::GetCurrentProcessId(),
        static_cast<uint64>(GFrameCounter), bArmored ? TEXT("Armored") : TEXT("Native"), Id,
        GUObjectArray.AllocateSerialNumber(static_cast<int32>(Id)), Initial, Updated, *Counts, *Returned, RewardCalls,
        *RewardLabel, RewardTotal, RewardCounts == Values ? 1 : 0, Decorate->Script.IsEmpty() ? 0 : 1);

    if (bArmored && MonsterStep == HitV2 && IFileManager::Get().FileExists(*(MonsterProbeDir / TEXT("test-failure"))))
    {
        int32 Original = 37;
        TArray<int32> Existing = {123, 456};
        const FString Failed = Monster.ResolveLoot(TEXT("ProbeInvalidOutput"), InputWeights, &Source,
                                                   EMonsterStance::Alert, Original, Existing);
        if (!Failed.IsEmpty() || Original != 37 || Existing != TArray<int32>{123, 456})
            return false;
        return FFileHelper::SaveStringToFile(TEXT("37,123|456"), *(MonsterProbeDir / TEXT("preserved.txt")));
    }
    return true;
}

void AOrbitMode::RecordParentDamage(AActor* DamagedActor, float Damage, const UDamageType*, AController*,
                                    AActor* DamageCauser)
{
    ++ParentCalls;
    ParentDamage = Damage;
    DamageVictim = DamagedActor;
    DamageSource = DamageCauser;
}

bool AOrbitMode::SampleMonsterEvents()
{
    FString Rows;
    FString Types;
    FString Calls;
    if (MonsterStep == HitV1)
    {
        Rows = TEXT("Step,Pid,Frame,Source,ActorId,Serial,Class,Begins,Reloads,Before,NotifiedBefore,Assigned,Readback,"
                    "ScaleRead,ScaleAfter,Disabled,BlockedHit,Enabled,Computed,Hit,Health,ReadAfter,Notified,"
                    "VirtualResult,ParentCalls,ParentDamage,ParentArgs\n");
        Types =
            TEXT("Step,Pid,Frame,Source,ActorId,Serial,BeforeLabel,BeforeOffset,BeforeCounts,BeforeActor,BeforeStance,"
                 "InputActor,Bonus,Label,Offset,Counts,Actor,Stance,Returned,Calls,Total\n");
        Calls = TEXT("Step,Pid,Frame,Source,ActorId,Serial,Initial,Quantity,Rewards,Returned,Calls,Display,Total,"
                     "ArrayMatches,Blueprint\n");
    }
    for (const bool bArmored : {false, true})
    {
        AMonster* Monster = bArmored ? ArmoredProbe.Get() : NativeProbe.Get();
        AActor* Causer = Monsters[0].Get();
        if (!Monster || !Causer || !SampleLoot(*Monster, *Causer, bArmored, Types) ||
            !SampleRewardCall(*Monster, *Causer, bArmored, Calls))
            return false;
        const int32 Before = Monster->Health;
        const int32 NotifiedBefore = Monster->LastNotifiedHealth;
        const int32 Assigned = bArmored ? 160 : 90;
        if (!bArmored)
            Monster->Health = Assigned;
        const int32 Readback = bArmored ? WriteAndReadBlueprintHealth(*Monster, Assigned) : Monster->QueryHealth();

        Monster->DamageScale = 1.25f;
        const int32 ScaleRead = Monster->ToggleDamage(0);
        const float ScaleAfter = Monster->DamageScale;
        const bool bDisabled = !Monster->bDamageEnabled;
        const int32 BlockedHit = Monster->Hit(7);
        if (Monster->Health != Assigned || Monster->LastNotifiedHealth != NotifiedBefore)
            return false;
        Monster->ToggleDamage(1);
        const bool bEnabled = Monster->bDamageEnabled;
        const int32 Computed = Monster->ComputeDamage(7);
        const int32 HitResult = Monster->Hit(7);

        // Only the engine's AActor::TakeDamage broadcasts this delegate with the original causer.
        ParentCalls = 0;
        AActor* Victim = Monster;
        Victim->OnTakeAnyDamage.AddDynamic(this, &AOrbitMode::RecordParentDamage);
        const float VirtualResult = Victim->TakeDamage(3.f, FDamageEvent(), nullptr, Causer);
        Victim->OnTakeAnyDamage.RemoveDynamic(this, &AOrbitMode::RecordParentDamage);
        const bool bParentArgs = DamageVictim.Get() == Victim && DamageSource.Get() == Causer;
        const uint32 Id = Monster->GetUniqueID();
        Rows += FString::Printf(
            TEXT("%d,%u,%llu,%s,%u,%d,%s,%d,%d,%d,%d,%d,%d,%d,%.9g,%d,%d,%d,%d,%d,%d,%d,%d,%.9g,%d,%.9g,%d\n"),
            MonsterStep, FPlatformProcess::GetCurrentProcessId(), static_cast<uint64>(GFrameCounter),
            bArmored ? TEXT("Armored") : TEXT("Native"), Id, GUObjectArray.AllocateSerialNumber(static_cast<int32>(Id)),
            *Monster->GetClass()->GetPathName(), Monster->QueryBegins(), Monster->QueryReloads(), Before,
            NotifiedBefore, Assigned, Readback, ScaleRead, static_cast<double>(ScaleAfter), bDisabled ? 1 : 0,
            BlockedHit, bEnabled ? 1 : 0, Computed, HitResult, Monster->Health, Monster->QueryHealth(),
            Monster->LastNotifiedHealth, static_cast<double>(VirtualResult), ParentCalls,
            static_cast<double>(ParentDamage), bParentArgs ? 1 : 0);
    }
    return FFileHelper::SaveStringToFile(Calls, *(MonsterProbeDir / TEXT("calls.csv")),
                                         FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(),
                                         FILEWRITE_Append) &&
           FFileHelper::SaveStringToFile(Types, *(MonsterProbeDir / TEXT("types.csv")),
                                         FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(),
                                         FILEWRITE_Append) &&
           FFileHelper::SaveStringToFile(Rows, *(MonsterProbeDir / TEXT("events.csv")),
                                         FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(),
                                         FILEWRITE_Append);
}

void AOrbitMode::RunMonsterProbe()
{
    const auto Fail = [this](const FString& Message) {
        const FString Detail = FString::Printf(TEXT("Step %d: %s"), MonsterStep, *Message);
        FFileHelper::SaveStringToFile(Detail, *(MonsterProbeDir / TEXT("error.txt")),
                                      FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        FPlatformMisc::RequestExit(false);
    };
    // The timer belongs to the world and must keep running after NativeDestruct.
    const auto Advance = [this]() {
        ++MonsterStep;
        FTimerHandle Handle;
        GetWorldTimerManager().SetTimer(Handle, this, &AOrbitMode::RunMonsterProbe, 0.12f, false);
    };
    const FString Csv = MonsterProbeDir / TEXT("frames.csv");
    UWorld* World = GetWorld();
    if (MonsterStep == Prepare)
    {
        if (!PrepareMonsters(World, Monsters))
            return Fail(TEXT("Expected a placed BP_Monster and a C# AMonster in ") + World->GetMapName());
        UClass* Armored =
            LoadClass<AMonster>(nullptr, TEXT("/Game/Orbit/Blueprints/BP_ArmoredMonster.BP_ArmoredMonster_C"));
        if (!Armored || Armored->GetSuperClass() != Monsters[0]->GetClass())
            return Fail(TEXT("Missing cooked BP_ArmoredMonster child of BP_Monster"));
        NativeProbe = World->SpawnActor<AMonster>(FVector(-2000, -200, 0), FRotator::ZeroRotator);
        ArmoredProbe = World->SpawnActor<AMonster>(Armored, FVector(-2000, 200, 0), FRotator::ZeroRotator);
        if (!NativeProbe.IsValid() || !ArmoredProbe.IsValid())
            return Fail(TEXT("Could not spawn event probes"));
        if (!HasLootBindings(NativeProbe->GetClass()) || !HasLootBindings(ArmoredProbe->GetClass()))
            return Fail(TEXT("Missing reflected loot properties or multicast delegate"));
        FFileHelper::SaveStringToFile(TEXT("Step,Pid,Frame,Map,Widgets,Mounted,PanelId,Source,ActorId,Serial,Class,"
                                           "MaxHealth,HitResult,Health,Ticks,Begins,Reloads\n"),
                                      *Csv, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        FScreenshotRequest::RequestScreenshot(MonsterProbeDir / TEXT("mounted.png"), true, false);
        return Advance();
    }

    TArray<UUserWidget*> Panels;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, Panels, UUserWidget::StaticClass(), true);
    const bool bVisible = MonsterStep == Mounted || MonsterStep >= Reopened;
    if (Panels.Num() != (bVisible ? 1 : 0) || FOrbitBridge::HasPanel() != bVisible ||
        (bVisible && (!ProbePanel.IsValid() || Panels[0] != ProbePanel.Get())))
        return Fail(TEXT("Unexpected viewport or panel binding"));

    if (MonsterStep == LoadV2 && !FPaths::FileExists(MonsterProbeDir / TEXT("patch.ready")))
    {
        GetWorldTimerManager().SetTimerForNextTick(this, &AOrbitMode::RunMonsterProbe);
        return;
    }
    if (MonsterStep == LoadV2 || MonsterStep == RestoreV1)
    {
        FString Error;
        if (!FOrbitBridge::ReloadWorld(MonsterStep == LoadV2 ? 2 : 1, Error))
            return Fail(Error);
    }
    const bool bHit = MonsterStep == HitV1 || MonsterStep == HitV2 || MonsterStep == HitRestored;
    if (bHit && !SampleMonsterEvents())
        return Fail(
            TEXT("Event probes missing, invalid CollectLoot signature, blocked hit changed state or capture failed"));
    const TCHAR* Sources[] = {TEXT("Placed"), TEXT("Managed"), TEXT("UE")};
    FString Rows;
    for (int32 Index = 0; Index < Monsters.Num(); ++Index)
    {
        AMonster* Monster = Monsters[Index].Get();
        if (Index == 2 && MonsterStep == Survived)
        {
            if (Monster)
                return Fail(TEXT("Destroyed monster is still valid"));
            continue;
        }
        if (!Monster)
            return Fail(TEXT("Monster identity expired"));
        const int32 HitResult = bHit ? Monster->Hit(7) : -1;
        const uint32 Id = Monster->GetUniqueID();
        const int32 Serial = GUObjectArray.AllocateSerialNumber(static_cast<int32>(Id));
        Rows += FString::Printf(
            TEXT("%d,%u,%llu,%s,%d,%d,%u,%s,%u,%d,%s,%d,%d,%d,%d,%d,%d\n"), MonsterStep,
            FPlatformProcess::GetCurrentProcessId(), static_cast<uint64>(GFrameCounter), *World->GetMapName(),
            Panels.Num(), FOrbitBridge::HasPanel() ? 1 : 0, bVisible ? ProbePanel->GetUniqueID() : 0u, Sources[Index],
            Id, Serial, *Monster->GetClass()->GetPathName(), Monster->MaxHealth, HitResult, Monster->QueryHealth(),
            Monster->QueryTicks(), Monster->QueryBegins(), Monster->QueryReloads());
    }
    if (!FFileHelper::SaveStringToFile(Rows, *Csv, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
                                       &IFileManager::Get(), FILEWRITE_Append))
        return Fail(TEXT("Cannot write monster frames"));

    if (MonsterStep == Mounted)
        ProbePanel->RemoveFromParent();
    if (MonsterStep == HitV1)
        FFileHelper::SaveStringToFile(TEXT("ready"), *(MonsterProbeDir / TEXT("v1-hit.txt")),
                                      FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    if (MonsterStep == HitV2)
        FScreenshotRequest::RequestScreenshot(MonsterProbeDir / TEXT("world.png"), true, false);
    if (MonsterStep == HitRestored)
        ProbePanel = ShowPanel();
    if (MonsterStep == Reopened)
    {
        FScreenshotRequest::RequestScreenshot(MonsterProbeDir / TEXT("reopened.png"), true, false);
        // Give the destroyed instance a distinct final HP to identify its managed EndPlay record.
        AMonster* Victim = Monsters.Last().Get();
        if (Victim->Hit(1) != 151 || !Victim->Destroy())
            return Fail(TEXT("Could not destroy UE monster"));
    }
    if (MonsterStep == Survived)
    {
        FPlatformMisc::RequestExit(false);
        return;
    }
    Advance();
}
