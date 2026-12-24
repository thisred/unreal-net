#include "UnrealNetAutoCompile.h"

#include "Containers/Ticker.h"
#include "DirectoryWatcherModule.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Hash/xxhash.h"
#include "IDirectoryWatcher.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"
#include "UnrealNetActions.h"

namespace UnrealNetAutoCompile
{
namespace
{
constexpr TCHAR Section[] = TEXT("UnrealNet");
constexpr TCHAR Setting[] = TEXT("AutoCompile");
constexpr double QuietSeconds = 0.75;
using FSources = TMap<FString, FXxHash64>;

struct FMonitor
{
    FString Root;
    FDelegateHandle Watch;
    FTSTicker::FDelegateHandle Tick;
    FSources Accepted;
    TSet<FString> Changes;
    FString CreatedActor;
    double Due = 0;
    bool bRescan = false;
    bool bLaunching = false;
    bool bCompiling = false;
    bool bPlayInterrupted = false;
    bool bRetry = false;
    bool bTest = false;
};
FMonitor Monitor;
#if WITH_DEV_AUTOMATION_TESTS
int32 LaunchCount = 0;
#endif

bool IsIgnored(const FString& Path)
{
    const FString Relative = Path.Mid(Monitor.Root.Len()) + TEXT("/");
    return Relative.Contains(TEXT("/.")) || Relative.Contains(TEXT("/bin/")) || Relative.Contains(TEXT("/obj/")) ||
           Relative.Contains(TEXT("/Generated/")) || Relative.Contains(TEXT("/Intermediate/")) ||
           Relative.Contains(TEXT("/Binaries/")) || Path.EndsWith(TEXT(".g.cs")) ||
           Path.EndsWith(TEXT(".g.i.cs")) || Path.EndsWith(TEXT(".generated.cs")) || Path.EndsWith(TEXT(".designer.cs"));
}

// The Windows UE file API rounds timestamps to whole seconds. Compare content
// so fast same-size edits work and a delayed duplicate notification costs no build.
bool Record(const FString& Path, FSources& Sources)
{
    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes, *Path, FILEREAD_Silent))
        return false;
    Sources.Add(Path, FXxHash64::HashBuffer(Bytes.GetData(), Bytes.Num()));
    return true;
}

void Scan(const FString& Folder, FSources& Sources)
{
    IFileManager::Get().IterateDirectory(*Folder, [&](const TCHAR* Filename, bool bDirectory)
    {
        const FString Path(Filename);
        if (IsIgnored(Path))
            return true;
        if (bDirectory)
        {
            if (FPlatformFileManager::Get().GetPlatformFile().IsSymlink(Filename) != ESymlinkResult::Symlink)
                Scan(Path, Sources);
        }
        else if (Path.EndsWith(TEXT(".cs")))
            Record(Path, Sources);
        return true;
    });
}

bool RemovedFolder(const FString& Path)
{
    // Editors often replace a source via a temporary file. Its removal
    // must not force a full rescan of a large project.
    const FString Prefix = Path + TEXT("/");
    for (const auto& Source : Monitor.Accepted)
        if (Source.Key.StartsWith(Prefix))
            return true;
    return false;
}

void Changed(const TArray<FFileChangeData>& Events)
{
    for (const auto& Event : Events)
    {
        if (Event.Action == FFileChangeData::FCA_RescanRequired)
            Monitor.bRescan = true;
        else
        {
            const FString Path = FPaths::ConvertRelativePathToFull(Event.Filename);
            if (!FPaths::IsUnderDirectory(Path, Monitor.Root) || IsIgnored(Path))
                continue;
            if (Path.EndsWith(TEXT(".cs")))
                Monitor.Changes.Add(Path);
            else if ((Event.Action == FFileChangeData::FCA_Removed && RemovedFolder(Path)) ||
                     (Event.Action == FFileChangeData::FCA_Added && FPaths::DirectoryExists(Path)))
                Monitor.bRescan = true; // Moving a directory may not report individual files.
            else
                continue;
        }
        Monitor.Due = FPlatformTime::Seconds() + QuietSeconds;
    }
}

bool InPlay()
{
    return GEditor && (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld);
}

