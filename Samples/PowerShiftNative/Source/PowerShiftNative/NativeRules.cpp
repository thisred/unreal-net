#include "NativeRules.h"
#include "LabSignals.h"

int32 ANativeRules::Advance(int32 Inputs)
{
    using namespace Shift;
    const int32 Step = Inputs >> 16;
    int32 &Flags = StateFlags;
    if (Inputs & RestartSignal)
    {
        StableMs = ReleaseMs = DelayMs = 0;
        Flags = (Flags & Finished) ? 0 : Flags & (Second | Third);
        return Flags;
    }
    if (Flags & Finished)
        return Flags;
    if (!(Flags & (Second | Third)))
    {
        if (Inputs & Sense)
            Flags |= AutoDoor;
        if ((Inputs & Enter2) && (Flags & AutoDoor))
            Flags = Second;
    }
    else if (Flags & Second)
    {
        if (Inputs & Button2)
            Flags |= Latch2;
        if (Flags & Latch2)
        {
            DelayMs = FMath::Min(250, DelayMs + Step);
            if (DelayMs >= 250)
                Flags |= Powered2;
        }
        if ((Inputs & Enter3) && (Flags & Powered2))
        {
            Flags = Third;
            DelayMs = 0;
        }
    }
    else
    {
        if (Inputs & Button3)
            Flags |= Latch3;
        if (Flags & Latch3)
        {
            DelayMs = FMath::Min(250, DelayMs + Step);
            if (DelayMs >= 250)
                Flags |= Powered3;
        }
        if ((Inputs & Grab) && (Flags & Powered3))
            Flags |= Carrying;
        if (Inputs & (LetGo | Lost))
            Flags &= ~Carrying;
        const bool bHasContact = (Inputs & Resting) && !(Inputs & Lost) && !(Flags & Carrying);
        StableMs = bHasContact ? FMath::Min(150, StableMs + Step) : 0;
        if (StableMs >= 150)
            Flags |= Weighted;
        else
            Flags &= ~Weighted;
        if ((Inputs & Foot) || (Flags & Weighted))
        {
            Flags |= Plate;
            ReleaseMs = 0;
        }
        else if ((Flags & Plate) && (ReleaseMs += Step) >= ReleaseDelayMs)
        {
            Flags &= ~Plate;
        }
        if ((Inputs & Exit) && (Flags & Weighted))
            Flags |= Finished;
    }
    return Flags;
}
