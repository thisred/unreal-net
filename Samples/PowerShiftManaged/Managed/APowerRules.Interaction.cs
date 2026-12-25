using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

public sealed partial class APowerRules
{
    // The component lives in UE. Reacquire it after a DLL swap, including a grab in progress.
    private UStaticMeshComponent? _crate;
    private UPhysicsHandleComponent? _handle;
    [UProperty(false, BlueprintReadWrite = true)] public partial bool HasMoved { get; set; }

    private UPhysicsHandleComponent CarryHandle()
    {
        if (_handle is { } cached && cached.IsValid()) return cached;
        var handle = GetComponent<UPhysicsHandleComponent>() ?? AddComponent<UPhysicsHandleComponent>();
        handle.SetLinearStiffness(32000);
        handle.SetLinearDamping(1300);
        handle.SetAngularStiffness(12000);
        handle.SetAngularDamping(700);
        handle.SetInterpolationSpeed(18);
        return _handle = handle;
    }

    [UFunction]
    public bool TickLab(float deltaSeconds, float reach, bool requestReset)
        => UpdateLab(deltaSeconds, reach, requestReset, ref State.ResetTime, out _, out _, out _, out _, out _);

    [UFunction]
    public bool UpdateLab(float deltaSeconds, float reach, bool requestReset, ref float resetTime,
        out int inputs, out int prompt, out int nextState, out bool seated, out bool blocked)
    {
        inputs = prompt = 0;
        int previous = nextState = StateFlags;
        seated = blocked = false;
        var pawn = World.GetPlayerPawn(out bool grounded);
        if (_crate == null || !_crate.IsValid())
            _crate = World.FindActorByTag("PowerShift.Lab")?.FindComponentByTag<UStaticMeshComponent>("PowerShift.Crate");
        var crate = _crate;
        if (pawn == null || crate == null || !World.TryGetPlayerViewPoint(out var eye, out var aim))
            return false;

        Walkthrough(deltaSeconds, pawn, crate, ref requestReset);

        // A negative progress marks a consumed long press until R is released.
        if (!World.GetInputKey("R").IsDown) resetTime = 0;
        else if (resetTime >= 0) resetTime += deltaSeconds;
        bool restart = requestReset || Summary?.ReplayRequested == true || resetTime >= 1;
        if (restart) resetTime = -1;
        // A room reset keeps checkpoint progress. Only replaying a finished run starts a new clock.
        if ((previous & Finished) == 0) State.RunSeconds += deltaSeconds;
        else if (restart) State.RunSeconds = 0;

        if (Fight(deltaSeconds, pawn, eye, aim, restart))
        {
            PresentHud(previous, 0, false, resetTime);
            return true;
        }
        if (restart && (previous & Finished) != 0 && Encounter == Cleared) BeginEncounter();

        var position = crate.GetComponentLocation();
        UPrimitiveComponent? focus = null;
        if (!restart && (previous & Finished) == 0)
        {
            if ((previous & Carrying) != 0)
                Carry(pawn, crate, eye, aim, position, out seated, out blocked);
            else if (World.LineTraceSingleByChannel(eye, eye + aim.Vector() * reach, out var hit, ignoredActor: pawn))
                focus = hit.Component;
        }

        var player = pawn.GetActorLocation();
        AdvanceFrame(deltaSeconds, player, position, (float)crate.GetPhysicsLinearVelocity("").Size(),
            grounded, focus?.ComponentHasTag("PowerShift.Circuit") == true,
            focus?.ComponentHasTag("PowerShift.Locker") == true, focus == crate,
            World.GetInputKey("E").WasJustPressed, blocked, seated, restart, out inputs, out prompt, out nextState);

        if ((inputs & (Reset | Lost)) != 0 || ((previous ^ nextState) & Carrying) != 0)
        {
            var handle = CarryHandle();
            if ((nextState & Carrying) != 0)
            {
                crate.SetCollisionResponseToChannel(ECollisionChannel.ECC_Pawn, ECollisionResponse.ECR_Ignore);
                handle.GrabComponentAtLocationWithRotation(crate, position, default);
                Carry(pawn, crate, eye, aim, position, out seated, out blocked);
            }
            else
            {
                handle.ReleaseComponent();
                crate.SetCollisionResponseToChannel(ECollisionChannel.ECC_Pawn, ECollisionResponse.ECR_Block);
                if ((inputs & (Reset | Lost)) != 0)
                    crate.SetWorldLocationAndRotation(new FVector(3750, 450, 41), default, teleport: true);
                else if (seated)
                    crate.SetWorldLocationAndRotation(PadCenter, default, teleport: true);
                crate.SetPhysicsLinearVelocity(default, false, "");
                crate.SetPhysicsAngularVelocityInDegrees(default, false, "");
                crate.WakeAllRigidBodies();
                seated = blocked = false;
            }
        }
        if (restart) HasMoved = false;
        else if (!HasMoved && (player.X > 150 || Math.Abs(player.Y) > 30)) HasMoved = true;
        UpdateDevices(deltaSeconds, pawn, crate, inputs, previous, nextState);
        UpdateVisuals(previous, nextState, prompt, deltaSeconds, restart, seated, crate);
        State.Seated = seated;
        State.Blocked = blocked;
        PresentHud(nextState, prompt, !HasMoved, resetTime);
        return true;
    }

    private static readonly FVector PadCenter = new(3200, 0, 41);

    private void Carry(AActor pawn, UPrimitiveComponent crate, FVector eye, FRotator aim, FVector position,
        out bool seated, out bool blocked)
    {
        var flat = new FRotator(0, aim.Yaw, 0).Vector();
        double down = Math.Clamp(-Math.IEEERemainder(aim.Pitch, 360), 0, 85);
        var target = eye + flat * (155 - 50 * down / 85);
        target = target with { Z = Math.Max(46, eye.Z - 54 - down * 1.3) };
        var from = eye with { Z = target.Z };
        if (World.SweepBoxByChannel(from, target, new FVector(42, 42, 40), out var hit,
                ignoredActor: pawn, ignoredComponent: crate))
            target = hit.Location - flat * 2;
        CarryHandle().SetTargetLocationAndRotation(target, default);

        seated = FVector.Dist2D(position, PadCenter) < 64 && FVector.Dist2D(eye, PadCenter) > 98;
        var place = seated ? PadCenter : position;
        blocked = FVector.Dist2D(eye, place) < 99 || hit.StartPenetrating ||
            World.OverlapBlockingBoxByChannel(place, new FVector(39, 39, 39), ignoredActor: pawn, ignoredComponent: crate);
    }
}
