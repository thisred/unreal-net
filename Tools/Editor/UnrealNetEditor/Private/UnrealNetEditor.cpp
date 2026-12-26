#include "UnrealNetActions.h"
#include "UnrealNetAutoCompile.h"
#include "UnrealNetBrowser.h"
#include "UnrealNetBlueprintScan.h"
#include "UnrealNetComponentCompiler.h"
#include "UnrealNetReflection.h"

#include "Containers/Ticker.h"
#include "Components/ActorComponent.h"
#include "Dialog/SCustomDialog.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/MonitoredProcess.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "OrbitBridge.h"
#include "ToolMenus.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "UnrealNetEditor"

DEFINE_LOG_CATEGORY_STATIC(LogUnrealNetEditor, Log, All);

namespace
{
using EResult = EUnrealNetCompileResult;
TUniquePtr<FMonitoredProcess> PendingProcess;
FTSTicker::FDelegateHandle PendingTick;
EResult LastAction = EResult::None;
#if WITH_DEV_AUTOMATION_TESTS
TOptional<bool> NextReplacementDecision;
#endif

void Notify(const FText& Message, SNotificationItem::ECompletionState State)
{
    if (State == SNotificationItem::CS_Fail)
    {
        UE_LOG(LogUnrealNetEditor, Warning, TEXT("%s"), *Message.ToString());
    }
    else
    {
        UE_LOG(LogUnrealNetEditor, Display, TEXT("%s"), *Message.ToString());
    }

    if (!FApp::IsUnattended())
    {
        FNotificationInfo Info(Message);
        Info.ExpireDuration = State == SNotificationItem::CS_Fail ? 8.0f : 4.0f;
        if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
            Item->SetCompletionState(State);
    }
}

bool Finish(EResult Result, const FText& Message)
{
    LastAction = Result;
    Notify(Message, Result == EResult::Failed ? SNotificationItem::CS_Fail :
                    FUnrealNetActions::Succeeded() ? SNotificationItem::CS_Success : SNotificationItem::CS_None);
    return FUnrealNetActions::Succeeded();
}

bool CanCompile()
{
    return !FUnrealNetActions::IsBusy() && GEditor && !GEditor->IsPlaySessionInProgress() && !GEditor->PlayWorld;
}

bool InPlayWorld()
{
    return GEditor && IsValid(GEditor->PlayWorld.Get()) && !GEditor->PlayWorld->bIsTearingDown;
}

bool CanPatch()
{
    return !FUnrealNetActions::IsBusy() && InPlayWorld();
}

bool IsCurrentWorld(const TWeakObjectPtr<UWorld>& World)
{
    return InPlayWorld() && World.Get() == GEditor->PlayWorld.Get();
}

bool StartBuild(const FString& Command, const FString& ActorName, bool bAutomaticPatch = false);

void StartMethodUpdate(bool bAutomatic)
{
    const TWeakObjectPtr<UWorld> OriginalWorld = GEditor->PlayWorld.Get();
    PendingTick = FTSTicker::GetCoreTicker().AddTicker(TEXT("UnrealNet.UpdateMethods"), 0.0f,
        [OriginalWorld, bAutomatic, bPoll = false](float) mutable
        {
            if (!IsCurrentWorld(OriginalWorld))
            {
                PendingTick.Reset();
                Finish(EResult::Cancelled, LOCTEXT("PlayEnded", "游戏世界已切换或停止，已跳过本次热更。"));
                return false;
            }
            FString Error;
            const int32 Status = FOrbitBridge::UpdateMethods(OriginalWorld.Get(), bPoll, Error);
            if (Status == 1)
            {
                bPoll = true;
                return true;
            }
            PendingTick.Reset();
            UnrealNetBrowser::Report(Status == 0 || Status == 2 ? FString() : Error);
            if (Status == 0)
                Finish(EResult::MethodsUpdated, LOCTEXT("MethodsUpdated", "已更新 C# 方法，保留当前脚本实例。"));
            else if (Status == 2)
                Finish(EResult::Unchanged, LOCTEXT("MethodsUnchanged", "没有需要更新的 C# 方法。"));
            else if (Status == 3 && bAutomatic)
            {
                UE_LOG(LogUnrealNetEditor, Display, TEXT("%s"), *Error);
                StartBuild(TEXT("patch"), {}, true);
            }
            else
                Finish(EResult::Failed, FText::Format(LOCTEXT("MethodsError", "C# 方法更新失败。{0}"), FText::FromString(Error)));
            return false;
        });
    Notify(LOCTEXT("UpdatingMethods", "正在更新 C# 方法…"), SNotificationItem::CS_Pending);
}

bool ConfirmReplacement()
{
#if WITH_DEV_AUTOMATION_TESTS
    if (NextReplacementDecision.IsSet())
        return NextReplacementDecision.GetValue();
#endif
    if (FApp::IsUnattended())
        return false;
    return FMessageDialog::Open(EAppMsgType::YesNo, EAppReturnType::No,
        LOCTEXT("ReplaceNotice", "本次修改需要替换整个 C# DLL。UE 反射声明兼容，可以继续播放。\n\n"
            "替换会加载 V2（GAME_PATCH），重建脚本实例并调用 OnReload。未保存的普通 C# 字段可能丢失。\n\n"
            "要现在替换吗？选“否”将保留当前游戏，停止播放后可重新编译。"),
        LOCTEXT("ReplaceTitle", "替换当前游戏的 C# DLL？")) == EAppReturnType::Yes;
}

FString ReadToolPath(const TCHAR* File, const TCHAR* Expected)
{
    FString Path;
    FFileHelper::LoadFileToString(Path, *(FPaths::ProjectIntermediateDir() / TEXT("UnrealNet") / File));
    Path.TrimStartAndEndInline();
    if (FPaths::IsRelative(Path) || Path.Contains(TEXT("\"")) || FPaths::GetCleanFilename(Path) != Expected ||
        !FPaths::FileExists(Path))
        return {};
    return Path;
}

FString FindPowerShell()
{
    FString Program = ReadToolPath(TEXT("EditorPwsh.txt"), TEXT("pwsh.exe"));
    if (!Program.IsEmpty())
        return Program;

    TArray<FString> Folders;
    FPlatformMisc::GetEnvironmentVariable(TEXT("PATH")).ParseIntoArray(Folders, TEXT(";"));
    for (const FString& Folder : Folders)
    {
        FString Candidate = Folder / TEXT("pwsh.exe");
        if (!FPaths::IsRelative(Candidate) && FPaths::FileExists(Candidate))
            return Candidate;
    }
    return FPlatformMisc::GetEnvironmentVariable(TEXT("ProgramFiles")) / TEXT("PowerShell/7/pwsh.exe");
}

bool IsValidActorName(const FString& Name)
{
    if (Name.Len() < 2 || Name[0] != 'A' || Name[1] < 'A' || Name[1] > 'Z' || Name.Contains(TEXT("__")))
        return false;
    for (TCHAR Ch : Name)
    {
        if (Ch != '_' && !(Ch >= 'A' && Ch <= 'Z') && !(Ch >= 'a' && Ch <= 'z') && !(Ch >= '0' && Ch <= '9'))
            return false;
    }
    return true;
}

void CreateActorFile()
{
    TSharedRef<SEditableTextBox> Name = SNew(SEditableTextBox)
        .HintText(LOCTEXT("ActorHint", "例如 APlayerCharacter"));
    TSharedRef<SCustomDialog> Dialog = SNew(SCustomDialog)
        .Title(LOCTEXT("ActorTitle", "创建 C# Actor"))
        .Content()[SNew(SBox).WidthOverride(360)[Name]]
        .Buttons({
            SCustomDialog::FButton(LOCTEXT("Create", "创建")).SetPrimary(true).SetButtonRole(SCustomDialog::EButtonRole::Confirm),
            SCustomDialog::FButton(LOCTEXT("Cancel", "取消")).SetButtonRole(SCustomDialog::EButtonRole::Cancel)
        });
    Dialog->SetGetWidgetToFocusOnActivate(FGetFocusWidget::CreateLambda([Name]() -> TSharedPtr<SWidget> { return Name; }));
    if (Dialog->ShowModal() == 0)
        FUnrealNetActions::Start(TEXT("actor"), Name->GetText().ToString().TrimStartAndEnd());
}

void ChooseManagedClass(bool bPersist)
{
    TSharedRef<SEditableTextBox> Name = SNew(SEditableTextBox).HintText(
        bPersist ? LOCTEXT("ClassHint", "例如 AMyPickup、UMyComponent 或 UMyItem") : LOCTEXT("PreviewHint", "例如 AMyPickup"));
    TSharedRef<SCustomDialog> Dialog =
        SNew(SCustomDialog)
            .Title(bPersist ? LOCTEXT("PersistTitle", "输入 C# Actor、组件或 UObject 类名，在 /Game/UnrealNet 创建父蓝图和子蓝图")
                            : LOCTEXT("PreviewTitle", "预览动态 C# Actor（临时实例，不保存到地图）"))
            .Content()[SNew(SBox).WidthOverride(420)[Name]]
            .Buttons(
                {SCustomDialog::FButton(bPersist ? LOCTEXT("PersistButton", "创建蓝图") : LOCTEXT("Preview", "预览"))
                     .SetPrimary(true)
                     .SetButtonRole(SCustomDialog::EButtonRole::Confirm),
                 SCustomDialog::FButton(LOCTEXT("Cancel", "取消")).SetButtonRole(SCustomDialog::EButtonRole::Cancel)});
    Dialog->SetGetWidgetToFocusOnActivate(FGetFocusWidget::CreateLambda([Name]() -> TSharedPtr<SWidget> { return Name; }));
    if (Dialog->ShowModal() == 0 && CanCompile())
    {
        FString Error;
        const FString ClassName = Name->GetText().ToString().TrimStartAndEnd();
        if (bPersist)
        {
            UClass* Saved = FUnrealNetReflection::Persist(ClassName, Error);
            if (!Saved)
            {
                Finish(EResult::Failed, FText::FromString(Error));
                return;
            }
            FText Message = LOCTEXT("ObjectSaved", "已保存对象蓝图，请在内容浏览器中打开 /Game/UnrealNet/BP_{0}。");
            if (Saved->IsChildOf<UActorComponent>())
                Message = LOCTEXT("ComponentSaved", "已保存组件蓝图，请在添加组件菜单中搜索 BP_{0}。");
            else if (Saved->IsChildOf<AActor>())
                Message = LOCTEXT("Persisted", "已保存蓝图，请将 /Game/UnrealNet/BP_{0} 拖入关卡。");
            Finish(EResult::Compiled, FText::Format(Message, FText::FromString(ClassName.RightChop(1))));
        }
        else if (!FUnrealNetReflection::Preview(ClassName, Error))
            Finish(EResult::Failed, FText::FromString(Error));
    }
}

void OpenProject()
{
    const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Managed") /
        (FPaths::GetBaseFilename(FPaths::GetProjectFilePath()) + TEXT(".csproj")));
    if (!FPaths::FileExists(File) || !FPlatformProcess::LaunchFileInDefaultExternalApplication(*File))
        Notify(FText::Format(LOCTEXT("OpenFailed", "请在 IDE 中打开 {0}"), FText::FromString(File)), SNotificationItem::CS_Fail);
}
} // namespace

