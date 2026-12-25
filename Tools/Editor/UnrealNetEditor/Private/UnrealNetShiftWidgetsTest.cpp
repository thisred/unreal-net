#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"

#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "FileHelpers.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Animation/WidgetAnimation.h"
#include "MovieScene.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Components/Button.h"
#include "Components/Image.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "WidgetBlueprint.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftWidgets
{
UWidgetBlueprint* Build(UClass* Parent, const FString& Name, bool bWithIcon)
{
    const FString PackageName = TEXT("/Game/UnrealNet/Tests/") + Name;
    if (FindPackage(nullptr, *PackageName) || FPackageName::DoesPackageExist(PackageName))
        return nullptr;
    // Keep a real /Game class path for the loader without creating a disk asset.
    UPackage* Package = CreatePackage(*PackageName);
    Package->SetFlags(RF_Transient);
    ON_SCOPE_EXIT { Package->SetDirtyFlag(false); };
    auto* BP = Cast<UWidgetBlueprint>(FKismetEditorUtilities::CreateBlueprint(
        Parent, Package, FName(*Name), BPTYPE_Normal, UWidgetBlueprint::StaticClass(),
        UWidgetBlueprintGeneratedClass::StaticClass()));
    if (!BP)
        return nullptr;
    BP->SetFlags(RF_Transient);
    BP->ClearFlags(RF_Standalone);
    UWidgetTree* Tree = BP->WidgetTree;
    if (!Tree)
        return nullptr;
    auto* Root = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("DashboardRoot"));
    if (!Root)
        return nullptr;
    Tree->RootWidget = Root;
    BP->OnVariableAdded(Root->GetFName());
    const auto Add = [&](UWidget* Widget)
    {
        if (!Widget || !Root->AddChild(Widget))
            return false;
        Widget->bIsVariable = true;
        BP->OnVariableAdded(Widget->GetFName());
        return true;
    };
    if (!Add(Tree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("Title"))) ||
        !Add(Tree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("ActionButton"))) ||
        !Add(Tree->ConstructWidget<UProgressBar>(UProgressBar::StaticClass(), TEXT("Meter"))) ||
        (bWithIcon && !Add(Tree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("OptionalIcon")))))
        return nullptr;
    auto* Animation = NewObject<UWidgetAnimation>(BP, TEXT("Charge"), RF_Transactional);
    Animation->SetDisplayLabel(TEXT("Charge"));
    Animation->MovieScene = NewObject<UMovieScene>(Animation, TEXT("Charge"), RF_Transactional);
    Animation->MovieScene->SetPlaybackRange(FFrameNumber(0), 24000);
    BP->Animations.Add(Animation);
    BP->OnVariableAdded(Animation->GetFName());
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP);
    FKismetEditorUtilities::CompileBlueprint(BP, EBlueprintCompileOptions::SkipSave);
    return BP->Status != BS_Error && BP->GeneratedClass && BP->GeneratedClass->GetSuperClass() == Parent ? BP : nullptr;
}

int32 Invoke(UObject& Owner, FName Name, int32 Value)
{
    UFunction* Method = Owner.FindFunction(Name);
    if (!Method)
        return MIN_int32;
    const auto* Input = FindFProperty<FIntProperty>(Method, TEXT("Value"));
    const auto* Output = FindFProperty<FIntProperty>(Method, TEXT("ReturnValue"));
    if (!Input || !Output)
        return MIN_int32;
    FStructOnScope Args(Method);
    void* Data = Args.GetStructMemory();
    Input->SetPropertyValue_InContainer(Data, Value);
    Owner.ProcessEvent(Method, Data);
    return Output->GetPropertyValue_InContainer(Data);
}

bool Bound(UUserWidget& View, FName Name, UClass* Expected, UWidget* Actual, bool bOptional = false)
{
    const auto* Field = FindFProperty<FObjectProperty>(View.GetClass(), Name);
    return Field && Field->GetOwnerClass() == View.GetClass()->GetSuperClass() && Field->PropertyClass == Expected &&
           Field->HasMetaData(bOptional ? TEXT("BindWidgetOptional") : TEXT("BindWidget")) &&
           Field->GetObjectPropertyValue_InContainer(&View) == Actual && View.GetWidgetFromName(Name) == Actual;
}

