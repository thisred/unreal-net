#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetAutoCompile.h"
#include "UnrealNetBrowser.h"
#include "Editor.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace UnrealNetBrowser
{
namespace
{
class FWatchTest final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    FString Path;
    int32 Initial = 0;
    int32 Step = 0;
    double Deadline = 0;
    double Settled = 0;

    bool Finish(const FString& Error)
    {
        UnrealNetAutoCompile::SetEnabledForTests(false);
        if (Step > 0 && !IFileManager::Get().Delete(*Path, false))
            Test.AddError(TEXT("Could not remove the temporary auto compile fixture."));
        if (!Error.IsEmpty())
            Test.AddError(Error);
        return true;
    }

  public:
    FWatchTest(FAutomationTestBase& InTest, FString InPath) : Test(InTest), Path(MoveTemp(InPath)) {}

    bool Update() override
    {
        using namespace UnrealNetAutoCompile;
        const double Now = FPlatformTime::Seconds();
        if (Step == 0)
        {
            SetEnabledForTests(true);
            if (!IsEnabled() || FPaths::FileExists(Path))
                return Finish(TEXT("Expected a fresh C# source and an active directory watcher."));
            Initial = GetLaunchCountForTests();
            Deadline = Now + 180;
            // A rapid second save must coalesce. Intentionally fail the real compiler.
            Test.AddExpectedMessage(TEXT("C# 编译失败"), ELogVerbosity::Warning);
            if (!FFileHelper::SaveStringToFile(TEXT("// editing\n"), *Path))
                return Finish(TEXT("Cannot write compiler fixture."));
            Step = 1;
            if (!FFileHelper::SaveStringToFile(TEXT("// editing\n#error UnrealNetWatchFixture\n"), *Path))
                return Finish(TEXT("Cannot change compiler fixture."));
            return false;
        }
        if (Now > Deadline)
            return Finish(FString::Printf(TEXT("Watcher timeout at step %d, launches %d."), Step,
                                          GetLaunchCountForTests() - Initial));
        if (FUnrealNetActions::IsBusy() || GetLaunchCountForTests() == Initial)
            return false;
        if (Step == 1)
        {
            if (GetLaunchCountForTests() != Initial + 1 ||
                FUnrealNetActions::LastResult() != EUnrealNetCompileResult::Failed ||
                !Diagnostics().ContainsByPredicate([this](const FDiagnostic& Item)
                {
                    return FPaths::IsSamePath(Item.Location.File, Path) && Item.Location.Line == 2 &&
                           Item.Location.Column > 0 && Item.Message.Contains(TEXT("CS1029"));
                }))
                return Finish(TEXT("Expected a clickable CS1029 at line two after a single automatic compile."));
            Step = 2;
            if (!IFileManager::Get().Delete(*Path, true))
                return Finish(TEXT("Cannot delete compiler fixture."));
            return false;
        }
        if (GetLaunchCountForTests() < Initial + 2)
            return false;
        if (GetLaunchCountForTests() != Initial + 2 || !FUnrealNetActions::Succeeded() || !Diagnostics().IsEmpty())
            return Finish(TEXT("Watcher failed to recover from the C# error or recompiled generated outputs."));
        if (Settled == 0)
            Settled = Now;
        if (Now - Settled < 2)
            return false;
        FIndex Index;
        if (!Index.Load())
            return Finish(TEXT("Missing editor type index after automatic compilation."));
        const auto Pickup = Index.Types.FindRef(TEXT("PlayLab.APersistentPickup"));
        const auto Bag = Index.Types.FindRef(TEXT("PlayLab.FStoredBag"));
        if (!Pickup || !Pickup->Location.File.EndsWith(TEXT("/Managed/APersistentPickup.cs")) ||
            Pickup->Location.Line < 1 || !Bag || !Bag->Dependencies.Contains(TEXT("PlayLab.FItemStack")) ||
            !Bag->ReferencedBy.Contains(TEXT("PlayLab.FLootPage")) ||
            !Index.Affected(TEXT("PlayLab.FItemStack")).Contains(Pickup->Name))
            return Finish(TEXT("Missing C# declaration, container dependency or reverse edge in the active index."));
        Test.AddInfo(TEXT("Verified C# type navigation, dependencies, CS1029 and debounced auto compile recovery."));
        return Finish({});
    }
};
} // namespace
} // namespace UnrealNetBrowser

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetBrowserTest, "UnrealNet.Editor.SourceTools",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetBrowserTest::RunTest(const FString&)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("UnrealNetSourceTools")))
    {
        AddInfo(TEXT("Skipped. Supply -UnrealNetSourceTools after the PlayLab migration fixture."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    if (!Project.Contains(TEXT("/out/")) || FCString::Strcmp(FApp::GetProjectName(), TEXT("PlayLab")) ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() ||
        !FPaths::FileExists(Project / TEXT("Managed/APersistentPickup.cs")) ||
        UnrealNetAutoCompile::IsEnabled())
    {
        AddError(TEXT("Expected idle, unattended PlayLab fixture."));
        return false;
    }
    AddCommand(new UnrealNetBrowser::FWatchTest(*this, Project / TEXT("Managed/UnrealNetWatchFixture.cs")));
    return true;
}

#endif