bool FUnrealNetActions::IsBusy()
{
    return PendingProcess.IsValid() || PendingTick.IsValid();
}

bool FUnrealNetActions::Succeeded()
{
    return LastAction == EResult::Compiled || LastAction == EResult::MethodsUpdated || LastAction == EResult::Unchanged ||
           LastAction == EResult::DllReplaced || LastAction == EResult::Restored;
}

EUnrealNetCompileResult FUnrealNetActions::LastResult()
{
    return LastAction;
}

#if WITH_DEV_AUTOMATION_TESTS
void FUnrealNetActions::SetNextReplacementDecision(bool bAccept)
{
    NextReplacementDecision = bAccept;
}
#endif

bool FUnrealNetActions::Start(const FString& Command, const FString& ActorName)
{
    check(IsInGameThread());
    if (IsBusy())
        return false;
    LastAction = EResult::None;
    const bool bCompile = Command == TEXT("compile");
    const bool bActor = Command == TEXT("actor");
    if ((bCompile && CanPatch()) || Command == TEXT("methods") || Command == TEXT("patch") || Command == TEXT("restore"))
    {
        if (!CanPatch())
            return Finish(EResult::Failed, LOCTEXT("NoPlay", "请先在编辑器中启动单人游戏。"));
        if (bCompile || Command == TEXT("methods"))
        {
            StartMethodUpdate(bCompile);
            return true;
        }
        if (Command == TEXT("restore"))
        {
            FString Error;
            if (!FOrbitBridge::ReloadWorld(1, Error, GEditor->PlayWorld.Get()))
                return Finish(EResult::Failed, FText::FromString(Error));
            return Finish(EResult::Restored, LOCTEXT("Restored", "已在当前世界恢复 C# 原版"));
        }
    }
    else if ((!bActor && !bCompile) || !CanCompile())
        return Finish(EResult::Failed, LOCTEXT("StopPlay", "请等待编辑器停止播放后再试。"));

    if (bActor && !IsValidActorName(ActorName))
        return Finish(EResult::Failed, LOCTEXT("InvalidName", "请使用 A 开头的大驼峰类名，例如 APlayerCharacter。"));
    if (bActor && FindFirstObject<UClass>(FStringView(ActorName).RightChop(1), EFindFirstObjectOptions::NativeFirst))
        return Finish(EResult::Failed, LOCTEXT("DuplicateName", "UE 已加载同名类型，请换一个类名。"));
    return StartBuild(Command, ActorName);
}

