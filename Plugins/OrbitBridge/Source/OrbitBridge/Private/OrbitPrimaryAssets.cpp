#include "OrbitActors.h"
#include "Engine/AssetManager.h"
#include "Engine/World.h"

int32 CDECL OrbitNative::PrimaryAssetPath(uint32 Mount, const TCHAR* Type, int32 TypeLength, const TCHAR* Name,
                                         int32 NameLength, TCHAR* Out, int32 Capacity)
{
    int32 NullIndex;
    if (!IsInGameThread() || !Type || !Name || !Out || Capacity <= 0 || TypeLength <= 0 || TypeLength >= NAME_SIZE ||
        NameLength <= 0 || NameLength >= NAME_SIZE || FStringView(Type, TypeLength).FindChar(0, NullIndex) ||
        FStringView(Name, NameLength).FindChar(0, NullIndex)) return -2;
    if (!IsValid(ResolveWorld(Mount))) return -1;
    const FPrimaryAssetId Id(FPrimaryAssetType(FName(*FString(TypeLength, Type), FNAME_Find)),
                             FName(*FString(NameLength, Name), FNAME_Find));
    if (!Id.IsValid() || !UAssetManager::IsInitialized()) return 0;
    const FSoftObjectPath Path = UAssetManager::Get().GetPrimaryAssetPath(Id);
    if (Path.IsNull()) return 0;
    const FString Text = Path.ToString();
    if (Text.Len() > Capacity) return -2;
    FMemory::Memcpy(Out, *Text, Text.Len() * sizeof(TCHAR));
    return Text.Len();
}
