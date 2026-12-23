#include "OrbitMode.h"

#include "Blueprint/WidgetBlueprintLibrary.h"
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
#include "UObject/UObjectArray.h"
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
} // namespace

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
