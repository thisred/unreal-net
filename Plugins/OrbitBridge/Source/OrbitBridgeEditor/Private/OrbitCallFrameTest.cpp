#if WITH_DEV_AUTOMATION_TESTS

#include "OrbitCallFrame.h"

#include "Engine/EngineTypes.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrbitCallFrameTest, "Orbit.Editor.CallFrame",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrbitCallFrameTest::RunTest(const FString&)
{
    FOrbitCallFrame Frame;
    int32 Number = -1;
    TestFalse(TEXT("Reject negative slot"), Frame.Put(-1, Number));
    TestFalse(TEXT("Reject slot after return"), Frame.Put(17, Number));
    TestFalse(TEXT("Missing return"), Frame.Get(16, Number));
    TestEqual(TEXT("No default input"), Frame.Transfer(0, 6, &Number, 1, false), -2);
    TestTrue(TEXT("Return accepts negative int"), Frame.Put(16, Number));
    Number = 0;
    TestEqual(TEXT("Read return"), Frame.Transfer(16, 6, &Number, 1, false), 1);
    TestEqual(TEXT("Negative return preserved"), Number, -1);
    TestFalse(TEXT("Cannot change return type"), Frame.Put(16, 1.5f));
    TestEqual(TEXT("Strict transfer type"), Frame.Transfer(16, 7, &Number, 1, true), -2);
    TestTrue(TEXT("Previous return preserved"), Frame.Get(16, Number) && Number == -1);

    FString Text = TEXT("\u5B9D\u7BB1");
    TestTrue(TEXT("Copy text"), Frame.Put(0, Text));
    Text.Reset();
    TestEqual(TEXT("Text copied before reset"), Frame.Transfer(0, 1, nullptr, 0, false), 2);
    TCHAR Broken[] = {0xD800};
    TestEqual(TEXT("Bad string rejected"), Frame.Transfer(0, 1, Broken, 1, true), -4);
    TestTrue(TEXT("Text preserved"), Frame.Get(0, Text) && Text == TEXT("\u5B9D\u7BB1"));
    TestEqual(TEXT("Empty string"), Frame.Transfer(0, 1, nullptr, 0, true), 0);
    TestTrue(TEXT("Read empty string"), Frame.Get(0, Text) && Text.IsEmpty());

    TArray<int32> Counts{2, 3, 5};
    TestEqual(TEXT("Copy int array"), Frame.Transfer(1, 3, Counts.GetData(), Counts.Num(), true), 0);
    Counts[0] = 8;
    TestEqual(TEXT("Short read only measures"), Frame.Transfer(1, 3, Counts.GetData(), 1, false), 3);
    TestEqual(TEXT("No partial copy"), Counts[0], 8);
    TestTrue(TEXT("Read copy"), Frame.Get(1, Counts) && Counts == TArray<int32>{2, 3, 5});
    TestTrue(TEXT("Empty array"), Frame.Put(1, TArray<int32>()));
    TestEqual(TEXT("Zero count"), Frame.Transfer(1, 3, nullptr, 0, false), 0);

    double Point[] = {1.5, -2.25, 65536.125};
    TestEqual(TEXT("Reject short vector"), Frame.Transfer(2, 2, Point, 2, true), -2);
    FVector Offset;
    TestFalse(TEXT("Failed write left no value"), Frame.Get(2, Offset));
    TestEqual(TEXT("Write vector"), Frame.Transfer(2, 2, Point, 3, true), 0);
    TestTrue(TEXT("Read vector"), Frame.Get(2, Offset) && Offset == FVector(Point[0], Point[1], Point[2]));
    TestFalse(TEXT("Unregistered actor"), Frame.Put(3, GetMutableDefault<AActor>()));
    uint64 Key = 1;
    TestEqual(TEXT("Invalid key"), Frame.Transfer(3, 4, &Key, 1, true), -1);
    AActor* Actor = nullptr;
    TestTrue(TEXT("Null actor"), Frame.Put(3, Actor) && Frame.Get(3, Actor) && !Actor);

    EAttachmentRule Rule = EAttachmentRule::SnapToTarget;
    TestTrue(TEXT("Store enum"), Frame.Put(4, Rule));
    uint8 Byte = 254;
    TestEqual(TEXT("Reject undefined enum"), Frame.Transfer(4, 5, &Byte, 1, true), -4);
    TestTrue(TEXT("Enum preserved"), Frame.Get(4, Rule) && Rule == EAttachmentRule::SnapToTarget);
    TestEqual(TEXT("Untyped byte from managed code"), Frame.Transfer(5, 5, &Byte, 1, true), 0);
    TestFalse(TEXT("Validate managed input on Get"), Frame.Get(5, Rule));
    TestTrue(TEXT("Store bool"), Frame.Put(6, true));
    Byte = 2;
    TestEqual(TEXT("Reject noncanonical bool"), Frame.Transfer(6, 8, &Byte, 1, true), -4);
    TestEqual(TEXT("Single-byte bool"), Frame.Transfer(6, 8, &Byte, 1, false), 1);
    TestTrue(TEXT("Bool preserved"), Byte == 1);
    float Scale = std::numeric_limits<float>::infinity();
    TestEqual(TEXT("Reject infinity"), Frame.Transfer(15, 7, &Scale, 1, true), -4);
    TestTrue(TEXT("Final argument"), Frame.Put(15, 1.5f) && Frame.Get(15, Scale) && Scale == 1.5f);

    FOrbitCallFrame Outer;
    FOrbitCallFrame* Active = &Outer;
    TestTrue(TEXT("Stage ref input"), Frame.Put(10, 27));
    {
        TGuardValue<FOrbitCallFrame*> Scope(Active, &Frame);
        Active->PreserveFailure(-3);
        TestFalse(TEXT("Do not commit default return"), Active->Put(16, 0));
        TestEqual(TEXT("Parent failure wins over thunk status"), Active->PreserveFailure(-2), -3);
    }
    TestEqual(TEXT("Preserve failure across apparent success"), Frame.PreserveFailure(0), -3);
    TestEqual(TEXT("Failed call does not expose ref output"), Frame.Transfer(10, 6, &Number, 1, false), -3);
    TestEqual(TEXT("Caller destination preserved"), Number, -1);
    TestTrue(TEXT("Nested failure scoped to one frame"), Active == &Outer && Active->PreserveFailure(0) == 0);
    return true;
}

#endif
