#if WITH_DEV_AUTOMATION_TESTS

#include "GameplayTagContainer.h"
#include "Internationalization/Text.h"
#include "Misc/AutomationTest.h"
#include "OrbitCallFrame.h"
#include "OrbitScriptBuffer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetNameTypeTest, "UnrealNet.Editor.NameTypes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetNameTypeTest::RunTest(const FString&)
{
    auto Packet = [](auto& Value, int32 Kind)
    {
        TArray<uint8> Bytes;
        const int32 Count = FOrbitScriptBuffer::Transfer(Value, Kind, nullptr, 0, false);
        if (Count > 0)
        {
            Bytes.SetNumUninitialized(Count);
            if (FOrbitScriptBuffer::Transfer(Value, Kind, Bytes.GetData(), Count, false) != Count)
                Bytes.Reset();
        }
        return Bytes;
    };

    FName Name(TEXT("Shift_31"));
    FName Empty;
    auto Data = Packet(Empty, 21);
    TestTrue(TEXT("None is encoded as an empty name"), Data.Num() == 6 && Data[0] == 21 && Data[1] == 1);
    Data = Packet(Name, 21);
    FOrbitCallFrame Frame;
    TestTrue(TEXT("A numbered name survives a frame slot"),
             Frame.Transfer(0, 21, Data.GetData(), Data.Num(), true) == 0 && Frame.Get(0, Empty) && Empty == Name);
    TestTrue(TEXT("A text cannot replace an active name slot"),
             Frame.Transfer(0, 22, Data.GetData(), Data.Num(), true) < 0);

    FText Label = NSLOCTEXT("OrbitNames", "Caption", "Localizable caption");
    FText Restored;
    Data = Packet(Label, 22);
    TestTrue(TEXT("A localized text survives a frame slot"),
             Frame.Transfer(1, 22, Data.GetData(), Data.Num(), true) == 0 && Frame.Get(1, Restored));
    FString OriginalHistory, RestoredHistory;
    FTextStringHelper::WriteToBuffer(OriginalHistory, Label, true, false);
    FTextStringHelper::WriteToBuffer(RestoredHistory, Restored, true, false);
    TestTrue(TEXT("Namespace, key and source survive the wire format"),
             OriginalHistory.StartsWith(TEXT("NSLOCTEXT(")) && OriginalHistory == RestoredHistory);

    FText Literal = FText::AsCultureInvariant(TEXT("LOCTABLE(\"Not a table\", \"Literal\")"));
    Data = Packet(Literal, 22);
    TestTrue(TEXT("Display text is never interpreted as a history"),
             FOrbitScriptBuffer::Transfer(Restored, 22, Data.GetData(), Data.Num(), true) == 0 &&
             Restored.IsCultureInvariant() && Restored.ToString() == Literal.ToString());
    TestTrue(TEXT("A truncated payload cannot overwrite an existing text"),
             FOrbitScriptBuffer::Transfer(Restored, 22, Data.GetData(), Data.Num() - 1, true) < 0 &&
             Restored.ToString() == Literal.ToString());

    FGameplayTag EmptyTag;
    Data = Packet(EmptyTag, 10);
    TestTrue(TEXT("Empty gameplay tag is valid on the wire"),
             Data.Num() == 6 && Data[0] == 23 &&
             FOrbitScriptBuffer::Transfer(EmptyTag, 10, Data.GetData(), Data.Num(), true) == 0 && !EmptyTag.IsValid());
    FName Unknown(TEXT("Orbit.Test.NonexistentGameplayTag_F9AC3B36"));
    Data = Packet(Unknown, 21);
    if (!Data.IsEmpty())
        Data[0] = 23;
    TestTrue(TEXT("An unknown name cannot create a gameplay tag"),
             !Data.IsEmpty() && FOrbitScriptBuffer::Transfer(EmptyTag, 10, Data.GetData(), Data.Num(), true) < 0 &&
             !EmptyTag.IsValid());
    return !HasAnyErrors();
}

#endif
