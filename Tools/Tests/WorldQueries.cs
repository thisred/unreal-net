using Orbit.Bindings;

// Copied only into the disposable FirstGame project by Test-WorldQueries.ps1.
internal static class WorldQueries
{
    internal static async Task VerifyAsync(AActor beacon)
    {
        var world = beacon.World;
        var start = new FVector(0, 10000, 2000);
        var end = start with { X = 400 };
        var center = start with { X = 100 };
        var half = new FVector(10, 10, 10);
        var near = world.SpawnTargetPoint(center);
        var far = world.SpawnTargetPoint(start with { X = 300 });
        try
        {
            var first = AddBox(near);
            var second = AddBox(far);
            await world.NextFrameAsync();

            Require(world.FindActorByTag("Orbit.Managed")?.IsValid() == true &&
                world.FindActorByTag("UnrealNet_NoSuchActor") == null, "lookup by actor tag");
            Require(world.LineTraceSingleByChannel(start, end, out var hit) &&
                hit.BlockingHit && !hit.StartPenetrating && hit.Actor == near && hit.Component == first &&
                Math.Abs(hit.Distance - 80) < 0.1 && Math.Abs(hit.ImpactPoint.X - 80) < 0.1 &&
                hit.ImpactNormal.X < -0.99, "first hit, distance, point and normal");
            Require(world.LineTraceSingleByChannel(start, end, out hit, ignoredActor: near) &&
                hit.Actor == far && hit.Component == second, "ignore actor");
            Require(world.LineTraceSingleByChannel(start, end, out hit, ignoredComponent: first) &&
                hit.Component == second, "ignore component");
            Require(!world.LineTraceSingleByChannel(start, end, out hit, ECollisionChannel.ECC_Camera) &&
                !hit.BlockingHit && hit.Actor == null && hit.Component == null, "miss clears hit");
            Require(!world.LineTraceSingleByChannel(start, end, out _, ignoredActor: far, ignoredComponent: first),
                "combine filters");

            Require(world.SweepBoxByChannel(start, end, half, out hit) &&
                hit.Component == first && Math.Abs(hit.Distance - 70) < 1, "box sweeps by half extent");
            Require(world.SweepBoxByChannel(start, end, half, out hit, ignoredComponent: first) &&
                hit.Component == second, "filtered box sweep");
            Require(world.SweepBoxByChannel(center, end, half, out hit) &&
                hit.Component == first && hit.StartPenetrating, "initial penetration");
            Require(world.OverlapBlockingBoxByChannel(center, half) &&
                !world.OverlapBlockingBoxByChannel(center, half, ignoredActor: near) &&
                !world.OverlapBlockingBoxByChannel(center, half, ignoredComponent: first) &&
                !world.OverlapBlockingBoxByChannel(center, half, ECollisionChannel.ECC_Camera), "blocking overlap");
            Reject<ArgumentOutOfRangeException>(() => world.LineTraceSingleByChannel(
                start with { X = double.NaN }, end, out _));
            Reject<ArgumentOutOfRangeException>(() => world.SweepBoxByChannel(
                start, end, half with { Y = -1 }, out _));
            Reject<ArgumentOutOfRangeException>(() => world.LineTraceSingleByChannel(
                start, end, out _, (ECollisionChannel)255));
            Task.Run(() => Reject<InvalidOperationException>(
                () => world.LineTraceSingleByChannel(start, end, out _))).GetAwaiter().GetResult();

            first.SetCollisionResponseToChannel(ECollisionChannel.ECC_PhysicsBody, ECollisionResponse.ECR_Block);
            second.SetCollisionResponseToChannel(ECollisionChannel.ECC_PhysicsBody, ECollisionResponse.ECR_Block);
            first.SetWorldLocation(end, out hit);
            Require(hit.BlockingHit && hit.Component == second && first.GetComponentLocation().X < 300,
                "swept movement reports the obstacle");
            first.SetWorldLocation(end);
            Require(first.GetComponentLocation() == end, "ordinary movement does not sweep");
            first.DestroyComponent();
            Reject<ObjectDisposedException>(() => world.LineTraceSingleByChannel(start, end, out _, ignoredComponent: first));
            near.Destroy();
            Reject<ObjectDisposedException>(() => world.OverlapBlockingBoxByChannel(center, half, ignoredActor: near));
            VerifyHandle(beacon, second);
            VerifyInput(world);
        }
        finally
        {
            if (near.IsValid()) near.Destroy();
            if (far.IsValid()) far.Destroy();
        }
    }

    private static UBoxComponent AddBox(AActor actor)
    {
        actor.SetActorEnableCollision(true);
        var box = actor.AddComponent<UBoxComponent>();
        box.SetBoxExtent(new FVector(20, 20, 20));
        box.SetCollisionObjectType(ECollisionChannel.ECC_PhysicsBody);
        box.SetCollisionResponseToAllChannels(ECollisionResponse.ECR_Ignore);
        box.SetCollisionResponseToChannel(ECollisionChannel.ECC_Visibility, ECollisionResponse.ECR_Block);
        box.SetCollisionEnabled(ECollisionEnabled.QueryAndPhysics);
        return box;
    }

    private static void VerifyHandle(AActor actor, UBoxComponent box)
    {
        var handle = actor.AddComponent<UPhysicsHandleComponent>();
        try
        {
            Require(handle.GetOwner()?.Id == actor.Id && handle.GetGrabbedComponent() == null, "handle creation");
            box.SetSimulatePhysics(true);
            handle.SetLinearStiffness(32000);
            handle.GrabComponentAtLocationWithRotation(box, box.GetComponentLocation(), default);
            Require(handle.GetGrabbedComponent() == box, "handle grip");
            var target = new FVector(305, 10010, 2050);
            handle.SetTargetLocationAndRotation(target, new FRotator(0, 25, 0));
            handle.GetTargetLocationAndRotation(out var position, out var rotation);
            Require(position == target && Math.Abs(rotation.Yaw - 25) < 0.01, "handle target");
            handle.ReleaseComponent();
            Require(handle.GetGrabbedComponent() == null, "handle release");
        }
        finally
        {
            handle.DestroyComponent();
        }
        Require(!handle.IsValid(), "handle destruction");
        Reject<ObjectDisposedException>(handle.ReleaseComponent);
    }

    private static void VerifyInput(ActorWorld world)
    {
        Require(float.IsFinite(world.GetInputKey("E").AnalogValue), "key sample");
        if (world.GetPlayerPawn(out _) is { } pawn)
        {
            Require(world.GetPlayerPawn()?.Id == pawn.Id && pawn.IsValid(), "borrowed player");
            Reject<NotSupportedException>(pawn.Destroy);
        }
        if (world.TryGetPlayerViewPoint(out var eye, out var view))
            Require(double.IsFinite(eye.X) && double.IsFinite(view.Yaw), "viewpoint");
        const int absent = 99;
        Require(world.GetPlayerPawn(out bool grounded, absent) == null && !grounded &&
            !world.TryGetPlayerViewPoint(out _, out _, absent) &&
            !world.GetInputKey("E", absent).IsDown, "missing local player");
        Reject<ArgumentException>(() => world.GetInputKey("UnrealNet_NoSuchKey"));
    }

    private static void Require(bool condition, string check)
    {
        if (!condition) throw new InvalidOperationException($"World query failed at {check}.");
    }

    private static void Reject<T>(Action action) where T : Exception
    {
        try { action(); }
        catch (T) { return; }
        throw new InvalidOperationException($"Expected {typeof(T).Name}.");
    }
}
