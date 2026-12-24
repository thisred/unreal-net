#include "UnrealNetBrowser.h"

#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "SourceCodeNavigation.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "UnrealNetBrowser"

namespace UnrealNetBrowser
{
namespace
{
using FRow = TSharedPtr<FType>;

void Navigate(FLocation Location)
{
    if (FPaths::FileExists(Location.File) &&
        !FSourceCodeNavigation::OpenSourceFile(Location.File, Location.Line, Location.Column))
        FPlatformProcess::LaunchFileInDefaultExternalApplication(*Location.File);
}

TSharedRef<SWidget> SourceLink(const FLocation& Location)
{
    return SNew(SHyperlink)
        .Text(FText::FromString(FString::Printf(TEXT("%s  (%d, %d)"),
                            *FPaths::GetCleanFilename(Location.File), Location.Line, Location.Column)))
        .ToolTipText(FText::FromString(Location.File))
        .OnNavigate_Static(&Navigate, Location);
}

class STypeBrowser final : public SCompoundWidget
{
  public:
    SLATE_BEGIN_ARGS(STypeBrowser) {}
    SLATE_END_ARGS()

    void Construct(const FArguments&)
    {
        ChildSlot
        [
            SNew(SBorder).Padding(10)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
                [
                    SAssignNew(Search, SSearchBox)
                    .HintText(LOCTEXT("Filter", "搜索 C# 类型、类别或源文件"))
                    .OnTextChanged_Lambda([this](const FText&) { Filter(); })
                ]
                + SVerticalBox::Slot().FillHeight(1)
                [
                    SNew(SSplitter)
                    + SSplitter::Slot().Value(0.4f)
                    [
                        SAssignNew(List, SListView<FRow>).ListItemsSource(&Rows)
                        .SelectionMode(ESelectionMode::Single)
                        .OnGenerateRow(this, &STypeBrowser::MakeRow)
                        .OnSelectionChanged_Lambda([this](FRow Item, ESelectInfo::Type)
                        {
                            if (Item)
                                Show(Item);
                        })
                    ]
                    + SSplitter::Slot().Value(0.6f)
                    [
                        SNew(SBorder).Padding(12)
                        [
                            SAssignNew(Details, SScrollBox)
                        ]
                    ]
                ]
            ]
        ];
        Reload();
    }

    void Reload()
    {
        bReady = Index.Load();
        Filter();
    }

#if WITH_DEV_AUTOMATION_TESTS
    bool TestSearch()
    {
        if (!bReady || Rows.IsEmpty())
            return false;
        const FString Name = Rows[0]->Name;
        Search->SetText(FText::FromString(TEXT("::no matching C# type::")));
        if (!Rows.IsEmpty())
            return false;
        Search->SetText(FText::FromString(Name));
        return !Rows.IsEmpty() && Selection == Name && List->GetNumItemsSelected() == 1;
    }
#endif

  private:
    FIndex Index;
    bool bReady = false;
    TArray<FRow> Rows;
    TSharedPtr<SSearchBox> Search;
    TSharedPtr<SListView<FRow>> List;
    TSharedPtr<SScrollBox> Details;
    FString Selection;

    TSharedRef<ITableRow> MakeRow(FRow Item, const TSharedRef<STableViewBase>& Table)
    {
        return SNew(STableRow<FRow>, Table).Padding(FMargin(5, 4))
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(STextBlock).Text(FText::FromString(Item->Name)).ToolTipText(FText::FromString(Item->Name))
            ]
            + SVerticalBox::Slot().AutoHeight()
            [
                SNew(STextBlock).Text(FText::FromString(Item->Kind)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
            ]
        ];
    }

    void Filter()
    {
        Rows.Reset();
        const FString Needle = Search->GetText().ToString().TrimStartAndEnd();
        for (auto& Pair : Index.Types)
        {
            auto& Item = Pair.Value;
            if (Needle.IsEmpty() || Item->Name.Contains(Needle) || Item->Kind.Contains(Needle) ||
                FPaths::GetCleanFilename(Item->Location.File).Contains(Needle))
                Rows.Add(Item);
        }
        List->RequestListRefresh();
        FRow Selected = Index.Types.FindRef(Selection);
        if (!Rows.Contains(Selected))
            Selected = Rows.IsEmpty() ? nullptr : Rows[0];
        if (Selected)
            List->SetSelection(Selected);
        else
            List->ClearSelection();
        Show(Selected);
    }

