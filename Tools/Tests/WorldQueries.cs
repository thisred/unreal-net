using Orbit.Bindings;

// Copied only into the disposable FirstGame project by Test-WorldQueries.ps1.
internal static class WorldQueries
{
    internal static async Task VerifyAsync(QueryLab.AQueryLabBeacon beacon)
    {
        var world = beacon.World;
        const string fontPath = "/Engine/EngineFonts/Roboto";
        var font = await world.LoadAsync<UObject>(fontPath);
        if (beacon.DistanceMoved == 0) beacon.RetainedAsset = font;
        Require(font.IsValid() && font.GetName() == "Roboto" && font.GetClassPath() == "/Script/Engine.Font" &&
            font.GetPathName() == fontPath + ".Roboto" && ReferenceEquals(font, world.Load<UObject>(font.GetPathName())) &&
            ReferenceEquals(beacon.RetainedAsset, font), "untyped asset retained by a UE property across DLL changes");
        var cube = world.Load<UObject>("/Engine/BasicShapes/Cube");
        Require(cube is UStaticMesh && ReferenceEquals(cube, await world.LoadAsync<UStaticMesh>(cube.GetPathName())),
            "generic and typed loads share a proxy");
        Reject<TypeLoadException>(() => world.Load<UDataAsset>(fontPath));
        Reject<TypeLoadException>(() => world.Load<UPrimaryDataAsset>(fontPath));
        Reject<TypeLoadException>(() => world.Load<UDataTable>(fontPath));
        Reject<TypeLoadException>(() => world.Load<UPhysicalMaterial>(fontPath));
        Reject<NotSupportedException>(() => world.Load<ULevel>(fontPath));
        var markerOffset = new FVector(5, 10, 15);
        Require(beacon.Trigger.GetAttachParent() == beacon.GetRootComponent() &&
            beacon.Marker.GetAttachParent() == beacon.Trigger &&
            beacon.GetComponents<UBoxComponent>() is [var single] && single == beacon.Trigger,
            "default component tree and proxy identity");
        Reject<NotSupportedException>(beacon.Trigger.DestroyComponent);
        Require(beacon.Grabber == beacon.GetComponent<UPhysicsHandleComponent>() &&
            beacon.Grabber.GetOwner()?.Id == beacon.Id, "non-scene default component");
        Reject<NotSupportedException>(beacon.Grabber.DestroyComponent);
        if (beacon.DistanceMoved == 0) beacon.Marker.SetRelativeLocation(markerOffset);
        Require(beacon.Marker.GetRelativeTransform().Translation == markerOffset, "default component survives reload");
        VerifySceneInstances(beacon);
        VerifySphere(beacon);
        var start = new FVector(0, 10000, 2000);
        var end = start with { X = 400 };
        var center = start with { X = 100 };
        var half = new FVector(10, 10, 10);
        var near = world.SpawnTargetPoint(center);
        var far = world.SpawnTargetPoint(start with { X = 300 });
        try
        {
            near.SetLifeSpan(30);
            Require(near.GetLifeSpan() > 0, "owned actor lifetime");
            near.SetLifeSpan(0);
            VerifySceneLabels(near);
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
            VerifyComponentLookup(near, start, end);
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
        await VerifyOverlapsAsync(beacon);
        await VerifyEnhancedInputAsync(world);
        await QueryLab.PlayerProbes.VerifyAsync(beacon);
    }

    private static void VerifySceneInstances(QueryLab.AQueryLabBeacon beacon)
    {
        var batch = beacon.DisplayBatch;
        var origin = batch.GetComponentLocation();
        var first = new FTransform(new FVector(0, 0, 500), new FQuat(0, 0, 1, 0), new FVector(2, 1, 1));
        var second = FTransform.Identity with { Translation = new FVector(400, 0, 500) };
        var third = second with { Translation = new FVector(800, 0, 500) };
        if (beacon.DistanceMoved == 0)
        {
            Require(batch.GetAttachParent() == beacon.Marker && batch.AddComponentTag("Scene.Batches"), "default mesh batch");
            batch.SetCollisionEnabled(ECollisionEnabled.NoCollision);
            Require(batch.SetStaticMesh(beacon.World.Load<UStaticMesh>("/Engine/BasicShapes/Cube")), "assign engine cube");
            Require(batch.AddInstance(first) == 0, "single instance index");
        }
        Require(beacon.FindComponentByTag<UInstancedStaticMeshComponent>("scene.batches") == batch &&
            batch.GetInstanceCount() == 1 && batch.GetInstanceTransform(0, out var pose) && pose == first,
            "instance, rotation, scale and tag preserved across reload");
        Require(batch.GetInstanceTransform(0, out var absolute, true) &&
            (absolute.Translation - (origin + first.Translation)).Size() < .01, "instance world coordinates");
        Require(!batch.GetInstanceTransform(-1, out var missing) && missing == FTransform.Identity &&
            !batch.RemoveInstance(4) && !batch.UpdateInstanceTransform(5, third), "invalid single instance index");
        Require(batch.AddInstances([]).Length == 0 && batch.AddInstances([second, third]) is [1, 2] &&
            batch.GetInstanceCount() == 3, "one batch call returns one index per transform");
        Require(batch.GetInstancesOverlappingSphere(origin + second.Translation, 10) is [1] &&
            batch.GetInstancesOverlappingBox(new FVector(790, -10, 490), new FVector(810, 10, 510), false) is [2],
            "instance queries in world and local space");
        Reject<ArgumentOutOfRangeException>(() => batch.AddInstances([second, default]));
        Reject<ArgumentOutOfRangeException>(() => batch.BatchUpdateInstancesTransforms(1, [third, default]));
        Require(!batch.BatchUpdateInstancesTransforms(2, [second, first]) &&
            !batch.BatchUpdateInstancesTransform(1, int.MaxValue, third) &&
            !batch.RemoveInstances([1, 1]) && !batch.RemoveInstances([-1, 2]) &&
            batch.GetInstanceCount() == 3 && batch.GetInstanceTransform(1, out pose) && pose == second &&
            batch.GetInstanceTransform(2, out pose) && pose == third, "batch validation before mutation");
        Require(batch.UpdateInstanceTransform(1, third with { Translation = origin + third.Translation }, worldSpace: true) &&
            batch.GetInstanceTransform(1, out pose) && pose == third &&
            batch.BatchUpdateInstancesTransform(1, 2, first) && batch.GetInstanceTransform(2, out pose) && pose == first &&
            batch.BatchUpdateInstancesTransforms(1, [third, second], markRenderStateDirty: true) &&
            batch.GetInstanceTransform(2, out pose) && pose == second, "single and batch instance updates");
        Require(batch.RemoveInstances([1, 2]) && batch.GetInstanceCount() == 1, "remove unsorted indices");
        var repeated = Enumerable.Repeat(second, 256).ToArray();
        Require(batch.AddInstances(repeated, shouldReturnIndices: false).Length == 0 &&
            batch.GetInstancesOverlappingSphere(second.Translation, 10, false).Length == repeated.Length &&
            batch.GetInstanceCount() == repeated.Length + 1, "large batch and index query");
        Require(batch.RemoveInstances(Enumerable.Range(1, repeated.Length).ToArray()) &&
            batch.GetInstanceCount() == 1, "leave the original instance for the next DLL");
#if GAME_PATCH
        // V2 introduces a different native subclass without changing the original scene or bindings.
        var hierarchy = beacon.AddComponent<UHierarchicalInstancedStaticMeshComponent>();
        try
        {
            Require(hierarchy.SetStaticMesh(batch.GetStaticMesh()) && hierarchy.AddInstances([first, second]) is [0, 1],
                "create a hierarchical mesh using the original mesh asset");
            Require(!hierarchy.BatchUpdateInstancesTransforms(1, [third, first]) &&
                hierarchy.GetInstanceTransform(1, out pose) && pose == second, "no partial hierarchical update");
            Reject<ArgumentOutOfRangeException>(() => hierarchy.GetInstancesOverlappingSphere(default, -1));
            Reject<ArgumentOutOfRangeException>(() => hierarchy.GetInstancesOverlappingBox(new FVector(1, 1, 1), default));
            Reject<ArgumentOutOfRangeException>(() => hierarchy.AddInstance(first with { Translation = new FVector(double.NaN, 0, 0) }));
            Reject<ArgumentOutOfRangeException>(() => hierarchy.RemoveInstances(new int[65537]));
            Require(hierarchy.GetInstanceCount() == 2 && hierarchy.RemoveInstance(1) && hierarchy.GetInstanceCount() == 1,
                "hierarchical removal");
            hierarchy.ClearInstances();
            Require(hierarchy.GetInstanceCount() == 0, "hierarchical clear");
        }
        finally
        {
            if (hierarchy.IsValid()) hierarchy.DestroyComponent();
        }
#endif
    }

    private static void VerifySceneLabels(AActor actor)
    {
        const string tag = "Orbit.SceneLabel";
        var label = actor.AddComponent<UTextRenderComponent>();
        try
        {
            Reject<ArgumentException>(() => label.AddComponentTag("None"));
            Reject<ArgumentException>(() => label.RemoveComponentTag(" "));
            Reject<ArgumentException>(() => label.AddComponentTag("invalid\0name"));
            Require(label.AddComponentTag(tag) && !label.AddComponentTag(tag) && label.ComponentHasTag(tag) &&
                actor.FindComponentByTag<UTextRenderComponent>(tag) == label &&
                actor.FindComponentByTag<UPrimitiveComponent>(tag) == label, "unique tag and typed label lookup");
            Require(label.RemoveComponentTag(tag) && !label.RemoveComponentTag(tag) &&
                actor.FindComponentByTag<UTextRenderComponent>(tag) == null, "remove component tag");
            Require(label.AddComponentTag(tag), "restore component tag");

            var tint = new FLinearColor(.5f, 0, 1, .5f);
            Require(tint.ToFColor(true) == new FColor(188, 0, 255, 128) &&
                tint.ToFColor(false) == new FColor(128, 0, 255, 128), "sRGB conversion and linear alpha");
            label.SetTextRenderColor(tint.ToFColor(true));
            label.SetText("");
            Require(label.GetTextLocalSize() == default && label.GetTextWorldSize() == default, "empty label");
            // Keep Latin characters for the built-in distance field font's limited glyph coverage.
            label.SetText("LAB 03 · 出口");
            label.SetWorldScale3D(new FVector(2, 2, 2));
            var size = label.GetTextLocalSize();
            Require(size.Size() > 0 && (label.GetTextWorldSize() - size * 2).Size() < 0.01, "label bounds and scale");
            Reject<ArgumentNullException>(() => label.SetText(null!));
            Reject<ArgumentException>(() => label.SetText("LAB\0EXIT"));
            Reject<ArgumentException>(() => label.SetText(new string('x', 65537)));
            Require(label.GetTextLocalSize() == size, "invalid label text preserves prior value");
        }
        finally
        {
            if (label.IsValid()) label.DestroyComponent();
        }
        Require(!label.IsValid() && actor.FindComponentByTag<UTextRenderComponent>(tag) == null, "destroy tagged label");
        Reject<ObjectDisposedException>(() => label.SetText("retired"));
    }

    internal static void VerifyProperties(QueryLab.AQueryLabPawn pawn, UCharacterMovementComponent movement, int visit)
    {
        var camera = pawn.ProbeCamera;
        var arm = pawn.ProbeArm;
        Require(camera.GetAttachParent() == arm, "camera attached to spring arm");
#if GAME_PATCH
        // These members are absent from the original DLL. A patch can use them without rebuilding UE.
        arm.CameraLagSpeed = 14;
        Require(arm.CameraLagSpeed == 14 && movement.GetWalkableFloorAngle() > 0, "new API calls in V2");
#endif
        if (visit > 0)
            Require(arm.TargetArmLength == 300 + visit - 1 && camera.bUsePawnControlRotation == (visit == 1) &&
                movement.MaxAcceleration == 3000 + visit - 1, "component properties preserved across reload");
        arm.TargetArmLength = 300 + visit;
        camera.bUsePawnControlRotation = visit % 2 == 0;
        movement.MaxAcceleration = 3000 + visit;
        movement.BrakingDecelerationWalking = 3000;
        movement.MaxStepHeight = 15;
        movement.bOrientRotationToMovement = false;
        movement.MaxSimulationIterations = 10;
        Reject<ArgumentOutOfRangeException>(() => movement.MaxAcceleration = -1);
        Reject<ArgumentOutOfRangeException>(() => movement.MaxStepHeight = float.NaN);
        Reject<ArgumentOutOfRangeException>(() => movement.MaxSimulationIterations = 26);
        Reject<ArgumentOutOfRangeException>(() => movement.MaxSimulationIterations = 0);
        Require(camera.bUsePawnControlRotation == (visit % 2 == 0) && arm.TargetArmLength == 300 + visit &&
            movement.MaxAcceleration == 3000 + visit && movement.BrakingDecelerationWalking == 3000 &&
            movement.MaxStepHeight == 15 && !movement.bOrientRotationToMovement &&
            movement.MaxSimulationIterations == 10 && !movement.bWantsToCrouch, "component property access and limits");
    }

    internal static void VerifyCapsule(UCapsuleComponent capsule)
    {
        float radius = capsule.GetUnscaledCapsuleRadius(), halfHeight = capsule.GetUnscaledCapsuleHalfHeight();
        capsule.GetUnscaledCapsuleSize(out float actualRadius, out float actualHalfHeight);
        Require(actualRadius == radius && actualHalfHeight == halfHeight, "inline capsule size outputs");
        Require(radius > 0 && halfHeight >= radius && capsule.GetScaledCapsuleHalfHeight() > 0,
            "character capsule dimensions");
        Reject<ArgumentOutOfRangeException>(() => capsule.SetCapsuleSize(-1, halfHeight, false));
        Reject<ArgumentOutOfRangeException>(() => capsule.SetCapsuleSize(radius, -1, false));
        Reject<ArgumentOutOfRangeException>(() => capsule.SetCapsuleHalfHeight(-1));
        Reject<ArgumentOutOfRangeException>(() => capsule.SetCapsuleRadius(float.NaN));
        try
        {
            capsule.SetCapsuleSize(radius / 2, halfHeight, false);
            Require(capsule.GetUnscaledCapsuleRadius() == radius / 2 && capsule.GetUnscaledCapsuleHalfHeight() == halfHeight,
                "character capsule resize");
        }
        finally
        {
            capsule.SetCapsuleSize(radius, halfHeight, false);
        }
    }

    private static void VerifySphere(QueryLab.AQueryLabBeacon beacon)
    {
        Reject<NotSupportedException>(() => beacon.AddComponent<UMovementComponent>());
        Reject<NotSupportedException>(() => beacon.AddComponent<UCharacterMovementComponent>());
        // Keep one dynamically created sphere across both reloads. The beacon itself moves between versions.
        var sphere = beacon.DistanceMoved == 0 ? beacon.AddComponent<USphereComponent>() :
            beacon.GetComponent<USphereComponent>() ?? throw new InvalidOperationException("Sphere lost on reload.");
        if (beacon.DistanceMoved == 0)
        {
            sphere.SetWorldLocation(new FVector(0, 30000, 2000));
            sphere.SetCollisionResponseToAllChannels(ECollisionResponse.ECR_Ignore);
            sphere.SetCollisionResponseToChannel(ECollisionChannel.ECC_Visibility, ECollisionResponse.ECR_Block);
            sphere.SetCollisionEnabled(ECollisionEnabled.QueryOnly);
        }
        else
            Require(sphere.GetUnscaledSphereRadius() == (beacon.DistanceMoved == 10 ? 24 : 32), "sphere size survived reload");
        Require(beacon.GetComponents<USphereComponent>() is [var single] && single == sphere &&
            beacon.FindComponent<USphereComponent>(sphere.Id) == sphere, "sphere proxy identity");
        Reject<ArgumentOutOfRangeException>(() => sphere.SetSphereRadius(-1, true));
        float radius = beacon.DistanceMoved switch { 0 => 24, 10 => 32, 35 => 40, _ => throw new InvalidOperationException() };
        sphere.SetSphereRadius(radius, true);
        Require(sphere.GetUnscaledSphereRadius() == radius && sphere.GetScaledSphereRadius() == radius, "sphere radius");
        var center = sphere.GetComponentLocation();
        var offset = new FVector(100, 0, 0);
        Require(beacon.World.LineTraceSingleByChannel(center - offset, center + offset, out var hit) &&
            hit.Actor?.Id == beacon.Id && hit.Component == sphere && Math.Abs(hit.Distance - (100 - radius)) < 0.1,
            "line trace reflects the updated sphere radius");
    }

    private static async Task VerifyEnhancedInputAsync(ActorWorld world)
    {
        const string context = "/Game/OrbitTests/IMC_OrbitProbe.IMC_OrbitProbe";
        const string path = "/Game/OrbitTests/IA_OrbitProbe.IA_OrbitProbe";
        const string name = "IA_OrbitProbe";
        Require(!world.TryBindInputAction(name, ETriggerEvent.Started, _ => { }, out var missing, 99) && missing == null,
            "missing input player");
        Require(!world.TryBindInputAction("IA_Unknown", ETriggerEvent.Started, _ => { }, out _), "missing action");
        Reject<ArgumentOutOfRangeException>(() => world.BindInputAction(name, (ETriggerEvent)3, _ => { }));
        Reject<ArgumentException>(() => world.AddInputMappingContext("/Game/Bad"));
        using var mapping = world.AddInputMappingContext(context, 42);
        using (world.AddInputMappingContext(context, 42)) { }
        Reject<InvalidOperationException>(() => world.AddInputMappingContext(context, 45));

        // Reload can enter mid-press. Adding a mapping may also reset an ongoing action on the next frame.
        // Synchronize on a real release before counting exactly one complete injected press.
        await world.NextFrameAsync();
        bool released = false;
        using (world.BindInputAction(name, ETriggerEvent.Completed, _ => released = true))
        {
            for (int i = 0; i < 24 && !released; i++) await world.NextFrameAsync();
            Require(released, "input release after mapping rebuild");
        }

        int started = 0, triggered = 0, completed = 0, canceled = 0, once = 0;
        bool correctValue = true;
        using var start = world.BindInputAction(path, ETriggerEvent.Started, _ => started++);
        using var end = world.BindInputAction(name, ETriggerEvent.Completed, _ =>
        {
            if (started != 0) completed++;
        });
        IDisposable? oneShot = null;
        oneShot = world.BindInputAction(name, ETriggerEvent.Triggered, _ => { ++once; oneShot!.Dispose(); });
        var removed = world.BindInputAction(path, ETriggerEvent.Triggered, _ => canceled++);
        Task.Run(() => Reject<InvalidOperationException>(removed.Dispose)).GetAwaiter().GetResult();
        removed.Dispose();
        // This closure deliberately lives until retirement. A leaked subscription would pin this game DLL.
        _ = world.BindInputAction(name, ETriggerEvent.Triggered, value =>
        {
            if (started != 0) triggered++;
            correctValue &= value.Type == EInputActionValueType.Axis2D && value.Vector == new FVector(.25, .75, 0);
        });
        for (int i = 0; i < 24 && completed == 0; i++) await world.NextFrameAsync();
        Require(started == 1 && triggered >= 2 && completed == 1 && correctValue && canceled == 0 && once == 1,
            $"Enhanced Input started={started} triggered={triggered} completed={completed} axis={correctValue} removed={canceled} once={once}");
    }

    private static void VerifyComponentLookup(AActor actor, FVector start, FVector end)
    {
        // Cross both native cleanup thresholds and re-query the same components by array and hit.
        var boxes = Enumerable.Range(0, 33).Select(_ => actor.AddComponent<UBoxComponent>()).ToArray();
        var old = boxes[16];
        old.DestroyComponent();
        boxes[16] = AddBox(actor);
        Require(!old.IsValid() && boxes[16].Id != old.Id && actor.FindComponent<UBoxComponent>(old.Id) == null,
            "replacement cannot reuse a retired component ID");
        Require(actor.GetComponents<UBoxComponent>().ToHashSet().SetEquals(boxes), "component proxy identity");
        for (int i = 0; i < 8; ++i)
            Require(actor.World.LineTraceSingleByChannel(start, end, out var hit) && hit.Component == boxes[16],
                "repeated hit reuses the same component");
    }

    private static async Task VerifyOverlapsAsync(QueryLab.AQueryLabBeacon beacon)
    {
        var world = beacon.World;
        var inside = new FVector(0, 20000, 2000);
        var outside = inside with { X = 120 };
        var sensor = beacon.Trigger;
        ConfigureBox(sensor);
        sensor.SetWorldLocation(inside);
        var visitor = world.SpawnTargetPoint(outside);
        try
        {
            var box = AddBox(visitor);
            foreach (var component in new[] { sensor, box })
            {
                component.SetCollisionResponseToChannel(ECollisionChannel.ECC_PhysicsBody, ECollisionResponse.ECR_Overlap);
                component.SetGenerateOverlapEvents(true);
            }
            await world.NextFrameAsync();

            // Leave this game-assembly closure on the persistent sensor. Both retired DLLs must still unload.
            List<ComponentOverlap> events = [];
            _ = sensor.SubscribeOverlap(e => events.Add(e));
            List<bool> onceEvents = [];
            IDisposable? once = null;
            once = sensor.SubscribeOverlap(e =>
            {
                onceEvents.Add(e.IsBegin);
                once!.Dispose();
            });
            int canceled = 0, late = 0, visitorEvents = 0;
            using var dying = box.SubscribeOverlap(_ => visitorEvents++);
            var pending = sensor.SubscribeOverlap(_ => canceled++);
            box.SetWorldLocation(inside);
            box.SetWorldLocation(outside);
            pending.Dispose();
            using var next = sensor.SubscribeOverlap(_ => late++);
            Require(events.Count == 0 && onceEvents.Count == 0, "overlap callbacks are deferred");
            await world.NextFrameAsync();

            Require(events is [{ IsBegin: true }, { IsBegin: false }] && events.All(e =>
                e.Component == sensor && e.OtherActor == visitor && e.OtherComponent == box && !e.FromSweep),
                "same-frame begin and end preserve order and component identity");
            Require(onceEvents is [true] && canceled == 0 && late == 0,
                "overlap self-removal, pending cancellation and late subscription");

            Require(visitorEvents == 2, "both sides received overlap events");
            box.SetWorldLocation(inside);
            Require(box.IsOverlappingComponent(sensor), "visitor reentered the sensor");
            box.SetWorldLocation(outside);
            box.DestroyComponent();
            await world.NextFrameAsync();
            Require(visitorEvents == 2, "destroyed overlap source skips pending callbacks");
            Require(events.Count == 4 && events[2].OtherActor == visitor && events[2].OtherComponent == null &&
                events[3].OtherComponent == null, "expired counterpart does not invalidate the transition");
        }
        finally
        {
            if (visitor.IsValid()) visitor.Destroy();
        }
    }

    private static UBoxComponent AddBox(AActor actor)
    {
        actor.SetActorEnableCollision(true);
        var box = actor.AddComponent<UBoxComponent>();
        ConfigureBox(box);
        return box;
    }

    private static void ConfigureBox(UBoxComponent box)
    {
        box.SetBoxExtent(new FVector(20, 20, 20));
        box.SetCollisionObjectType(ECollisionChannel.ECC_PhysicsBody);
        box.SetCollisionResponseToAllChannels(ECollisionResponse.ECR_Ignore);
        box.SetCollisionResponseToChannel(ECollisionChannel.ECC_Visibility, ECollisionResponse.ECR_Block);
        box.SetCollisionEnabled(ECollisionEnabled.QueryAndPhysics);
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
            Reject<NotSupportedException>(() => pawn.SetLifeSpan(1));
        }
        if (world.GetPlayerController() is { } controller)
        {
            Reject<NotSupportedException>(controller.Destroy);
            Reject<NotSupportedException>(() => controller.SetLifeSpan(1));
        }
        if (world.TryGetPlayerViewPoint(out var eye, out var view))
            Require(double.IsFinite(eye.X) && double.IsFinite(view.Yaw), "viewpoint");
        const int absent = 99;
        Require(world.GetPlayerPawn(out bool grounded, absent) == null && !grounded &&
            world.GetPlayerController(absent) == null && !world.TryGetPlayerViewPoint(out _, out _, absent) &&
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
