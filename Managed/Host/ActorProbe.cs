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
        test.SetOwner(null);
        test.SetActorEnableCollision(true);
        var origin = target.GetActorLocation();
        var offset = new FVector(origin.X + 3, origin.Y - 4, origin.Z);
        Expect<ArgumentOutOfRangeException>(() => test.SetActorLocation(new FVector(double.NaN, 0, 0)));
        if (test.GetOwner() != null || !test.GetActorEnableCollision() ||
            !test.SetActorLocation(offset, teleport: true) || test.GetActorLocation() != offset ||
            test.GetDistanceTo(target) != 5)
        {
            throw new InvalidOperationException("Actor movement or reference marshaling failed.");
        }
        test.Destroy();
        VerifyExpired(world, test, target);
        File.WriteAllText(Path.Combine(evidence, "actors.txt"), "bindings\n");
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
