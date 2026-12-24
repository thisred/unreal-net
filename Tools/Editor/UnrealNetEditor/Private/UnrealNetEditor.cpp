#include "UnrealNetActions.h"
#include "UnrealNetReflection.h"

#include "Containers/Ticker.h"
#include "Components/ActorComponent.h"
#include "Dialog/SCustomDialog.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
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
TUniquePtr<FMonitoredProcess> PendingProcess;
FTSTicker::FDelegateHandle PendingTick;
bool bLastSuccess = false;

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

bool Finish(bool bSuccess, const FText& Message)
{
    bLastSuccess = bSuccess;
    Notify(Message, bSuccess ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
    return bSuccess;
}

bool CanCompile()
{
    return !FUnrealNetActions::IsBusy() && GEditor && !GEditor->IsPlaySessionInProgress() && !GEditor->PlayWorld;
}

bool CanPatch()
{
    return !FUnrealNetActions::IsBusy() && GEditor && IsValid(GEditor->PlayWorld.Get()) && !GEditor->PlayWorld->bIsTearingDown;
}

void StartMethodUpdate()
{
    const TWeakObjectPtr<UWorld> OriginalWorld = GEditor->PlayWorld.Get();
    PendingTick = FTSTicker::GetCoreTicker().AddTicker(TEXT("UnrealNet.UpdateMethods"), 0.0f,
        [OriginalWorld, bPoll = false](float) mutable
        {
            if (!GEditor || !OriginalWorld.IsValid() || GEditor->PlayWorld.Get() != OriginalWorld.Get() ||
                OriginalWorld->bIsTearingDown)
            {
                PendingTick.Reset();
                Finish(false, LOCTEXT("PlayEnded", "游戏世界已切换或停止，已跳过本次热更。"));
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
            if (Status == 0)
                Finish(true, LOCTEXT("MethodsUpdated", "已更新 C# 方法，保留当前脚本实例。"));
            else if (Status == 2)
                Finish(true, LOCTEXT("MethodsUnchanged", "没有需要更新的 C# 方法。"));
            else
                Finish(false, FText::Format(LOCTEXT("MethodsError", "C# 方法更新失败。{0}"), FText::FromString(Error)));
            return false;
        });
    Notify(LOCTEXT("UpdatingMethods", "正在更新 C# 方法…"), SNotificationItem::CS_Pending);
}

bool ApplyVersion(int32 Version)
{
    FString Error;
    if (!FOrbitBridge::ReloadWorld(Version, Error))
        return Finish(false, FText::Format(LOCTEXT("ReloadFailed", "C# 加载失败。{0}"), FText::FromString(Error)));
    return Finish(true, Version == 2 ? LOCTEXT("Patched", "已在当前世界加载 C# 补丁")
                                      : LOCTEXT("Restored", "已在当前世界恢复 C# 原版"));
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
                Finish(false, FText::FromString(Error));
                return;
            }
            FText Message = LOCTEXT("ObjectSaved", "已保存对象蓝图，请在内容浏览器中打开 /Game/UnrealNet/BP_{0}。");
            if (Saved->IsChildOf<UActorComponent>())
                Message = LOCTEXT("ComponentSaved", "已保存组件蓝图，请在添加组件菜单中搜索 BP_{0}。");
            else if (Saved->IsChildOf<AActor>())
                Message = LOCTEXT("Persisted", "已保存蓝图，请将 /Game/UnrealNet/BP_{0} 拖入关卡。");
            Finish(true, FText::Format(Message, FText::FromString(ClassName.RightChop(1))));
        }
        else if (!FUnrealNetReflection::Preview(ClassName, Error))
            Finish(false, FText::FromString(Error));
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
    return bLastSuccess;
}

