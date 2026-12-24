#include "OrbitTravel.h"

#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CoreDelegates.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "OrbitActors.h"
#include "UObject/Package.h"

namespace OrbitNative
{
int32 CDECL ConnectToServer(uint64 Key, const uint8* Address, int32 Size, int32 Port)
{
    APlayerController* Player = Cast<APlayerController>(ResolveActor(Key));
    if (!Player || !Player->GetWorld()) return -1;
    if (!Address || (Size != 4 && Size != 16) || Port <= 0 || Port > 65535) return -2;
    const ENetMode Mode = Player->GetNetMode();
    if ((Mode != NM_Standalone && Mode != NM_Client) || !Player->IsLocalController() || !Player->GetLocalPlayer())
        return -3;

    // Only accept binary addresses. No map paths, travel options or console commands.
    FString Url;
    if (Size == 4)
    {
        Url = FString::Printf(TEXT("%d.%d.%d.%d"), int32(Address[0]), int32(Address[1]), int32(Address[2]), int32(Address[3]));
    }
    else
    {
        Url = TEXT("[");
        for (int32 Index = 0; Index < 16; Index += 2)
        {
            if (Index) Url += TEXT(":");
            Url.Appendf(TEXT("%x"), (uint32(Address[Index]) << 8) | Address[Index + 1]);
        }
        Url += TEXT("]");
    }
    Url.Appendf(TEXT(":%d"), Port);
    Player->ClientTravel(Url, TRAVEL_Absolute);
    return 0;
}

int32 CDECL ReadMapPackageName(uint32 Mount, TCHAR* Out, int32 Capacity)
{
    UWorld* World = ResolveWorld(Mount);
    if (!World) return -1;
    FString Package = World->GetPackage()->GetName();
    if (World->WorldType == EWorldType::PIE)
        Package = UWorld::RemovePIEPrefix(Package);
    if (!Out || Package.Len() > Capacity) return -2;
    FMemory::Memcpy(Out, *Package, Package.Len() * sizeof(TCHAR));
    return Package.Len();
}

int32 CDECL MountIoStoreChunk(uint32 Mount, const TCHAR* Path, int32 Length)
{
    UWorld* World = ResolveWorld(Mount);
    if (!World) return -1;
    if (GIsEditor || World->WorldType != EWorldType::Game || !FPlatformProperties::RequiresCookedData() ||
        !FCoreDelegates::MountPak.IsBound()) return -3;
    if (!Path || Length <= 0 || Length > 4096) return -2;
    FString Pak(Length, Path);
    FPaths::NormalizeFilename(Pak);
    if (FPaths::IsRelative(Pak) || !Pak.EndsWith(TEXT(".pak")) || !FPaths::CollapseRelativeDirectories(Pak))
        return -2;

    // Containers stay mounted across worlds. Never remount one when returning to a mode.
    static TSet<FString> Mounted;
    if (Mounted.Contains(Pak)) return 0;
    if (!FPaths::FileExists(Pak) || !FPaths::FileExists(FPaths::ChangeExtension(Pak, TEXT(".utoc"))) ||
        !FPaths::FileExists(FPaths::ChangeExtension(Pak, TEXT(".ucas")))) return -4;
    // In a cooked IoStore build UE's Pak platform file registers the sibling container
    // with both the IO dispatcher and the package store as part of the same mount.
    if (!FCoreDelegates::MountPak.Execute(Pak, INDEX_NONE)) return -5;
    Mounted.Add(Pak);
    return 0;
}

int32 CDECL OpenGameLevel(uint32 Mount, const TCHAR* Map, int32 Length, const TCHAR* GameMode, int32 ModeLength)
{
    UWorld* World = ResolveWorld(Mount);
    if (!World) return -1;
    if (!Map || Length <= 0 || Length >= NAME_SIZE || ModeLength < 0 || ModeLength >= NAME_SIZE)
        return -2;
    const FString Package(Length, Map);
    if ((!Package.StartsWith(TEXT("/Game/")) && !Package.StartsWith(TEXT("/Engine/"))) ||
        !FPackageName::IsValidLongPackageName(Package, true) || Package.Contains(TEXT("?"))) return -2;
    if (!FPackageName::DoesPackageExist(Package)) return -4;

    FString Options;
    if (ModeLength)
    {
        if (!GameMode) return -2;
        const FString Mode(ModeLength, GameMode);
        if (!Mode.StartsWith(TEXT("/Script/")) || Mode.Contains(TEXT("?"))) return -2;
        UClass* Class = FindObject<UClass>(nullptr, *Mode);
        if (!Class || !Class->IsChildOf(AGameModeBase::StaticClass()) || Class->HasAnyClassFlags(CLASS_Abstract))
            return -5;
        Options = TEXT("game=") + Mode;
    }
    // OpenLevel queues travel, so the current managed callback can finish before world teardown.
    UGameplayStatics::OpenLevel(World, FName(*Package), true, Options);
    return 0;
}
}