bool Tick(float)
{
    if (!Monitor.bCompiling && Monitor.Due == 0 && Monitor.CreatedActor.IsEmpty())
        return true;
    const bool bBusy = FUnrealNetActions::IsBusy();
    // The 'actor' CLI writes one source before it compiles. Acknowledge just
    // that file once, keeping any concurrent user edits pending.
    if (!Monitor.CreatedActor.IsEmpty() &&
        ((FPaths::FileExists(Monitor.CreatedActor) && Record(Monitor.CreatedActor, Monitor.Accepted)) || !bBusy))
        Monitor.CreatedActor.Reset();
    if (Monitor.bCompiling)
    {
        Monitor.bPlayInterrupted |= InPlay();
        if (bBusy)
            return true;
        Monitor.bCompiling = false;
        Monitor.bRetry = Monitor.bPlayInterrupted && FUnrealNetActions::LastResult() == EUnrealNetCompileResult::StopPIE;
        if (Monitor.bRetry)
            Monitor.Due = FPlatformTime::Seconds() + QuietSeconds;
    }
    if (Monitor.Due == 0 || FPlatformTime::Seconds() < Monitor.Due || bBusy || !GEditor || InPlay() ||
        (!Monitor.bTest && FApp::IsUnattended()) || IsEngineExitRequested() || UE::IsSavingPackage() ||
        GIsTransacting || IsGarbageCollecting() ||
        (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetActiveModalWindow().IsValid()))
        return true;

    // Polling the ticker never walks the project. Normally only the files in
    // the debounced notification batch need to be read.
    FSources Current;
    if (Monitor.bRescan)
        Scan(Monitor.Root, Current);
    else
    {
        Current = Monitor.Accepted;
        for (const FString& Path : Monitor.Changes)
        {
            if (!FPaths::FileExists(Path))
                Current.Remove(Path);
            else if (!Record(Path, Current))
            {
                Monitor.Due = FPlatformTime::Seconds() + QuietSeconds; // Still held by the writer.
                return true;
            }
        }
    }
    Monitor.Changes.Reset();
    Monitor.bRescan = false;
    Monitor.Due = 0;
    if (!Monitor.bRetry && Current.OrderIndependentCompareEqual(Monitor.Accepted))
        return true;
    Monitor.Accepted = MoveTemp(Current);
    Monitor.bRetry = Monitor.bPlayInterrupted = false;
    TGuardValue<bool> Launch(Monitor.bLaunching, true);
    Monitor.bCompiling = FUnrealNetActions::Start(TEXT("compile"));
#if WITH_DEV_AUTOMATION_TESTS
    if (Monitor.bCompiling)
        ++LaunchCount;
#endif
    return true;
}

void Enable(bool bTest)
{
    if (IsEnabled() || !GIsEditor || IsRunningCommandlet())
        return;
    Monitor.Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Managed"));
    auto* Watcher = FModuleManager::LoadModuleChecked<FDirectoryWatcherModule>(TEXT("DirectoryWatcher")).Get();
    if (!Watcher || !Watcher->RegisterDirectoryChangedCallback_Handle(Monitor.Root,
            IDirectoryWatcher::FDirectoryChanged::CreateStatic(&Changed), Monitor.Watch,
            IDirectoryWatcher::WatchOptions::IncludeDirectoryChanges))
    {
        UE_LOG(LogTemp, Warning, TEXT("Cannot watch C# scripts at %s"), *Monitor.Root);
        return;
    }
    Monitor.bTest = bTest;
    Scan(Monitor.Root, Monitor.Accepted);
    Monitor.Tick = FTSTicker::GetCoreTicker().AddTicker(TEXT("UnrealNet.AutoCompile"), 0.2f, &Tick);
}
} // namespace

void Initialize()
{
    bool bEnabled = false;
    if (!FApp::IsUnattended() && GConfig && GConfig->GetBool(Section, Setting, bEnabled, GEditorPerProjectIni) && bEnabled)
        Enable(false);
}

void Shutdown()
{
    if (Monitor.Tick.IsValid())
        FTSTicker::RemoveTicker(Monitor.Tick);
    if (Monitor.Watch.IsValid())
    {
        auto* Module = FModuleManager::GetModulePtr<FDirectoryWatcherModule>(TEXT("DirectoryWatcher"));
        if (Module && Module->Get())
            Module->Get()->UnregisterDirectoryChangedCallback_Handle(Monitor.Root, Monitor.Watch);
    }
    Monitor = {};
}

bool IsEnabled()
{
    return Monitor.Watch.IsValid();
}

void Toggle()
{
    if (!GConfig || FApp::IsUnattended())
        return;
    if (IsEnabled())
        Shutdown();
    else
        Enable(false);
    GConfig->SetBool(Section, Setting, IsEnabled(), GEditorPerProjectIni);
    GConfig->Flush(false, GEditorPerProjectIni);
}

void Acknowledge()
{
    if (!IsEnabled() || Monitor.bLaunching || InPlay())
        return;
    Monitor.Accepted.Reset();
    Scan(Monitor.Root, Monitor.Accepted);
    Monitor.Changes.Reset();
    Monitor.CreatedActor.Reset();
    Monitor.Due = 0;
    Monitor.bRescan = Monitor.bCompiling = Monitor.bRetry = false;
}

void AcknowledgeActor(const FString& ActorName)
{
    Acknowledge();
    if (!IsEnabled() || InPlay())
        return;
    const FString Path = Monitor.Root / (ActorName + TEXT(".cs"));
    if (!Monitor.Accepted.Contains(Path))
        Monitor.CreatedActor = Path;
}

#if WITH_DEV_AUTOMATION_TESTS
void SetEnabledForTests(bool bEnabled)
{
    Shutdown();
    if (bEnabled)
        Enable(true);
}

int32 GetLaunchCountForTests()
{
    return LaunchCount;
}
#endif
} // namespace UnrealNetAutoCompile
