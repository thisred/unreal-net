#include "OrbitAudio.h"

#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "OrbitActors.h"
#include "Sound/SoundBase.h"

namespace OrbitNative
{
int32 CDECL PlaySound2D(uint32 Mount, uint64 SoundKey, float Volume, float Pitch, float StartTime,
                        uint8 IsUISound, uint64 OwnerKey)
{
    if (!FMath::IsFinite(Volume) || Volume < 0 || !FMath::IsFinite(Pitch) || Pitch <= 0 ||
        !FMath::IsFinite(StartTime) || StartTime < 0 || IsUISound > 1)
        return -2;
    UWorld* World = ResolveWorld(Mount);
    if (!World) return -1;
    auto* Sound = Cast<USoundBase>(ResolveTrackedObject(SoundKey));
    AActor* Owner = OwnerKey ? ResolveActor(OwnerKey) : nullptr;
    if (!Sound || (OwnerKey && !Owner)) return -1;
    // UE applies the world's playback policy, including dedicated server and -nosound.
    UGameplayStatics::PlaySound2D(World, Sound, Volume, Pitch, StartTime, nullptr, Owner, IsUISound != 0);
    return 0;
}
}