FString Verify(AActor& Holder, UWidgetBlueprint& BP, int32 Variant)
{
    const auto* Field = FindFProperty<FObjectProperty>(Holder.GetClass(), TEXT("Dashboard"));
    if (!Field || Field->PropertyClass != BP.GeneratedClass->GetSuperClass() ||
        Field->GetObjectPropertyValue_InContainer(&Holder))
        return TEXT("Missing, mistyped or uncleared Dashboard reference.");
    const int32 Result = Invoke(Holder, TEXT("ShowDashboard"), Variant);
    auto* View = Cast<UUserWidget>(Field->GetObjectPropertyValue_InContainer(&Holder));
    ON_SCOPE_EXIT
    {
        if (IsValid(View) && View->IsInViewport())
            View->RemoveFromParent();
        Field->SetObjectPropertyValue_InContainer(&Holder, nullptr);
    };
    if (Result != 10 + Variant || !View || View->GetClass() != BP.GeneratedClass.Get() ||
        !View->IsInViewport() || View->GetWorld() != Holder.GetWorld())
        return FString::Printf(TEXT("ShowDashboard(%d) returned %d or did not add the expected Widget Blueprint."), Variant, Result);
    auto* Title = Cast<UTextBlock>(View->GetWidgetFromName(TEXT("Title")));
    auto* Button = Cast<UButton>(View->GetWidgetFromName(TEXT("ActionButton")));
    auto* Meter = Cast<UProgressBar>(View->GetWidgetFromName(TEXT("Meter")));
    auto* Icon = Cast<UImage>(View->GetWidgetFromName(TEXT("OptionalIcon")));
    if (!Title || !Button || !Meter || (Icon != nullptr) != (Variant == 1) ||
        !Bound(*View, TEXT("Title"), UTextBlock::StaticClass(), Title) ||
        !Bound(*View, TEXT("ActionButton"), UButton::StaticClass(), Button) ||
        !Bound(*View, TEXT("Meter"), UProgressBar::StaticClass(), Meter) ||
        !Bound(*View, TEXT("OptionalIcon"), UImage::StaticClass(), Icon, true))
        return TEXT("BindWidget and BindWidgetOptional did not match the native fields and actual widget tree.");
    if (Title->GetText().ToString() != TEXT("Power level") || Button->GetIsEnabled() || Meter->GetPercent() != .375f)
        return TEXT("The UMG controls did not receive the C# text, enabled state and progress.");
    Title->SetText(FText::FromString(TEXT("UE ready")));
    Button->SetIsEnabled(true);
    Meter->SetPercent(.625f);
    if (Invoke(*View, TEXT("ReadDashboard"), 5) != 12)
        return TEXT("The inherited C# widget function did not see native changes to the controls.");
    if (Invoke(Holder, TEXT("HideDashboard"), 9) != 9 || View->IsInViewport() ||
        Field->GetObjectPropertyValue_InContainer(&Holder))
        return TEXT("RemoveFromParent did not remove the widget or C# retained its reference.");
    return {};
}

