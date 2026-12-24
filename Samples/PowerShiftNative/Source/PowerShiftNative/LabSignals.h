#pragma once
#include "CoreMinimal.h"

// One synchronous call per frame. Inputs occupy the low 16 bits, milliseconds the high 15.
namespace Shift
{
enum ESample : int32
{
    Sense = 1,
    Button2 = 2,
    Button3 = 4,
    Foot = 8,
    Resting = 16,
    Grab = 32,
    LetGo = 64,
    RestartSignal = 128,
    Enter2 = 256,
    Enter3 = 512,
    Exit = 1024,
    Lost = 2048
};
enum EState : int32
{
    AutoDoor = 1,
    Latch2 = 2,
    Latch3 = 4,
    Carrying = 8,
    Plate = 16,
    Weighted = 32,
    Finished = 64,
    Second = 128,
    Third = 256,
    Powered2 = 512,
    Powered3 = 1024
};
} // namespace Shift