bool FUnrealNetActions::Start(const FString& Command, const FString& ActorName)
{
    check(IsInGameThread());
    if (IsBusy())
        return false;
    bLastSuccess = false;
    const bool bPatch = Command == TEXT("patch");
    const bool bMethods = Command == TEXT("methods");
    const bool bActor = Command == TEXT("actor");
    if (bMethods || bPatch || Command == TEXT("restore"))
    {
        if (!CanPatch())
            return Finish(false, LOCTEXT("NoPlay", "请先在编辑器中启动单人游戏。"));
        if (bMethods)
        {
            StartMethodUpdate();
            return true;
        }
        if (!bPatch)
            return ApplyVersion(1);
    }
    else if ((!bActor && Command != TEXT("compile")) || !CanCompile())
        return Finish(false, LOCTEXT("StopPlay", "请先停止游戏，再创建或编译 C#。"));

    if (bActor && !IsValidActorName(ActorName))
        return Finish(false, LOCTEXT("InvalidName", "请使用 A 开头的大驼峰类名，例如 APlayerCharacter。"));
    if (bActor && FindFirstObject<UClass>(FStringView(ActorName).RightChop(1), EFindFirstObjectOptions::NativeFirst))
        return Finish(false, LOCTEXT("DuplicateName", "UE 已加载同名类型，请换一个类名。"));
    const FString Cli = ReadToolPath(TEXT("EditorCli.txt"), TEXT("unreal-net.ps1"));
    const FString Shell = FindPowerShell();
    if (Cli.IsEmpty() || !FPaths::FileExists(Shell))
        return Finish(false, LOCTEXT("Setup", "找不到 SDK 或 PowerShell 7。请关闭编辑器并重新运行 prepare。"));

    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
    FString Args = FString::Printf(TEXT("-NoProfile -NonInteractive -File \"%s\" %s \"%s\""), *Cli, *Command, *Project);
    if (bActor)
        Args += TEXT(" -ActorName ") + ActorName;
    const FString Candidate = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    if (!bPatch)
        Args += TEXT(" -Candidate ") + Candidate;
    PendingProcess = MakeUnique<FMonitoredProcess>(Shell, Args, FPaths::GetPath(Project), true);
    if (!PendingProcess->Launch())
    {
        PendingProcess.Reset();
        return Finish(false, LOCTEXT("LaunchError", "无法启动 PowerShell 7，请检查输出日志。"));
    }

    Notify(bActor ? LOCTEXT("Creating", "正在创建 C# Actor…") : LOCTEXT("Building", "正在编译 C#…"),
           SNotificationItem::CS_Pending);
    const TWeakObjectPtr<UWorld> OriginalWorld = GEditor->PlayWorld.Get();
    PendingTick = FTSTicker::GetCoreTicker().AddTicker(TEXT("UnrealNet.EditorBuild"), 0.05f,
        [bActor, bPatch, OriginalWorld, ActorName, Candidate](float)
        {
            if (PendingProcess->Update())
                return true;
            const int32 Code = PendingProcess->GetReturnCode();
            UE_LOG(LogUnrealNetEditor, Display, TEXT("%s"), *PendingProcess->GetFullOutputWithoutDelegate());
            PendingProcess.Reset();
            PendingTick.Reset();

            if (Code != 0)
                Finish(false, LOCTEXT("BuildError", "C# 操作失败，请查看输出日志中的 LogUnrealNetEditor。"));
            else if (bPatch)
            {
                if (CanPatch() && OriginalWorld.Get() == GEditor->PlayWorld.Get())
                    ApplyVersion(2);
                else
                    Finish(false, LOCTEXT("PlayEnded", "游戏世界已切换或停止，已跳过本次热更。"));
            }
            else
            {
                FString Error;
                if (!CanCompile())
                    Finish(false, LOCTEXT("PlayStarted", "游戏已开始。请停止播放后重新编译。"));
                else if (!FUnrealNetReflection::Publish(Candidate, Error))
                    Finish(false, FText::FromString(Error));
                else if (bActor)
                    Finish(true, FText::Format(LOCTEXT("Created", "已创建并注册 {0}。可在工具菜单预览该 Actor。"),
                                               FText::FromString(ActorName)));
                else
                    Finish(true, LOCTEXT("Compiled", "已编译 C# 并更新反射类型。"));
            }
            return false;
        });
    return true;
}

class FUnrealNetEditorModule final : public IModuleInterface
{
  public:
    void StartupModule() override
    {
        FUnrealNetReflection::Initialize();
        UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FUnrealNetEditorModule::RegisterMenu));
    }

    void ShutdownModule() override
    {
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
        Section.AddMenuEntry(TEXT("UnrealNet.Compile"), LOCTEXT("Compile", "编译 C#"),
            LOCTEXT("CompileTip", "保存脚本后编译原版业务 DLL，下次播放时使用。"), FSlateIcon(),
            FUIAction(FExecuteAction::CreateLambda([] { FUnrealNetActions::Start(TEXT("compile")); }),
                      FCanExecuteAction::CreateStatic(&CanCompile)));
        Section.AddMenuEntry(TEXT("UnrealNet.Methods"), LOCTEXT("Methods", "更新 C# 方法"),
            LOCTEXT("MethodsTip", "将已保存的方法体改动应用到当前脚本实例，下次调用时生效。"), FSlateIcon(),
            FUIAction(FExecuteAction::CreateLambda([] { FUnrealNetActions::Start(TEXT("methods")); }),
                      FCanExecuteAction::CreateStatic(&CanPatch)));
        Section.AddMenuEntry(TEXT("UnrealNet.Patch"), LOCTEXT("Patch", "替换 C# DLL"),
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
