#if WITH_DEV_AUTOMATION_TESTS

#include "OrbitScriptBuffer.h"

#include "Engine/EngineTypes.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrbitScriptBufferTest, "Orbit.Editor.ScriptBuffer",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrbitScriptBufferTest::RunTest(const FString&)
{
    using Buffer = FOrbitScriptBuffer;
    FString Text;
    TCHAR NonBmp[] = {0xD83D, 0xDE80};
    TestEqual(TEXT("Accept UTF-16 pair"), Buffer::Transfer(Text, 1, NonBmp, 2, true), 0);
    TestEqual(TEXT("Measure in UTF-16 units"), Buffer::Transfer(Text, 1, nullptr, 0, false), 2);
    TCHAR BadText[] = {'A', 0, 'B'};
    TestEqual(TEXT("Reject embedded NUL"), Buffer::Transfer(Text, 1, BadText, 3, true), -4);
    TestEqual(TEXT("Reject unpaired surrogate"), Buffer::Transfer(Text, 1, NonBmp, 1, true), -4);
    TCHAR Out[2] = {};
    TestEqual(TEXT("Short read reports length"), Buffer::Transfer(Text, 1, Out, 1, false), 2);
    TestTrue(TEXT("No partial text"), Out[0] == 0);
    TestEqual(TEXT("Read exact capacity"), Buffer::Transfer(Text, 1, Out, 2, false), 2);
    TestTrue(TEXT("Text preserved"), Out[0] == NonBmp[0] && Out[1] == NonBmp[1]);
    TestEqual(TEXT("Clear string"), Buffer::Transfer(Text, 1, nullptr, 0, true), 0);
    TestTrue(TEXT("Empty string"), Text.IsEmpty());

    FVector Point(1, 2, 3);
    double XYZ[] = {4, 5, std::numeric_limits<double>::quiet_NaN()};
    TestEqual(TEXT("Reject short vector"), Buffer::Transfer(Point, 2, XYZ, 2, true), -2);
    TestEqual(TEXT("Reject NaN vector"), Buffer::Transfer(Point, 2, XYZ, 3, true), -4);
    TestEqual(TEXT("Vector preserved"), Point, FVector(1, 2, 3));
    TestEqual(TEXT("Short vector read"), Buffer::Transfer(Point, 2, XYZ, 2, false), 3);
    TestEqual(TEXT("No partial vector"), XYZ[0], 4.0);

    TArray<int32> Items{10, 20};
    int32 Item = 42;
    TestEqual(TEXT("Wrong type"), Buffer::Transfer(Items, 1, &Item, 1, true), -2);
    TestEqual(TEXT("Missing payload"), Buffer::Transfer(Items, 3, nullptr, 1, true), -2);
    TestEqual(TEXT("Negative length"), Buffer::Transfer(Items, 3, &Item, -1, true), -2);
    TestEqual(TEXT("Excessive length"), Buffer::Transfer(Items, 3, &Item, 65537, true), -2);
    TestTrue(TEXT("Items preserved"), Items == TArray<int32>{10, 20});
    TestEqual(TEXT("Short array read"), Buffer::Transfer(Items, 3, &Item, 1, false), 2);
    TestEqual(TEXT("No partial array"), Item, 42);
    TestEqual(TEXT("Clear array"), Buffer::Transfer(Items, 3, nullptr, 0, true), 0);
    TestTrue(TEXT("Empty array"), Items.IsEmpty());

    TObjectPtr<AActor> Actor = GetMutableDefault<AActor>();
    uint64 Key = 1;
    TestEqual(TEXT("External actor"), Buffer::Transfer(Actor, 4, &Key, 1, false), -3);
    TestEqual(TEXT("Reject invalid handle"), Buffer::Transfer(Actor, 4, &Key, 1, true), -1);
    TestTrue(TEXT("Actor preserved"), Actor.Get() == GetDefault<AActor>());
    Key = 0;
    TestEqual(TEXT("Clear actor"), Buffer::Transfer(Actor, 4, &Key, 1, true), 0);
    TestNull(TEXT("Null actor"), Actor.Get());

    EAttachmentRule Rule = EAttachmentRule::KeepRelative;
    uint8 Raw = static_cast<uint8>(EAttachmentRule::SnapToTarget);
    TestEqual(TEXT("Accept last declared enum"), Buffer::Transfer(Rule, 5, &Raw, 1, true), 0);
    ++Raw;
    TestEqual(TEXT("Reject UHT sentinel"), Buffer::Transfer(Rule, 5, &Raw, 1, true), -4);
    Raw = 255;
    TestEqual(TEXT("Reject unknown enum"), Buffer::Transfer(Rule, 5, &Raw, 1, true), -4);
    TestTrue(TEXT("Enum preserved"), Rule == EAttachmentRule::SnapToTarget);
    return true;
}

#endif
