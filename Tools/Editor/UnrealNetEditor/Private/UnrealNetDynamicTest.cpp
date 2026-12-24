#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetDynamicClass.h"
#include "UnrealNetReflection.h"

#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "OrbitManagedActor.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/UnrealType.h"

namespace
{
bool VerifyLayoutRollback(UWorld& World, FString& Error)
{
    FUnrealNetDynamicClass Type;
    FUnrealNetClassSpec Initial{TEXT("PlayLab.ARollbackProbe"), TEXT("ARollbackProbe"), 1,
        {{TEXT("Stacks"), TEXT("int32"), TEXT("10"), true}, {TEXT("Weight"), TEXT("float"), TEXT("1.5"), false}}};
    Initial.Functions.Add({TEXT("ComputeCost"), TEXT("Callable"), TEXT("Quantity"), true});
    if (!Type.Update(Initial, Error))
        return false;
    Type.Commit();
    FActorSpawnParameters Params;
    Params.ObjectFlags = RF_Transient;
    AActor* Actor = World.SpawnActor<AActor>(Type.GetClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
    auto* OriginalStacks = FindFProperty<FIntProperty>(Type.GetClass(), TEXT("Stacks"));
    auto* OriginalWeight = FindFProperty<FFloatProperty>(Type.GetClass(), TEXT("Weight"));
    if (!Actor || !OriginalStacks || !OriginalWeight)
        return false;
    OriginalStacks->SetPropertyValue_InContainer(Actor, 91);
    OriginalWeight->SetPropertyValue_InContainer(Actor, 7.25f);
    FUnrealNetClassSpec Candidate{Initial.ManagedName, Initial.NativeName, 2,
        {{TEXT("Weight"), TEXT("int32"), TEXT("5"), true}}};
    Candidate.Functions = Initial.Functions;
    Candidate.Functions.Add({TEXT("OnCostChanged"), TEXT("BlueprintImplementableEvent"), NAME_None, true});
    if (!Type.Update(Candidate, Error) || Type.GetClass()->FindPropertyByName(TEXT("Stacks")) ||
        !Type.GetClass()->FindFunctionByName(TEXT("OnCostChanged")) ||
        !FindFProperty<FIntProperty>(Type.GetClass(), TEXT("Weight")) || !Type.Rollback(Error) ||
        Type.GetClass()->FindFunctionByName(TEXT("OnCostChanged")) || !Type.GetClass()->FindFunctionByName(TEXT("ComputeCost")))
        return false;
    TActorIterator<AActor> It(&World, Type.GetClass());
    auto* Stacks = FindFProperty<FIntProperty>(Type.GetClass(), TEXT("Stacks"));
    auto* Weight = FindFProperty<FFloatProperty>(Type.GetClass(), TEXT("Weight"));
    if (!It || !Stacks || !Weight || !Weight->HasAnyPropertyFlags(CPF_BlueprintReadOnly) ||
        Stacks->GetPropertyValue_InContainer(*It) != 91 || Weight->GetPropertyValue_InContainer(*It) != 7.25f)
        return false;
    return World.DestroyActor(*It);
}

class FDynamicActorTestCommand final : public IAutomationLatentCommand
{
    enum class EPhase
    {
        Create,
        AddFields,
        Play,
        Patch,
        Restore,
        Stop,
        ChangeFields,
        Replay,
        Finish
    };

    FAutomationTestBase& Test;
    FString Source;
    FString Template;
    FString LastWritten;
    TWeakObjectPtr<AActor> Playing;
    TWeakObjectPtr<UEnum> PreviewQuality;
    EPhase Phase = EPhase::Create;
    double Deadline = FPlatformTime::Seconds() + 90.0;

    bool Advance(EPhase Next)
    {
        Phase = Next;
        Deadline = FPlatformTime::Seconds() + 90.0;
        return false;
    }

    bool Fail(const FString& Error)
    {
        Test.AddError(FString::Printf(TEXT("Dynamic Actor phase %d: %s"), static_cast<int32>(Phase), *Error));
        if (GEditor->IsPlaySessionInProgress())
        {
            FEndPlayMapCommand().Update();
        }
        return true;
    }

    static AActor* FindPickup(UWorld* World)
    {
        UClass* Class = FUnrealNetReflection::Find(TEXT("PlayLab.AHotPickup"));
        if (!World || !IsValid(Class) || !Class->IsChildOf(AOrbitManagedActor::StaticClass()))
        {
            return nullptr;
        }
        TActorIterator<AActor> It(World, Class);
        if (!It)
        {
            return nullptr;
        }
        AActor* Pickup = *It;
        ++It;
        return It ? nullptr : Pickup;
    }

    bool EditFields(bool bChangeType)
    {
        FString Current;
        if (!FFileHelper::LoadFileToString(Current, *Source) ||
            !Current.Equals(LastWritten, ESearchCase::CaseSensitive))
        {
            return Fail(TEXT("Actor fixture was edited outside this test. Refusing to overwrite it."));
        }

        // ScriptSurface sorts alphabetically. Accuracy takes the former slot of ActivationCount.
        FString Members = TEXT("    [UProperty(8, BlueprintReadWrite = true)]\n")
            TEXT("    public partial int Accuracy { get; set; }\n")
                TEXT("    [UProperty(BlueprintReadWrite = true)]\n")
                TEXT("    public partial EPreviewQuality Quality { get; set; }\n")
                TEXT("    [UProperty(12, BlueprintReadWrite = true)]\n")
                    TEXT("    public partial int StackCount { get; set; }\n");
        Members += bChangeType ? TEXT("    [UProperty(5, BlueprintReadWrite = true)]\n")
                                     TEXT("    public partial int Power { get; set; }\n")
                               : TEXT("    [UProperty(1.5f, BlueprintReadWrite = true)]\n")
                                     TEXT("    public partial float Power { get; set; }\n")
                                         TEXT("    [UProperty(true, BlueprintReadWrite = true)]\n")
                                             TEXT("    public partial bool Rare { get; set; }\n");
        FString Body = TEXT("ActivationCount++;\n        StackCount += GameEntry.Revision == 2 ? 4 : 2;\n");
        Body += bChangeType ? TEXT("        Power++;\n        Quality = EPreviewQuality.Ultra;")
                            : TEXT("        Power += 0.5f;\n        Rare = !Rare;");

        const TCHAR* Begin = TEXT("    public override void BeginPlay()");
        const TCHAR* Quality = bChangeType
            ? TEXT("[UEnum] public enum EPreviewQuality : byte { Low = 0, High = 17, Ultra = 217 }\n\n[UClass]")
            : TEXT("[UEnum] public enum EPreviewQuality : byte { Low = 0, High = 17 }\n\n[UClass]");
        LastWritten = Template;
        if (LastWritten.ReplaceInline(TEXT("[UClass]"), Quality, ESearchCase::CaseSensitive) != 1 ||
            LastWritten.ReplaceInline(Begin, *(Members + Begin), ESearchCase::CaseSensitive) != 1 ||
            LastWritten.ReplaceInline(TEXT("ActivationCount++;"), *Body, ESearchCase::CaseSensitive) != 2 ||
            !FFileHelper::SaveStringToFile(LastWritten, *Source, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        {
            return Fail(TEXT("Could not update the generated fixture."));
        }
        return FUnrealNetActions::Start(TEXT("compile"))
                   ? Advance(bChangeType ? EPhase::ChangeFields : EPhase::AddFields)
                   : Fail(TEXT("Editor compile did not start."));
    }

    bool PlacePickup()
    {
        UClass* Class = FUnrealNetReflection::Find(TEXT("PlayLab.AHotPickup"));
        if (!IsValid(Class) || !Class->IsChildOf(AOrbitManagedActor::StaticClass()) ||
            !FFileHelper::LoadFileToString(Template, *Source) || !Template.Contains(TEXT("class AHotPickup : AActor")))
        {
            return Fail(TEXT("Expected a newly compiled C# Actor and its source."));
        }
        LastWritten = Template;
        FString Error;
        if (!FUnrealNetReflection::Preview(TEXT("AHotPickup"), Error))
        {
            return Fail(Error);
        }
        AActor* Pickup = FindPickup(GEditor->GetEditorWorldContext().World());
        FIntProperty* Count = FindFProperty<FIntProperty>(Class, TEXT("ActivationCount"));
        if (!Pickup || !Count)
        {
            return Fail(TEXT("Cannot spawn the new Actor or resolve its reflected property."));
        }
        Count->SetPropertyValue_InContainer(Pickup, 37);
        Test.AddInfo(FString::Printf(TEXT("PID %u created %s. Editor ActivationCount=37."),
                                     FPlatformProcess::GetCurrentProcessId(), *Class->GetPathName()));
        return EditFields(false);
    }

    bool CheckEditor()
    {
        // UE may replace the native object during class reinstancing. Resolve the current instance and field offsets.
        AActor* Pickup = FindPickup(GEditor->GetEditorWorldContext().World());
        if (!Pickup)
        {
            return Fail(TEXT("The previously placed Actor is missing or duplicated."));
        }
        UClass* Class = Pickup->GetClass();
        auto* Accuracy = FindFProperty<FIntProperty>(Class, TEXT("Accuracy"));
        auto* Count = FindFProperty<FIntProperty>(Class, TEXT("ActivationCount"));
        auto* Stack = FindFProperty<FIntProperty>(Class, TEXT("StackCount"));
        auto* Power = FindFProperty<FFloatProperty>(Class, TEXT("Power"));
        auto* Rare = FindFProperty<FBoolProperty>(Class, TEXT("bRare"));
        auto* Quality = FindFProperty<FByteProperty>(Class, TEXT("Quality"));
        UEnum* Type = Quality ? Quality->GetIntPropertyEnum() : nullptr;
        if (!Type || !Type->HasAnyFlags(RF_Transient) || Type->GetOutermost() != GetTransientPackage() ||
            Type->NumEnums() != (Phase == EPhase::ChangeFields ? 4 : 3) ||
            Type->GetNameStringByIndex(1) != TEXT("High"))
            return Fail(TEXT("Expected a transient EPreviewQuality with stable High ordinal."));
        if (!Count || Count->GetPropertyValue_InContainer(Pickup) != 37 || !Stack || !Accuracy ||
            Accuracy->GetPropertyValue_InContainer(Pickup) != 8)
        {
            return Fail(TEXT("Missing reflected fields or lost the editor instance override of 37."));
        }

        if (Phase == EPhase::ChangeFields)
        {
            if (Type != PreviewQuality.Get() || Type->GetNameStringByIndex(2) != TEXT("Ultra") ||
                Quality->GetPropertyValue_InContainer(Pickup) != 1)
                return Fail(TEXT("Appending Ultra replaced the enum or lost the editor High override."));
            auto* Integer = FindFProperty<FIntProperty>(Class, TEXT("Power"));
            if (!Integer || Integer->GetPropertyValue_InContainer(Pickup) != 5 || Power ||
                Class->FindPropertyByName(TEXT("bRare")) || Stack->GetPropertyValue_InContainer(Pickup) != 26)
            {
                return Fail(TEXT("Expected removed bRare, new int Power=5 and retained StackCount=26."));
            }
            Test.AddInfo(TEXT("Editor migrated ActivationCount=37 StackCount=26 Power(int)=5 and removed bRare."));
            FStartPIECommand(false).Update();
            return Advance(EPhase::Replay);
        }

        if (Stack->GetPropertyValue_InContainer(Pickup) != 12 || !Power ||
            Power->GetPropertyValue_InContainer(Pickup) != 1.5f || !Rare || !Rare->GetPropertyValue_InContainer(Pickup))
        {
            return Fail(TEXT("Expected StackCount=12 Power(float)=1.5 bRare=true in the editor."));
        }
        if (Phase == EPhase::Stop)
        {
            PreviewQuality = Type;
            Quality->SetPropertyValue_InContainer(Pickup, 1);
            Stack->SetPropertyValue_InContainer(Pickup, 26);
            Power->SetPropertyValue_InContainer(Pickup, 7.25f);
            return EditFields(true);
        }
        Test.AddInfo(
            TEXT("Editor retained ActivationCount=37 and added Accuracy=8 StackCount=12 Power(float)=1.5 bRare=true."));
        FStartPIECommand(false).Update();
        return Advance(EPhase::Play);
    }

    bool CheckPlay()
    {
        UWorld* World = GEditor->PlayWorld;
        if (!World || World->WorldType != EWorldType::PIE || !World->HasBegunPlay())
        {
            return false;
        }
        AActor* Pickup = FindPickup(World);
        if (!Pickup || ((Phase == EPhase::Patch || Phase == EPhase::Restore) && Playing.Get() != Pickup))
        {
            return Fail(TEXT("Missing PIE instance or changed Actor identity across reload."));
        }
        UClass* Class = Pickup->GetClass();
        const auto* Count = FindFProperty<FIntProperty>(Class, TEXT("ActivationCount"));
        const auto* Stack = FindFProperty<FIntProperty>(Class, TEXT("StackCount"));
        if (!Count || !Stack)
        {
            return Fail(TEXT("Missing PIE fields."));
        }
        const int32 Value = Count->GetPropertyValue_InContainer(Pickup);
        const int32 Items = Stack->GetPropertyValue_InContainer(Pickup);
        const bool bReplay = Phase == EPhase::Replay;
        const int32 Expected = Phase == EPhase::Restore ? 40 : Phase == EPhase::Patch ? 39 : 38;
        const int32 ExpectedItems = bReplay ? 28 : Phase == EPhase::Restore ? 20 : Phase == EPhase::Patch ? 18 : 14;
        if (Value == Expected - 1 && (Phase == EPhase::Patch || Phase == EPhase::Restore))
        {
            return false;
        }
        if (Value != Expected || Items != ExpectedItems)
        {
            return Fail(FString::Printf(TEXT("PIE expected count/stack %d/%d, got %d/%d"), Expected, ExpectedItems,
                                        Value, Items));
        }
        if (bReplay)
        {
            const auto* Power = FindFProperty<FIntProperty>(Class, TEXT("Power"));
            if (!Power || Power->GetPropertyValue_InContainer(Pickup) != 6 || Class->FindPropertyByName(TEXT("bRare")))
            {
                return Fail(TEXT("The C# script did not bind to the changed layout on replay."));
            }
            const auto* Quality = FindFProperty<FByteProperty>(Class, TEXT("Quality"));
            if (!Quality || Quality->GetPropertyValue_InContainer(Pickup) != 2)
                return Fail(TEXT("Expected C# Ultra=217 to map to K2 ordinal 2."));
            Test.AddInfo(TEXT("Appended a transient enum entry and used it in PIE."));
        }
        else
        {
            const auto* Power = FindFProperty<FFloatProperty>(Class, TEXT("Power"));
            const auto* Rare = FindFProperty<FBoolProperty>(Class, TEXT("bRare"));
            if (!Power || Power->GetPropertyValue_InContainer(Pickup) != 1.5f + (Value - 37) * 0.5f || !Rare ||
                Rare->GetPropertyValue_InContainer(Pickup) != (Value == 39))
            {
                return Fail(TEXT("PIE float or boolean did not round-trip through the C# script."));
            }
        }
        Test.AddInfo(FString::Printf(TEXT("PIE AHotPickup %u ActivationCount=%d StackCount=%d"), Pickup->GetUniqueID(),
                                     Value, Items));
        if (Phase == EPhase::Play)
        {
            Playing = Pickup;
            return FUnrealNetActions::Start(TEXT("patch")) ? Advance(EPhase::Patch) : Fail(TEXT("Patch failed."));
        }
        if (Phase == EPhase::Patch)
        {
            return FUnrealNetActions::Start(TEXT("restore")) ? Advance(EPhase::Restore) : Fail(TEXT("Restore failed."));
        }
        FEndPlayMapCommand().Update();
        return Advance(bReplay ? EPhase::Finish : EPhase::Stop);
    }

  public:
    explicit FDynamicActorTestCommand(FString InSource, FAutomationTestBase& InTest)
        : Test(InTest), Source(MoveTemp(InSource))
    {
    }

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
        {
            return Fail(TEXT("Timed out."));
        }
        if (FUnrealNetActions::IsBusy())
        {
            return false;
        }
        if (!FUnrealNetActions::Succeeded())
        {
            return Fail(TEXT("Editor action failed. See LogUnrealNetEditor."));
        }
        if (Phase == EPhase::Create)
        {
            return PlacePickup();
        }
        if (Phase == EPhase::Stop || Phase == EPhase::Finish)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
            {
                return false;
            }
            if (Phase == EPhase::Finish)
            {
                Test.AddInfo(FString::Printf(TEXT("PID %u verified new and changed C# Actor layouts."),
                                             FPlatformProcess::GetCurrentProcessId()));
                return true;
            }
            return CheckEditor();
        }
        return Phase == EPhase::AddFields || Phase == EPhase::ChangeFields ? CheckEditor() : CheckPlay();
    }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetDynamicActorTest, "UnrealNet.Editor.DynamicActor",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetDynamicActorTest::RunTest(const FString&)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("UnrealNetDynamicFixture")))
    {
        AddInfo(TEXT("Skipped. This test requires -UnrealNetDynamicFixture in a fresh temporary PlayLab project."));
        return true;
    }
    const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    const FString Source = Folder / TEXT("Managed/AHotPickup.cs");
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (!GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !Folder.Contains(TEXT("/out/")) || FCString::Strcmp(FApp::GetProjectName(), TEXT("PlayLab")) != 0 ||
        FPaths::FileExists(Source) || !FAutomationEditorCommonUtils::CreateNewMap())
    {
        AddError(TEXT("A new out/.../PlayLab fixture with no AHotPickup.cs and an idle editor is required."));
        return false;
    }
    FString Error;
    if (!VerifyLayoutRollback(*GEditor->GetEditorWorldContext().World(), Error))
    {
        AddError(TEXT("Failed to roll back a removed and a retyped property: ") + Error);
        return false;
    }
    AddInfo(TEXT("Layout rollback recovered Stacks=91, read-only Weight(float)=7.25 and ComputeCost, and removed OnCostChanged."));
    if (!FUnrealNetActions::Start(TEXT("actor"), TEXT("AHotPickup")))
    {
        AddError(TEXT("Failed to start Actor creation."));
        return false;
    }
    AddCommand(new FDynamicActorTestCommand(Source, *this));
    return true;
}

#endif
