#include "OrbitAutomation.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/FileManager.h"
#include "InputKeyEventArgs.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "OrbitActors.h"
#include "UnrealClient.h"

namespace OrbitNative
{
int32 CDECL HasLaunchFlag(uint32 Mount, const TCHAR* Flag, int32 Length, uint8* Out)
{
    if (!ResolveWorld(Mount)) return -1;
    if (!Out || !Flag || Length <= 0 || Length > 128) return -2;
    for (int32 I = 0; I < Length; I++)
        if (!FChar::IsAlnum(Flag[I]) && Flag[I] != TEXT('_') && Flag[I] != TEXT('-')) return -2;
    *Out = FParse::Param(FCommandLine::Get(), *FString(Length, Flag));
    return 0;
}

int32 CDECL GetSavedDirectory(uint32 Mount, TCHAR* Out, int32 Capacity)
{
    if (!ResolveWorld(Mount)) return -1;
    const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
    if (!Out || Capacity < Directory.Len()) return -2;
    FMemory::Memcpy(Out, *Directory, Directory.Len() * sizeof(TCHAR));
    return Directory.Len();
}

int32 CDECL RequestGameScreenshot(uint32 Mount, const TCHAR* Name, int32 Length)
{
    auto* World = ResolveWorld(Mount);
    if (!World) return -1;
    // FScreenshotRequest is process-wide. Another PIE viewport could consume the request.
    if (HasMultipleOrbitWorlds() || !World->GetGameViewport() || FScreenshotRequest::IsScreenshotRequested()) return 1;
    if (!Name || Length <= 0 || Length >= NAME_SIZE) return -2;
    // Only allow relative folder and file stems. UE adds the PNG extension.
    bool bNeedName = true;
    for (int32 I = 0; I < Length; ++I)
    {
        const TCHAR C = Name[I];
        if (C == TEXT('/') && !bNeedName) bNeedName = true;
        else if (FChar::IsAlnum(C) || C == TEXT('_') || C == TEXT('-')) bNeedName = false;
        else return -2;
    }
    if (bNeedName) return -2;
    const FString Path = FPaths::ProjectSavedDir() / (FString(Length, Name) + TEXT(".png"));
    if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true)) return -2;
    // Standalone captures may include Slate (e.g. UMG end screens). Never capture the editor window.
    const bool bShowUI = World->WorldType == EWorldType::Game && FParse::Param(FCommandLine::Get(), TEXT("UnrealNetCaptureUI"));
    FScreenshotRequest::RequestScreenshot(Path, bShowUI, false);
    return 0;
}

int32 CDECL SendPlayerKey(uint64 Key, const TCHAR* Name, int32 Length, uint8 Down)
{
    auto* PC = Cast<APlayerController>(ResolveActor(Key));
    if (!PC) return -1;
    int32 NullIndex;
    if (!Name || Length <= 0 || Length >= NAME_SIZE || Down > 1 ||
        FStringView(Name, Length).FindChar(0, NullIndex)) return -2;
    const FKey Button(FName(Length, Name, FNAME_Find));
    if (!Button.IsValid()) return -2;
    auto* Client = PC->GetWorld()->GetGameViewport();
    if (!PC->IsLocalController() || !Client || !Client->Viewport || !PC->PlayerInput) return 1;
    const auto Device = IPlatformInputDeviceMapper::Get().GetDefaultInputDevice();
    PC->InputKey(FInputKeyEventArgs(Client->Viewport, Device, Button, Down ? IE_Pressed : IE_Released,
        Down ? 1.f : 0.f, false, FPlatformTime::Cycles64()));
    return 0;
}

int32 CDECL RequestGameExit(uint32 Mount, uint8 Status)
{
    auto* World = ResolveWorld(Mount);
    if (!World) return -1;
    if (GIsEditor || World->WorldType != EWorldType::Game || IsRunningCommandlet() || IsRunningDedicatedServer())
        return 1;
    FPlatformMisc::RequestExitWithStatus(false, Status);
    return 0;
}
}
