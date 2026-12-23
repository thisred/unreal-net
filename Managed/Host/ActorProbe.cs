using Orbit.Bindings;

namespace Orbit.Host;

internal static class ActorProbe
{
    internal static void VerifyBindings(string evidence, ActorWorld world, AActor target)
    {
        if (world.FindActor(default) != null || !ReferenceEquals(world.FindActor(target.Id), target))
        {
            throw new InvalidOperationException("Actor identity lookup failed.");
        }

        var point = new FVector(1048576.03125, -42.75, 8.5);
        var test = world.SpawnTargetPoint(point);
        ComponentLifetimeProbe.VerifyNativeActor(evidence, world, test, target);
        AutomaticBindingProbe.VerifyActor(evidence, test);
        var scale = new FVector(1.25, 2, 0.125);
        test.SetActorScale3D(scale);
        test.SetActorEnableCollision(false);
        test.SetActorHiddenInGame(true);
        test.SetOwner(target);
        if (!ReferenceEquals(test.GetOwner(), target) || test.GetActorEnableCollision() ||
            test.GetActorLocation() != point || test.GetActorScale3D() != scale ||
            test.GetActorForwardVector() != new FVector(1, 0, 0))
        {
            throw new InvalidOperationException("Actor property round trip failed.");
        }

        Expect<InvalidOperationException>(() => target.SetOwner(test));
        VerifyRotationAndTiming(test);
        test.SetOwner(null);
        test.SetActorEnableCollision(true);
        var origin = target.GetActorLocation();
        var offset = new FVector(origin.X + 3, origin.Y - 4, origin.Z);
        Expect<ArgumentOutOfRangeException>(() => test.SetActorLocation(new FVector(double.NaN, 0, 0)));
        if (test.GetOwner() != null || !test.GetActorEnableCollision() ||
            !test.SetActorLocation(offset, teleport: true) || test.GetActorLocation() != offset ||
            test.GetDistanceTo(target) != 5 || test.GetHorizontalDistanceTo(target) != 5 ||
            test.GetSquaredDistanceTo(target) != 25 || Math.Abs(test.GetDotProductTo(target) + 0.6f) > 0.0001f)
        {
            throw new InvalidOperationException("Actor movement or reference marshaling failed.");
        }
        test.Destroy();
        VerifyExpired(world, test, target);
        File.WriteAllText(Path.Combine(evidence, "actors.txt"), "bindings\n");
    }

    private static void VerifyRotationAndTiming(AActor test)
    {
        Expect<ArgumentOutOfRangeException>(() => test.SetActorRotation(new FRotator(0, double.PositiveInfinity, 0)));
        Expect<ArgumentOutOfRangeException>(() => test.SetActorTickInterval(float.NaN));
        Expect<ArgumentException>(() => test.ActorHasTag("tag\0suffix"));
        test.SetActorTickInterval(0.25f);
        test.SetLifeSpan(30f);
        if (test.GetActorTickInterval() != 0.25f || test.GetLifeSpan() <= 0 || test.GetGameTimeSinceCreation() < 0 ||
            !test.HasAuthority() || test.GetAttachParentActor() != null || test.ActorHasTag("OrbitMissingTag") ||
            !test.SetActorRotation(new FRotator(0, 90, 0), teleportPhysics: true) ||
            Math.Abs(test.GetActorRotation().Yaw - 90) > 1e-6 || Math.Abs(test.GetActorForwardVector().Y - 1) > 1e-6 ||
            Math.Abs(test.GetActorRightVector().X + 1) > 1e-6 || test.GetActorUpVector() != new FVector(0, 0, 1))
        {
            throw new InvalidOperationException("Actor name, scalar or rotation binding failed.");
        }
        test.SetLifeSpan(0);
        test.SetActorRotation(default);
    }

    internal static void VerifyTransition(string evidence, ActorWorld world, AActor previous, AActor current, bool switched,
        bool alreadyExpired)
    {
        // Hover and press can be delivered after native destruction but before the click recreates the target.
        if (alreadyExpired && !switched && ReferenceEquals(previous, current))
        {
            Expect<ObjectDisposedException>(() => previous.GetActorLocation());
            return;
        }
        if (!ReferenceEquals(world.FindActor(current.Id), current))
        {
            throw new InvalidOperationException("The current actor no longer resolves to its managed proxy.");
        }
        if (switched)
        {
            if (!ReferenceEquals(previous, current))
            {
                throw new InvalidOperationException("Hot reload replaced the target actor.");
            }
            File.AppendAllText(Path.Combine(evidence, "actors.txt"), "reused\n");
        }
        else if (!ReferenceEquals(previous, current))
        {
            VerifyExpired(world, previous, current);
            File.AppendAllText(Path.Combine(evidence, "actors.txt"), alreadyExpired ? "native-expired\n" : "expired\n");
        }
    }

    private static void VerifyExpired(ActorWorld world, AActor expired, AActor live)
    {
        if (expired.IsValid() || world.FindActor(expired.Id) != null)
        {
            throw new InvalidOperationException("A destroyed actor is still reachable.");
        }
        Expect<ObjectDisposedException>(() => expired.GetActorLocation());
        Expect<ObjectDisposedException>(() => expired.GetTransform());
        Expect<ObjectDisposedException>(() => expired.GetClassPath());
        Expect<ObjectDisposedException>(() => expired.SetActorLocation(default));
        Expect<ObjectDisposedException>(() => live.GetDistanceTo(expired));
        Expect<ObjectDisposedException>(expired.Destroy);
    }

    internal static void Expect<T>(Action operation) where T : Exception
    {
        try
        {
            operation();
        }
        catch (T)
        {
            return;
        }
        throw new InvalidOperationException($"Expected {typeof(T).Name}.");
    }
}
