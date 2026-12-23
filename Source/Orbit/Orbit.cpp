#include "Modules/ModuleManager.h"
#include "GameMapsSettings.h"

class FOrbitGameModule final : public FDefaultGameModuleImpl
{
  public:
    virtual void StartupModule() override
    {
        FDefaultGameModuleImpl::StartupModule();
        // Shipping ignores command-line map overrides. Only the dedicated test uses this cooked map.
        if (!IsRunningCommandlet() && !FPlatformMisc::GetEnvironmentVariable(TEXT("ORBIT_MONSTER_PROBE")).IsEmpty())
            UGameMapsSettings::SetGameDefaultMap(TEXT("/Game/Orbit/Maps/MonsterLab"));
    }
};

IMPLEMENT_PRIMARY_GAME_MODULE(FOrbitGameModule, Orbit, "Orbit");