    void Heading(const FText& Label)
    {
        Details->AddSlot().Padding(0, 10, 0, 4)
        [
            SNew(STextBlock).Text(Label).Font(FAppStyle::GetFontStyle(TEXT("BoldFont"))).AutoWrapText(true)
        ];
    }

    void Related(const FText& Label, const TArray<FString>& Targets)
    {
        if (Targets.IsEmpty())
            return;
        Heading(Label);
        for (const FString& Name : Targets)
        {
            Details->AddSlot().Padding(0, 2).HAlign(HAlign_Left)
            [
                SNew(SHyperlink)
                .Text(FText::FromString(Name))
                .IsEnabled(Index.Types.Contains(Name))
                .OnNavigate_Lambda([this, Name]()
                {
                    if (FRow Target = Index.Types.FindRef(Name))
                    {
                        Selection = Name;
                        Search->SetText(FText::GetEmpty());
                        List->SetSelection(Target);
                        List->RequestScrollIntoView(Target);
                    }
                })
            ];
        }
    }

    void Show(const FRow& Item)
    {
        Details->ClearChildren();
        Details->ScrollToStart();
        if (!Diagnostics().IsEmpty())
        {
            Heading(LOCTEXT("Problems", "上次编译诊断"));
            for (const FDiagnostic& Problem : Diagnostics())
            {
                Details->AddSlot().Padding(0, 4).HAlign(HAlign_Left)[ SourceLink(Problem.Location) ];
                Details->AddSlot()[ SNew(STextBlock).Text(FText::FromString(Problem.Message)).AutoWrapText(true) ];
            }
        }
        if (!Item)
        {
            Heading(bReady ? LOCTEXT("Empty", "没有匹配的 C# 类型") :
                             LOCTEXT("NotBuilt", "索引不可用，请停止 PIE 并编译 C#。"));
            return;
        }
        Selection = Item->Name;
        Heading(FText::FromString(Item->Name));
        if (!Item->Location.File.IsEmpty())
            Details->AddSlot().HAlign(HAlign_Left)[ SourceLink(Item->Location) ];
        else
            Details->AddSlot()[ SNew(STextBlock).Text(LOCTEXT("MissingSource", "没有可用的源码位置")) ];
        Related(LOCTEXT("DependsOn", "直接依赖"), Item->Dependencies);
        Related(LOCTEXT("UsedBy", "直接引用此类型"), Item->ReferencedBy);
        auto More = Index.Affected(Item->Name);
        More.RemoveAll([&](const FString& Name) { return Item->ReferencedBy.Contains(Name); });
        Related(LOCTEXT("Impact", "间接引用此类型"), More);
        if (Item->Dependencies.IsEmpty() && Item->ReferencedBy.IsEmpty())
            Heading(LOCTEXT("None", "没有关联的 C# 反射类型"));
    }
};

TWeakPtr<SWindow> Window;
TWeakPtr<STypeBrowser> Browser;
} // namespace

void Open()
{
    if (auto Existing = Window.Pin())
    {
        Refresh();
        Existing->BringToFront();
        return;
    }
    auto Panel = SNew(STypeBrowser);
    auto Dialog = SNew(SWindow).Title(LOCTEXT("Title", "C# 类型与编译诊断"))
        .ClientSize(FVector2D(850, 540))[Panel];
    Browser = Panel;
    Window = Dialog;
    FSlateApplication::Get().AddWindow(Dialog);
}

void Refresh()
{
    if (auto Panel = Browser.Pin())
        Panel->Reload();
}

void Shutdown()
{
    if (auto Existing = Window.Pin())
        Existing->RequestDestroyWindow();
    Window.Reset();
    Browser.Reset();
    Report(FString());
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetBrowserPanelTest, "UnrealNet.Editor.TypeBrowser",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetBrowserPanelTest::RunTest(const FString&)
{
    FIndex Index;
    if (!Index.Load() || Index.Types.IsEmpty())
    {
        AddInfo(TEXT("Skipped. Compile at least one C# class to test the type browser."));
        return true;
    }
    // Construct the actual Slate hierarchy without opening a window or launching the user's IDE.
    auto Panel = SNew(STypeBrowser);
    if (!Panel->TestSearch())
    {
        AddError(TEXT("The type browser could not filter and select a reflected class."));
        return false;
    }
    AddInfo(TEXT("Verified Slate type search and selection."));
    return true;
}
#endif
} // namespace UnrealNetBrowser

#undef LOCTEXT_NAMESPACE
