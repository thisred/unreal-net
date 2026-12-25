#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetReflection.h"

#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftMethods
{
constexpr TCHAR MapPath[] = TEXT("/Game/PowerShift/Calibration");
constexpr TCHAR Bonus[] = TEXT("// UnrealNet ShiftMethods PIE fixture\nnamespace PowerShiftManaged;\n")
                          TEXT("internal static class ShiftProbeBonus { internal static int Read() => 1; }\n");

class FCheckMethods final : public IAutomationLatentCommand
{
    enum class EStage
    {
        Setup, Compile, Original, Method, SameFile, NewFile, Signature, Invalid, Reflected, Recovered, NoOp, Stop, Finish
    };
    using EResult = EUnrealNetCompileResult;
    FAutomationTestBase& Test;
    const FString LabSource = FPaths::ProjectDir() / TEXT("Managed/APowerLab.cs");
    const FString Fixture = FPaths::ProjectDir() / TEXT("Managed/ShiftProbeMethods.cs");
    const FString Helper = FPaths::ProjectDir() / TEXT("Managed/ShiftProbeBonus.cs");
    const FString Assembly = FUnrealNetReflection::ManagedRoot() / TEXT("Orbit.Game.dll");
    TArray<uint8> OriginalSource, LoadedDll;
    FString EditedSource, LastFixture;
    TWeakObjectPtr<AActor> Lab, Rules;
    EStage Stage = EStage::Setup;
    EResult Expected = EResult::None;
    int32 Calls = 0, Score = 1;
    double Deadline = FPlatformTime::Seconds() + 120.0;

    bool Fail(const TCHAR* Message)
    {
        Test.AddError(FString::Printf(TEXT("ShiftMethods step %d, result %d: %s"), int32(Stage),
                                     int32(FUnrealNetActions::LastResult()), Message));
        if (GEditor->IsPlaySessionInProgress())
            FEndPlayMapCommand().Update();
        return true;
    }

    bool Advance(EStage Next, EResult Result = EResult::None)
    {
        Stage = Next;
        Expected = Result;
        Deadline = FPlatformTime::Seconds() + 120.0;
        if (Result != EResult::None && !FUnrealNetActions::Start(TEXT("compile")))
            return Fail(TEXT("Could not start Compile C#."));
        return false;
    }

    static bool Matches(const FString& Path, const FString& Code)
    {
        FString Current;
        return FFileHelper::LoadFileToString(Current, *Path) && Current.Equals(Code, ESearchCase::CaseSensitive);
    }

    bool Edit(EStage Next, int32 Value, const TCHAR* Expression, EResult Result = EResult::MethodsUpdated)
    {
        // _read stays bound to the original method. Both its target and the private
        // call count would be reset if the host silently replaced the game assembly.
        FString Code = FString::Printf(
            TEXT("// UnrealNet ShiftMethods PIE fixture\nnamespace PowerShiftManaged;\n")
            TEXT("public sealed partial class APowerLab\n{\n")
            TEXT("    private int _shiftCalls;\n")
            TEXT("    private UShiftRecord? _retired;\n")
            TEXT("    private System.Func<int>? _read;\n")
            TEXT("    private void ShiftProbe()\n    {\n")
            TEXT("        if (_shiftCalls != 0 && (_retired == null || _retired.IsValid())) { Reach = 0; return; }\n")
            TEXT("        for (int i = 0; i < 512; i++) _retired = World.NewObject<UShiftRecord>();\n")
            TEXT("        _read ??= ReadShiftScore;\n")
            TEXT("        Reach = 180 + 20 * ++_shiftCalls + _read();\n    }\n")
            TEXT("    private int ReadShiftScore() => %s;\n"), Expression);
        if (Next >= EStage::Signature)
            Code += TEXT("    private int AdjustShiftScore(int amount, int bias) => amount + bias;\n");
        else if (Next >= EStage::Method)
            Code += TEXT("    private int AdjustShiftScore(int amount) => amount + 1;\n");
        if (Next == EStage::Reflected)
            Code += TEXT("    [Orbit.Contracts.UProperty(0, BlueprintReadWrite = true)] public partial int ShiftProbeValue { get; set; }\n");
        Code += TEXT("}\n");
        if (Next >= EStage::SameFile)
            Code += TEXT("internal static class ShiftProbePair { internal static int Read() => 2; }\n");
        constexpr auto Encoding = FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM;
        if (Next == EStage::NewFile &&
            !FFileHelper::SaveStringToFile(Bonus, *Helper, Encoding, &IFileManager::Get(), FILEWRITE_NoReplaceExisting))
            return Fail(TEXT("Cannot add the standalone C# helper."));
        if ((!LastFixture.IsEmpty() && !Matches(Fixture, LastFixture)) ||
            !FFileHelper::SaveStringToFile(Code, *Fixture, Encoding, &IFileManager::Get(),
                                          LastFixture.IsEmpty() ? FILEWRITE_NoReplaceExisting : FILEWRITE_None))
            return Fail(TEXT("Cannot write the private method fixture."));
        LastFixture = MoveTemp(Code);
        Score = Value;
        return Advance(Next, Result);
    }

    bool Setup()
    {
        if (FPaths::FileExists(Fixture) || FPaths::FileExists(Helper) ||
            !FFileHelper::LoadFileToArray(OriginalSource, *LabSource) ||
            !FFileHelper::LoadFileToString(EditedSource, *LabSource) ||
            EditedSource.ReplaceInline(TEXT("public void RestartChamber() => State.RequestReset = true;"),
                                       TEXT("public void RestartChamber() => ShiftProbe();"), ESearchCase::CaseSensitive) != 1 ||
            !FFileHelper::SaveStringToFile(EditedSource, *LabSource, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
            return Fail(TEXT("Expected a fresh isolated APowerLab source and unused fixture paths."));
        return Edit(EStage::Compile, 1, TEXT("1"), EResult::Compiled);
    }

    bool Restore()
    {
        if (!Matches(Fixture, LastFixture) || !Matches(Helper, Bonus) || !Matches(LabSource, EditedSource) ||
            !FFileHelper::SaveArrayToFile(OriginalSource, *LabSource) || !IFileManager::Get().Delete(*Fixture, true) ||
            !IFileManager::Get().Delete(*Helper, true))
            return Fail(TEXT("Cannot safely restore the isolated app sources."));
        return Advance(EStage::Finish, EResult::Compiled);
    }

  public:
    explicit FCheckMethods(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out waiting for PIE or the compiler."));
        if (FUnrealNetActions::IsBusy())
            return false;
        if (Stage == EStage::Setup)
            return Setup();
        if (Expected != EResult::None && FUnrealNetActions::LastResult() != Expected)
            return Fail(TEXT("Unexpected C# compile result."));
        if (Stage == EStage::Compile)
        {
            if (!FFileHelper::LoadFileToArray(LoadedDll, *Assembly))
                return Fail(TEXT("Cannot capture the PIE baseline DLL."));
            FStartPIECommand(false).Update();
            return Advance(EStage::Original);
        }
        if (Stage == EStage::Stop)
            return GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld ? false : Restore();
        if (Stage == EStage::Finish)
        {
            Test.AddInfo(TEXT("Verified ShiftMethods Methods."));
            return true;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay())
            return false;
        if (Stage == EStage::Original)
        {
            UClass* Native = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.PowerLab"));
            if (!Native)
                return Fail(TEXT("Missing native PowerLab."));
            TActorIterator<AActor> It(World, Native);
            if (!It)
                return false;
            Lab = *It;
        }
        if (!Lab.IsValid() || Lab->GetWorld() != World || Lab->GetClass()->GetName() != TEXT("BP_Calibration_C"))
            return Fail(TEXT("The original PIE Calibration actor was replaced."));
        UClass* Type = Lab->GetClass();
        const auto* Logic = FindFProperty<FObjectProperty>(Type, TEXT("Logic"));
        auto* Owner = Logic ? Cast<AActor>(Logic->GetObjectPropertyValue_InContainer(Lab.Get())) : nullptr;
        if (Stage == EStage::Original)
        {
            if (!Owner)
                return false;
            Rules = Owner;
        }
        TArray<uint8> Current;
        auto* Action = Type->FindFunctionByName(TEXT("RestartChamber"));
        const auto* Reach = FindFProperty<FFloatProperty>(Type, TEXT("Reach"));
        if (!Rules.IsValid() || Rules.Get() != Owner || Owner->GetClass()->GetName() != TEXT("BP_Rules_C") ||
            !Action || Action->NumParms != 0 || !Reach || Type->FindPropertyByName(TEXT("ShiftProbeValue")) ||
            !FFileHelper::LoadFileToArray(Current, *Assembly) || Current != LoadedDll)
            return Fail(TEXT("The rules actor, reflection layout or baseline DLL changed."));
        // A cached managed wrapper must survive a method delta without retaining its native object.
        if (Calls > 0) CollectGarbage(RF_NoFlags, true);
        Lab->ProcessEvent(Action, nullptr);
        const int32 ExpectedValue = 180 + 20 * ++Calls + Score;
        const float Actual = Reach->GetPropertyValue_InContainer(Lab.Get());
        Test.AddInfo(FString::Printf(TEXT("PowerLab %u call %d: %.0f, expected %d."),
                                     Lab->GetUniqueID(), Calls, Actual, ExpectedValue));
        if (Actual != ExpectedValue)
            return Fail(TEXT("Lost private state, cached delegate or last successful method body."));
        switch (Stage)
        {
        case EStage::Original:
            return Edit(EStage::Method, 2, TEXT("AdjustShiftScore(1)"));
        case EStage::Method:
            return Edit(EStage::SameFile, 3, TEXT("AdjustShiftScore(ShiftProbePair.Read())"));
        case EStage::SameFile:
            return Edit(EStage::NewFile, 4, TEXT("AdjustShiftScore(ShiftProbePair.Read() + ShiftProbeBonus.Read())"));
        case EStage::NewFile:
            return Edit(EStage::Signature, 5, TEXT("AdjustShiftScore(ShiftProbePair.Read() + ShiftProbeBonus.Read(), 2)"));
        case EStage::Signature:
            Test.AddExpectedMessage(TEXT("C# 方法更新失败"), ELogVerbosity::Warning);
            return Edit(EStage::Invalid, 5, TEXT("MissingShiftScore()"), EResult::Failed);
        case EStage::Invalid:
            return Edit(EStage::Reflected, 5, TEXT("AdjustShiftScore(6, 3)"), EResult::StopPIE);
        case EStage::Reflected:
            return Edit(EStage::Recovered, 6, TEXT("AdjustShiftScore(ShiftProbePair.Read() + ShiftProbeBonus.Read(), 3)"));
        case EStage::Recovered:
            return Advance(EStage::NoOp, EResult::Unchanged);
        case EStage::NoOp:
            FEndPlayMapCommand().Update();
            return Advance(EStage::Stop);
        default:
            return Fail(TEXT("Unexpected PIE test step."));
        }
    }
};
} // namespace UnrealNetShiftMethods

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftMethodsTest, "UnrealNet.Editor.ShiftMethods",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftMethodsTest::RunTest(const FString&)
{
    using namespace UnrealNetShiftMethods;
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftMethods="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftMethods.ps1 on a prepared temporary PowerShiftManaged copy."));
        return true;
    }
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (Mode != TEXT("Methods") || !FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()).Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty())
    {
        AddError(TEXT("Expected an idle, clean PowerShiftManaged copy under out/."));
        return false;
    }
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!World || World->GetOutermost()->GetName() != MapPath)
    {
        const FString File = FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
        if (!UEditorLoadingAndSavingUtils::LoadMap(File))
        {
            AddError(TEXT("Cannot load the original PowerShift Calibration map."));
            return false;
        }
    }
    AddCommand(new FCheckMethods(*this));
    return true;
}

#endif