class FCheck final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    TStrongObjectPtr<UWidgetBlueprint> Basic;
    TStrongObjectPtr<UWidgetBlueprint> Icon;
    TWeakObjectPtr<AActor> Probe;
    bool bStopping = false;
    bool bOpened = false;
    bool bClicked = false;
    TWeakObjectPtr<AActor> Rules;
    double Deadline = FPlatformTime::Seconds() + 120.0;

    bool Fail(const FString& Reason)
    {
        Test.AddError(Reason);
        if (GEditor->IsPlaySessionInProgress())
            FEndPlayMapCommand().Update();
        return true;
    }

  public:
    FCheck(FAutomationTestBase& InTest, UWidgetBlueprint* InBasic, UWidgetBlueprint* InIcon)
        : Test(InTest), Basic(InBasic), Icon(InIcon) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out in the ShiftWidgets PIE test."));
        if (bStopping)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            Test.AddInfo(TEXT("Verified ShiftWidgets Native."));
            return true;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay())
            return false;
        UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftWidgetsProbe"));
        if (!Type)
            return Fail(TEXT("Missing the prepared ShiftWidgets actor class."));
        if (!Probe.IsValid())
        {
            FActorSpawnParameters Params;
            Params.ObjectFlags = RF_Transient;
            Probe = World->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params);
        }
        const auto* Marker = FindFProperty<FIntProperty>(Type, TEXT("WidgetStage"));
        if (!Probe.IsValid() || !Marker)
            return Fail(TEXT("Missing the ShiftWidgets actor or stage in PIE."));
        if (Marker->GetPropertyValue_InContainer(Probe.Get()) != 1)
            return false;
        const bool bCapture = FParse::Param(FCommandLine::Get(), TEXT("ShiftCapture"));
        if (bCapture && !Rules.IsValid())
        {
            for (TActorIterator<AActor> It(World); It; ++It)
                if (It->GetClass()->GetPathName() == TEXT("/Game/PowerShift/Blueprints/BP_Rules.BP_Rules_C"))
                {
                    Rules = *It;
                    break;
                }
            if (!Rules.IsValid()) return false;
        }
        AActor* Holder = bCapture ? Rules.Get() : Probe.Get();
        const auto* Summary = FindFProperty<FObjectProperty>(Holder->GetClass(), bCapture ? TEXT("Summary") : TEXT("Report"));
        const auto* State = FindFProperty<FIntProperty>(Holder->GetClass(), TEXT("StateFlags"));
        if (!Summary || (bCapture && !State)) return Fail(TEXT("Missing completion state on the test actor."));
        if (!bOpened)
        {
            FString Error = Verify(*Probe.Get(), *Basic.Get(), 0);
            if (Error.IsEmpty()) Error = Verify(*Probe.Get(), *Icon.Get(), 1);
            if (!Error.IsEmpty()) return Fail(Error);
            if (bCapture)
                State->SetPropertyValue_InContainer(Holder, 64); // Finished. Let TickLab build the real completion HUD.
            else if (Invoke(*Probe.Get(), TEXT("OpenReport"), 17) != 17)
                return Fail(TEXT("Could not show the C# completion panel."));
            bOpened = true;
            return false; // Allow Slate to lay out the live panel before inspecting it.
        }
        if (bClicked)
        {
            if (State->GetPropertyValue_InContainer(Holder) == 64) return false;
            if (!World->GetFirstPlayerController() || Summary->GetObjectPropertyValue_InContainer(Holder) ||
                World->GetFirstPlayerController()->ShouldShowMouseCursor())
                return Fail(TEXT("Replay did not release the game panel and restore game input."));
        }
        else
        {
            auto* View = Cast<UUserWidget>(Summary->GetObjectPropertyValue_InContainer(Holder));
            if (bCapture && (!View || !View->GetCachedWidget().IsValid() ||
                View->GetCachedWidget()->GetCachedGeometry().GetLocalSize().X <= 0)) return false;
            auto* Replay = View ? Cast<UButton>(View->GetWidgetFromName(TEXT("Replay"))) : nullptr;
            auto* Headline = View ? Cast<UTextBlock>(View->GetWidgetFromName(TEXT("Headline"))) : nullptr;
            auto* Meter = View ? Cast<UProgressBar>(View->GetWidgetFromName(TEXT("PowerMeter"))) : nullptr;
            if (!Replay || !Headline || !Meter || !View->IsInViewport() ||
                Headline->GetText().ToString() != TEXT("Calibration complete") || Meter->GetPercent() != 1.f)
                return Fail(TEXT("Missing completion panel controls or incorrect state."));
            if (bCapture)
            {
                FString Report;
                TArray<FColor> Pixels;
                FIntVector Size = FIntVector::ZeroValue;
                if (!FParse::Value(FCommandLine::Get(), TEXT("ReportExportPath="), Report) ||
                    !FPaths::IsUnderDirectory(Report, FPaths::ProjectDir() / TEXT("out")) ||
                    !View->GetCachedWidget().IsValid() ||
                    !FSlateApplication::Get().TakeScreenshot(View->GetCachedWidget().ToSharedRef(), Pixels, Size) ||
                    Size.X <= 0 || Size.Y <= 0 || Pixels.Num() != Size.X * Size.Y)
                    return Fail(TEXT("Could not capture the rendered C# panel."));
                for (FColor& Pixel : Pixels) Pixel.A = 255;
                TArray64<uint8> Png;
                FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Png);
                IFileManager::Get().MakeDirectory(*Report, true);
                if (!FFileHelper::SaveArrayToFile(Png, *(Report / TEXT("Summary.png"))))
                    return Fail(TEXT("Could not save the completion panel screenshot."));
            }
            Replay->OnClicked.Broadcast();
            if (bCapture)
            {
                bClicked = true;
                return false;
            }
            if (Invoke(*Probe.Get(), TEXT("CloseReport"), 23) != 23 || View->IsInViewport() ||
                Replay->OnClicked.IsBound() || Summary->GetObjectPropertyValue_InContainer(Probe.Get()))
                return Fail(TEXT("Click callback, event unsubscribe or panel cleanup failed."));
        }
        Probe->Destroy();
        FEndPlayMapCommand().Update();
        bStopping = true;
        return false;
    }
};
} // namespace UnrealNetShiftWidgets

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftWidgetsTest, "UnrealNet.Editor.ShiftWidgets",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftWidgetsTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftWidgets="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftWidgets.ps1 in a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (Mode != TEXT("Native") || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftWidgetsProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftWidgets.ps1 -Prepared in a clean temporary PowerShiftManaged project."));
        return false;
    }
    constexpr TCHAR MapPath[] = TEXT("/Game/PowerShift/Calibration");
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!World || World->GetOutermost()->GetName() != MapPath)
    {
        const FString File = FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
        World = UEditorLoadingAndSavingUtils::LoadMap(File);
    }
    UClass* Parent = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftDashboard"));
    if (!World || World->GetOutermost()->GetName() != MapPath || !IsValid(Parent) ||
        !Parent->HasAnyClassFlags(CLASS_Native) || !Parent->IsChildOf<UUserWidget>())
    {
        AddError(TEXT("Cannot load the map or prepared UShiftDashboard class."));
        return false;
    }
    FModuleManager::LoadModuleChecked<IModuleInterface>(TEXT("UMGEditor"));
    TStrongObjectPtr<UWidgetBlueprint> Basic(UnrealNetShiftWidgets::Build(Parent, TEXT("WBP_ShiftDashboard"), false));
    TStrongObjectPtr<UWidgetBlueprint> Icon(UnrealNetShiftWidgets::Build(Parent, TEXT("WBP_ShiftIcon"), true));
    if (!Basic.IsValid() || !Icon.IsValid())
    {
        AddError(TEXT("Cannot build temporary Widget Blueprints with and without the optional image."));
        return false;
    }
    FStartPIECommand(false).Update();
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftWidgets::FCheck(*this, Basic.Get(), Icon.Get()));
    return true;
}

#endif