namespace
{
void ReportBuildFailure(const FString& Output)
{
    UnrealNetBrowser::Report(Output);
    TArray<FString> Lines;
    Output.ParseIntoArrayLines(Lines);
    for (FString& Line : Lines)
    {
        if (Line.RemoveFromStart(TEXT("[UnrealNet:Prepare] ")))
        {
            Finish(EResult::Prepare, FText::Format(LOCTEXT("Prepare", "原生声明或绑定已变化。请关闭编辑器并运行 prepare。\n{0}"),
                                                   FText::FromString(Line)));
            return;
        }
        if (Line.RemoveFromStart(TEXT("[UnrealNet:StopPIE] ")) || Line.RemoveFromStart(TEXT("[UnrealNet:Feature] ")))
        {
            Finish(EResult::StopPIE, FText::Format(LOCTEXT("StopPIE", "当前游戏未改变。请停止播放后再点「编译 C#」。\n{0}"),
                                                   FText::FromString(Line)));
            return;
        }
    }
    Finish(EResult::Failed, UnrealNetBrowser::Diagnostics().IsEmpty()
        ? LOCTEXT("BuildError", "C# 编译失败，请查看输出日志中的 LogUnrealNetEditor。")
        : LOCTEXT("SourceError", "C# 编译失败，请在「工具 → C# 类型与编译诊断」中点击文件名定位错误。"));
}

void ApplyPatch(const FString& Stage, const TWeakObjectPtr<UWorld>& OriginalWorld, bool bAutomatic)
{
    if (bAutomatic && !ConfirmReplacement())
    {
        Finish(EResult::Cancelled, LOCTEXT("Declined", "已取消 DLL 替换，保留当前脚本实例。"));
        return;
    }
    // A modal prompt may have pumped editor events after the CLI finished.
    if (!IsCurrentWorld(OriginalWorld))
    {
        Finish(EResult::Cancelled, LOCTEXT("PlayEnded", "游戏世界已切换或停止，已跳过本次热更。"));
        return;
    }
    const FString Root = FUnrealNetReflection::ManagedRoot();
    TArray<uint8> Active, Proposed;
    if (!FFileHelper::LoadFileToArray(Active, *(Root / TEXT("EditorTypes.json"))) ||
        !FFileHelper::LoadFileToArray(Proposed, *(Stage / TEXT("EditorTypes.json"))) || Active != Proposed)
    {
        Finish(EResult::StopPIE, LOCTEXT("Stale", "反射声明已变化。请停止播放后再点「编译 C#」。"));
        return;
    }
    // Keep the previous patch recoverable until the managed world commits its reload.
    auto& Files = IFileManager::Get();
    const FString Folder = Root / TEXT("Patch");
    const FString Patch = Folder / TEXT("Orbit.Game.dll");
    const FString Backup = Stage / TEXT("Previous.dll");
    const bool bBackup = Files.FileExists(*Patch);
    if (!Files.MakeDirectory(*Folder, true) || (bBackup && Files.Copy(*Backup, *Patch) != COPY_OK))
    {
        Finish(EResult::Failed, LOCTEXT("BackupFailed", "无法备份当前 C# 补丁，请检查目录写入权限。"));
        return;
    }
    FString Error;
    if (!Files.Move(*Patch, *(Stage / TEXT("Orbit.Game.dll")), true))
        Error = TEXT("无法写入 C# 补丁文件。");
    else if (FOrbitBridge::ReloadWorld(2, Error, OriginalWorld.Get()))
    {
        Files.Delete(*Backup);
        Finish(EResult::DllReplaced, LOCTEXT("Patched", "已在当前世界加载 C# 补丁并重建脚本实例。"));
        return;
    }
    if (bBackup ? !Files.Move(*Patch, *Backup, true) : !Files.Delete(*Patch))
        Error += TEXT("\n无法恢复补丁文件，请检查 ") + Stage;
    Finish(EResult::Failed, FText::Format(LOCTEXT("ReloadFailed", "C# 加载失败。{0}"), FText::FromString(Error)));
}

bool StartBuild(const FString& Command, const FString& ActorName, bool bAutomaticPatch)
{
    const bool bPatch = Command == TEXT("patch");
    const bool bActor = Command == TEXT("actor");
    const FString Cli = ReadToolPath(TEXT("EditorCli.txt"), TEXT("unreal-net.ps1"));
    const FString Shell = FindPowerShell();
    if (Cli.IsEmpty() || !FPaths::FileExists(Shell))
        return Finish(EResult::Failed, LOCTEXT("Setup", "找不到 SDK 或 PowerShell 7。请关闭编辑器并重新运行 prepare。"));

    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
    FString Args = FString::Printf(TEXT("-NoProfile -NonInteractive -File \"%s\" %s \"%s\""), *Cli, *Command, *Project);
    if (bActor)
        Args += TEXT(" -ActorName ") + ActorName;
    const FString Candidate = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    Args += TEXT(" -Candidate ") + Candidate;
    PendingProcess = MakeUnique<FMonitoredProcess>(Shell, Args, FPaths::GetPath(Project), true);
    if (!PendingProcess->Launch())
    {
        PendingProcess.Reset();
        return Finish(EResult::Failed, LOCTEXT("LaunchError", "无法启动 PowerShell 7，请检查输出日志。"));
    }

    if (bActor)
        UnrealNetAutoCompile::AcknowledgeActor(ActorName);
    else if (!bPatch)
        UnrealNetAutoCompile::Acknowledge();
    Notify(bAutomaticPatch ? LOCTEXT("CheckingPatch", "正在编译并检查 DLL 兼容性…") :
           bActor ? LOCTEXT("Creating", "正在创建 C# Actor…") : LOCTEXT("Building", "正在编译 C#…"),
           SNotificationItem::CS_Pending);
    const TWeakObjectPtr<UWorld> OriginalWorld = GEditor->PlayWorld.Get();
    PendingTick = FTSTicker::GetCoreTicker().AddTicker(TEXT("UnrealNet.EditorBuild"), 0.05f,
        [bActor, bPatch, bAutomaticPatch, OriginalWorld, ActorName, Candidate](float)
        {
            if (PendingProcess->Update())
                return true;
            const int32 Code = PendingProcess->GetReturnCode();
            const FString Output = PendingProcess->GetFullOutputWithoutDelegate();
            UE_LOG(LogUnrealNetEditor, Display, TEXT("%s"), *Output);
            PendingProcess.Reset();

            const FString Stage = FUnrealNetReflection::ManagedRoot() / TEXT("Stage") / Candidate;
            if (Code != 0)
                ReportBuildFailure(Output);
            else if (bPatch && !IsCurrentWorld(OriginalWorld))
                Finish(EResult::Cancelled, LOCTEXT("PlayEnded", "游戏世界已切换或停止，已跳过本次热更。"));
            else if (bPatch)
                ApplyPatch(Stage, OriginalWorld, bAutomaticPatch);
            else
            {
                FString Error;
                if (!GEditor || GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                    Finish(EResult::StopPIE, LOCTEXT("PlayStarted", "游戏已开始。请停止播放后重新编译。"));
                else if (!FUnrealNetReflection::Publish(Candidate, Error))
                    Finish(EResult::Failed, FText::FromString(Error));
                else if (bActor)
                    Finish(EResult::Compiled, FText::Format(LOCTEXT("Created", "已创建并注册 {0}。可在工具菜单预览该 Actor。"),
                                               FText::FromString(ActorName)));
                else
                    Finish(EResult::Compiled, LOCTEXT("Compiled", "已编译 C# 并更新反射类型。"));
            }
            if (Code == 0)
                UnrealNetBrowser::Report(FString());
            // Preserve the backup for manual recovery if restoring the old patch failed.
            if (!IFileManager::Get().FileExists(*(Stage / TEXT("Previous.dll"))) &&
                !IFileManager::Get().DirectoryExists(*(Stage / TEXT("PreviousPreviews"))))
                IFileManager::Get().DeleteDirectory(*Stage, false, true);
#if WITH_DEV_AUTOMATION_TESTS
            NextReplacementDecision.Reset();
#endif
            PendingTick.Reset();
            return false;
        });
    return true;
}
} // namespace

// Offline compile runs the same layout validation, rollback and publication
// as the interactive editor. The caller holds Command.lock for this operation.
static FAutoConsoleCommand ApplyCandidate(TEXT("UnrealNet.ApplyCandidate"), TEXT("Apply an offline C# compile."),
    FConsoleCommandDelegate::CreateLambda([]
    {
        FString Id;
        FGuid Parsed;
        if (!FApp::IsUnattended() || !FParse::Value(FCommandLine::Get(), TEXT("OrbitApply="), Id) ||
            !FGuid::ParseExact(Id, EGuidFormats::Digits, Parsed) || !GEditor || GEditor->PlayWorld)
            return;
        FString Error;
        const bool bDone = FUnrealNetReflection::Publish(Id, Error);
        const FString Result = FPaths::ProjectIntermediateDir() / TEXT("UnrealNet") / (TEXT("Apply-") + Id + TEXT(".txt"));
        if (!FFileHelper::SaveStringToFile(bDone ? FString(TEXT("OK")) : Error, *Result,
                                          FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
            UE_LOG(LogUnrealNetEditor, Error, TEXT("Cannot write %s"), *Result);
    }));

class FUnrealNetEditorModule final : public IModuleInterface
{
  public:
    void StartupModule() override
    {
        UUnrealNetComponentCompiler::Initialize();
        if (IsRunningCommandlet())
            return;
        FUnrealNetReflection::Initialize();
        UnrealNetAutoCompile::Initialize();
        UnrealNetBlueprintScan::Initialize();
        UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FUnrealNetEditorModule::RegisterMenu));
    }

    void ShutdownModule() override
    {
        UUnrealNetComponentCompiler::Shutdown();
        if (IsRunningCommandlet())
            return;
        UnrealNetBlueprintScan::Shutdown();
        UnrealNetAutoCompile::Shutdown();
        UnrealNetBrowser::Shutdown();
        UToolMenus::UnRegisterStartupCallback(this);
        UToolMenus::UnregisterOwner(this);
        if (PendingTick.IsValid())
            FTSTicker::RemoveTicker(PendingTick);
        PendingProcess.Reset();
        FUnrealNetReflection::Shutdown();
    }

  private:
    void RegisterMenu()
    {
        FToolMenuOwnerScoped Owner(this);
        UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Tools"));
        FToolMenuSection& Section = Menu->AddSection(TEXT("UnrealNet"), LOCTEXT("Section", "C# · Unreal .NET"));
        Section.AddMenuEntry(TEXT("UnrealNet.SyncBlueprints"), LOCTEXT("SyncBlueprints", "同步蓝图到 C#"),
            LOCTEXT("SyncBlueprintsHelp", "生成蓝图代理。生成后保存、重命名或删除蓝图会自动同步。"),
            FSlateIcon(), FUIAction(FExecuteAction::CreateStatic(&UnrealNetBlueprintScan::Refresh)));
        Section.AddMenuEntry(TEXT("UnrealNet.Compile"), LOCTEXT("Compile", "编译 C#"),
            LOCTEXT("CompileTip", "播放时优先更新方法，需要替换 DLL 时先确认。停止播放后编译原版并更新反射类型。"), FSlateIcon(),
            FUIAction(FExecuteAction::CreateLambda([] { FUnrealNetActions::Start(TEXT("compile")); }),
                      FCanExecuteAction::CreateLambda([] { return CanCompile() || CanPatch(); })));
        Section.AddMenuEntry(TEXT("UnrealNet.Browser"), LOCTEXT("Browser", "C# 类型与编译诊断…"),
            LOCTEXT("BrowserTip", "查找反射类型、源文件、依赖与引用，定位最近一次编译的错误。"), FSlateIcon(),
            FUIAction(FExecuteAction::CreateStatic(&UnrealNetBrowser::Open)));
        Section.AddMenuEntry(TEXT("UnrealNet.AutoCompile"), LOCTEXT("Watch", "保存后自动编译 C#"),
            LOCTEXT("WatchTip", "监视当前项目的 C# 源码，停止播放并空闲后自动编译。"), FSlateIcon(),
            FUIAction(FExecuteAction::CreateStatic(&UnrealNetAutoCompile::Toggle), FCanExecuteAction(),
                      FIsActionChecked::CreateStatic(&UnrealNetAutoCompile::IsEnabled)), EUserInterfaceActionType::ToggleButton);
        Section.AddMenuEntry(TEXT("UnrealNet.CreateActor"), LOCTEXT("NewActor", "创建 C# Actor…"),
            LOCTEXT("NewTip", "创建 C# 脚本并在当前编辑器注册类型。"), FSlateIcon(),
            FUIAction(FExecuteAction::CreateStatic(&CreateActorFile), FCanExecuteAction::CreateStatic(&CanCompile)));
        Section.AddMenuEntry(
            TEXT("UnrealNet.Preview"), LOCTEXT("ShowPreview", "预览动态 C# Actor…"),
            LOCTEXT("ShowPreviewTip", "在当前关卡放一个临时实例，停止播放后可更新属性。实例不会保存到地图。"),
            FSlateIcon(),
            FUIAction(FExecuteAction::CreateStatic(&ChooseManagedClass, false), FCanExecuteAction::CreateStatic(&CanCompile)));
        Section.AddMenuEntry(
            TEXT("UnrealNet.Persist"), LOCTEXT("Persist", "创建 C# 派生蓝图…"),
            LOCTEXT("PersistTip", "生成可保存的 C# 父蓝图和可编辑的子蓝图。已有的子蓝图不会被覆盖。"), FSlateIcon(),
            FUIAction(FExecuteAction::CreateStatic(&ChooseManagedClass, true), FCanExecuteAction::CreateStatic(&CanCompile)));
        Section.AddMenuEntry(TEXT("UnrealNet.OpenProject"), LOCTEXT("Open", "打开 C# 项目"),
            LOCTEXT("OpenTip", "用默认 IDE 打开游戏的 .csproj。"), FSlateIcon(),
            FUIAction(FExecuteAction::CreateStatic(&OpenProject)));
        Section.AddSubMenu(TEXT("UnrealNet.Manual"), LOCTEXT("Manual", "手动热更"),
            LOCTEXT("ManualTip", "只更新方法，或直接替换整个 DLL。"), FNewToolMenuChoice());
        UToolMenu* Options = UToolMenus::Get()->RegisterMenu(TEXT("LevelEditor.MainMenu.Tools.UnrealNet.Manual"));
        FToolMenuSection& Manual = Options->AddSection(TEXT("UnrealNet"));
        Manual.AddMenuEntry(TEXT("UnrealNet.Methods"), LOCTEXT("Methods", "更新 C# 方法"),
            LOCTEXT("MethodsTip", "将已保存的方法体改动应用到当前脚本实例，下次调用时生效。"), FSlateIcon(),
            FUIAction(FExecuteAction::CreateLambda([] { FUnrealNetActions::Start(TEXT("methods")); }),
                      FCanExecuteAction::CreateStatic(&CanPatch)));
        Manual.AddMenuEntry(TEXT("UnrealNet.Patch"), LOCTEXT("Patch", "替换 C# DLL"),
            LOCTEXT("PatchTip", "编译并加载完整补丁，重建脚本实例并调用 OnReload。"), FSlateIcon(),
            FUIAction(FExecuteAction::CreateLambda([] { FUnrealNetActions::Start(TEXT("patch")); }),
                      FCanExecuteAction::CreateStatic(&CanPatch)));
        Section.AddMenuEntry(TEXT("UnrealNet.Restore"), LOCTEXT("Restore", "恢复 C# 原版"),
            LOCTEXT("RestoreTip", "重新加载原版业务 DLL，保留当前世界。"), FSlateIcon(),
            FUIAction(FExecuteAction::CreateLambda([] { FUnrealNetActions::Start(TEXT("restore")); }),
                      FCanExecuteAction::CreateStatic(&CanPatch)));
    }
};

IMPLEMENT_MODULE(FUnrealNetEditorModule, UnrealNetEditor)

#undef LOCTEXT_NAMESPACE
