#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "OrbitCallFrame.h"
#include "OrbitScriptBuffer.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetMathTypeTest, "UnrealNet.Editor.MathTypes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetMathTypeTest::RunTest(const FString&)
{
    // This value rounds to 1.0 if either direction goes through a float.
    constexpr double Precise = 1.0000000000000002;
    constexpr int32 DoubleKind = FOrbitScriptBuffer::DoubleKind;
    double DoubleInput = 0;
    double DoubleResult = 0;
    double InvalidDouble = std::numeric_limits<double>::infinity();
    FOrbitCallFrame DoubleFrame;
    TestTrue(TEXT("Exact double argument, return value and atomic invalid writes"),
             DoubleFrame.Put(0, Precise) &&
             DoubleFrame.Transfer(0, DoubleKind, &DoubleInput, 1, false) == 1 && DoubleInput == Precise &&
             DoubleFrame.Transfer(16, DoubleKind, &DoubleInput, 1, true) == 0 &&
             DoubleFrame.Transfer(16, DoubleKind, &InvalidDouble, 1, true) < 0 &&
             DoubleFrame.Transfer(16, DoubleKind, &DoubleInput, 0, true) < 0 &&
             DoubleFrame.Get(16, DoubleResult) && DoubleResult == Precise);

    // Compare with the exact managed wire format, including array element framing.
    const auto Verify = []<typename T, typename V, size_t N>(T Value, uint8 Tag, const V (&Parts)[N])
    {
        constexpr int32 Length = 1 + sizeof(Parts);
        uint8 Bytes[Length] = {};
        if (FOrbitScriptBuffer::Transfer(Value, 10, nullptr, 0, false) != Length ||
            FOrbitScriptBuffer::Transfer(Value, 10, Bytes, Length, false) != Length ||
            Bytes[0] != Tag || FMemory::Memcmp(Bytes + 1, Parts, sizeof(Parts)))
            return false;
        T Decoded{};
        if (FOrbitScriptBuffer::Transfer(Decoded, 10, Bytes, Length, true) || !Decoded.Equals(Value))
            return false;
        Bytes[0] = 0;
        if (FOrbitScriptBuffer::Transfer(Decoded, 10, Bytes, Length, true) >= 0 || !Decoded.Equals(Value))
            return false;
        Bytes[0] = Tag;
        TArray<T> Values{Value};
        uint8 Array[Length + 8] = {};
        if (FOrbitScriptBuffer::Transfer(Values, 11, Array, sizeof(Array), false) != int32(sizeof(Array)) ||
            Array[0] != 1 || Array[4] != Length || FMemory::Memcmp(Array + 8, Bytes, Length))
            return false;
        FOrbitCallFrame Frame;
        TArray<T> Output;
        return Frame.Put(0, Value) && Frame.Put(1, Values) &&
               Frame.Transfer(2, 10, Bytes, Length, true) == 0 &&
               Frame.Get(2, Decoded) && Decoded.Equals(Value) && Frame.Get(1, Output) &&
               Output.Num() == 1 && Output[0].Equals(Value) &&
               FOrbitScriptBuffer::Transfer(Output, 11, Array, sizeof(Array) - 1, true) < 0 &&
               Output.Num() == 1 && Output[0].Equals(Value);
    };

    const double Angles[] = {12.5, -33, 62};
    TestTrue(TEXT("Pitch, yaw and roll"), Verify(FRotator(12.5, -33, 62), 18, Angles));
    const double Pose[] = {11, -22, 33, .5, -.5, .5, .5, 1, 2, -3};
    TestTrue(TEXT("Translation, quaternion and scale"),
             Verify(FTransform(FQuat(.5, -.5, .5, .5), FVector(11, -22, 33), FVector(1, 2, -3)), 19, Pose));
    const float Tint[] = {.5f, .25f, 2.f, .125f};
    TestTrue(TEXT("Linear HDR color and alpha"), Verify(FLinearColor(.5f, .25f, 2.f, .125f), 20, Tint));

    uint8 Invalid[81] = {19};
    FTransform Unchanged = FTransform::Identity;
    TestTrue(TEXT("An invalid quaternion cannot replace the transform"),
             FOrbitScriptBuffer::Transfer(Unchanged, 10, Invalid, sizeof(Invalid), true) < 0 &&
             Unchanged.Equals(FTransform::Identity));
    return !HasAnyErrors();
}

#endif
