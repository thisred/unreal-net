#include "OrbitHost.h"

#if PLATFORM_IOS
#include "IOS/OrbitAppleRuntime.h"

FOrbitEntry LoadOrbitHost(FString& Error)
{
    void* Entry = nullptr;
    char Message[512] = {};
    const int32 Code = OrbitAppleStart(&Entry, Message, sizeof(Message));
    if (Code != 0 || !Entry)
    {
        Error = FString::Printf(TEXT("Orbit iOS host failed (%d) %s"), Code, UTF8_TO_TCHAR(Message));
        return nullptr;
    }
    return reinterpret_cast<FOrbitEntry>(Entry);
}

#elif PLATFORM_WINDOWS
#include "HAL/PlatformFile.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

THIRD_PARTY_INCLUDES_START
#include <coreclr_delegates.h>
#include <hostfxr.h>
THIRD_PARTY_INCLUDES_END

namespace
{
bool ResolvePaths(FString& DotNet, FString& HostFxr, FString& Managed, FString& Error)
{
#if defined(UNREALNET_EDITOR_HOST)
    const FString Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Binaries/UnrealNet/Win64"));
#elif WITH_EDITOR
    const FString Base =
        FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("out/Package/Windows") /
                                         FApp::GetProjectName() / TEXT("Binaries/Win64"));
#else
    const FString Base = FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir());
#endif
    DotNet = Base / TEXT("DotNet");
    Managed = Base / TEXT("Managed");
    FPaths::MakePlatformFilename(DotNet);
    FPaths::MakePlatformFilename(Managed);

    IPlatformFile& Disk = IPlatformFile::GetPlatformPhysical();
    int32 Latest = -1;
    Disk.IterateDirectory(*(DotNet / TEXT("host/fxr")), [&](const TCHAR* Path, bool Directory) {
        FString Version = FPaths::GetCleanFilename(Path);
        if (Directory && Version.RemoveFromStart(TEXT("11.0.")) && Version.IsNumeric())
        {
            const int32 Patch = FCString::Atoi(*Version);
            const FString Candidate = FPaths::Combine(Path, TEXT("hostfxr.dll"));
            if (Patch > Latest && Disk.FileExists(*Candidate))
            {
                HostFxr = Candidate;
                Latest = Patch;
            }
        }
        return true;
    });
    if (Latest < 0)
    {
        Error = TEXT("Missing local .NET 11. Prepare this editor or rebuild the game.");
        return false;
    }
    FPaths::MakePlatformFilename(HostFxr);
    return true;
}
} // namespace

FOrbitEntry LoadOrbitHost(FString& Error)
{
    FString Root;
    FString Library;
    FString Managed;
    if (!ResolvePaths(Root, Library, Managed, Error))
    {
        return nullptr;
    }

    // The function table outlives any individual viewport or play session.
    static void* Host = FPlatformProcess::GetDllHandle(*Library);
    if (!Host)
    {
        Error = TEXT("Cannot load hostfxr.dll");
        return nullptr;
    }
    const auto Init = reinterpret_cast<hostfxr_initialize_for_runtime_config_fn>(
        FPlatformProcess::GetDllExport(Host, TEXT("hostfxr_initialize_for_runtime_config")));
    const auto Get = reinterpret_cast<hostfxr_get_runtime_delegate_fn>(
        FPlatformProcess::GetDllExport(Host, TEXT("hostfxr_get_runtime_delegate")));
    const auto Close = reinterpret_cast<hostfxr_close_fn>(FPlatformProcess::GetDllExport(Host, TEXT("hostfxr_close")));
    if (!Init || !Get || !Close)
    {
        Error = TEXT("Invalid hostfxr exports");
        return nullptr;
    }

    FString Config = Managed / TEXT("Orbit.Host.runtimeconfig.json");
    FString Assembly = Managed / TEXT("Orbit.Host.dll");
    FPaths::MakePlatformFilename(Config);
    FPaths::MakePlatformFilename(Assembly);
    hostfxr_handle Context = nullptr;
    const hostfxr_initialize_parameters Options{sizeof(hostfxr_initialize_parameters), nullptr, *Root};
#if defined(UNREALNET_EDITOR_HOST)
    // CoreCLR reads this during startup. Do not leave it set for later editor child processes.
    constexpr const TCHAR* Modifiable = TEXT("DOTNET_MODIFIABLE_ASSEMBLIES");
    const FString Previous = FPlatformMisc::GetEnvironmentVariable(Modifiable);
    FPlatformMisc::SetEnvironmentVar(Modifiable, TEXT("debug"));
    ON_SCOPE_EXIT { FPlatformMisc::SetEnvironmentVar(Modifiable, *Previous); };
#endif
    int32 Code = Init(*Config, &Options, &Context);
    if (Code < 0 || !Context)
    {
        Error = FString::Printf(TEXT("CoreCLR init failed 0x%08X"), static_cast<uint32>(Code));
        return nullptr;
    }
    void* Factory = nullptr;
    Code = Get(Context, hdt_load_assembly_and_get_function_pointer, &Factory);
    Close(Context);
    if (Code != 0 || !Factory)
    {
        Error = FString::Printf(TEXT("CoreCLR factory failed 0x%08X"), static_cast<uint32>(Code));
        return nullptr;
    }
    void* Entry = nullptr;
    Code = reinterpret_cast<load_assembly_and_get_function_pointer_fn>(Factory)(
        *Assembly, TEXT("Orbit.Host.Entry, Orbit.Host"), TEXT("Dispatch"), UNMANAGEDCALLERSONLY_METHOD, nullptr,
        &Entry);
    if (Code != 0 || !Entry)
    {
        Error = FString::Printf(TEXT("Orbit.Host load failed 0x%08X"), static_cast<uint32>(Code));
        return nullptr;
    }
    return reinterpret_cast<FOrbitEntry>(Entry);
}
#else

FOrbitEntry LoadOrbitHost(FString& Error)
{
    Error = TEXT("The Mac editor supports cooking only. Run Orbit on iOS or Windows.");
    return nullptr;
}

#endif
