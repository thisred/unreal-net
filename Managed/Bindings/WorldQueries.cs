using System.Runtime.InteropServices;

namespace Orbit.Bindings;

/// <summary>A snapshot. Actor and component are borrowed proxies and can expire after the query.</summary>
public readonly record struct FHitResult(
    AActor? Actor, UPrimitiveComponent? Component, FVector Location, FVector ImpactPoint,
    FVector Normal, FVector ImpactNormal, float Distance, float Time, bool BlockingHit, bool StartPenetrating);

[StructLayout(LayoutKind.Sequential)]
internal struct NativeHit
{
    internal ulong Actor, Component;
    internal FVector Location, ImpactPoint, Normal, ImpactNormal;
    internal float Distance, Time;
    internal uint BlockingHit, StartPenetrating;
}

public sealed unsafe partial class ActorWorld
{
    /// <summary>Read up to 512 positions in input order in one game-thread call. Errors leave the destination untouched.</summary>
    public void GetActorLocations(ReadOnlySpan<AActor> actors, Span<FVector> destination)
    {
        if (actors.Length > 512) throw new ArgumentOutOfRangeException(nameof(actors));
        if (destination.Length < actors.Length) throw new ArgumentException("Provide one result per actor.", nameof(destination));
        if (actors.IsEmpty) return;
        ulong* keys = stackalloc ulong[actors.Length];
        for (int i = 0; i < actors.Length; i++)
        {
            if (!ReferenceEquals(actors[i]?.World, this)) throw new ArgumentException("Expected actors in this world.", nameof(actors));
            keys[i] = actors[i].Id.Key;
        }
        var read = (delegate* unmanaged[Cdecl]<uint, ulong*, int, FVector*, int>)Function(GetActorLocationsSlot);
        fixed (FVector* output = destination) AActor.Check(read(_mount, keys, actors.Length, output));
    }

    private enum QueryKind : byte { Line, SweepBox, OverlapBox }

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeQuery
    {
        internal FVector Start, End, HalfExtent;
        internal FRotator Rotation;
        internal ulong IgnoredActor, IgnoredComponent;
        internal ECollisionChannel Channel;
        internal byte TraceComplex;
        internal QueryKind Kind;
    }

    /// <summary>Find the first live actor with this UE actor tag. Use a unique tag and cache the result.</summary>
    public AActor? FindActorByTag(string tag)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(tag);
        if (tag.Length > 1023 || tag.Contains('\0'))
            throw new ArgumentException("Invalid UE actor tag.", nameof(tag));
        var find = (delegate* unmanaged[Cdecl]<uint, char*, int, ulong*, int>)Function(FindActorByTagSlot);
        ulong key;
        fixed (char* text = tag)
        {
            AActor.Check(find(_mount, text, tag.Length, &key));
        }
        return BorrowedActor(key);
    }

    /// <summary>Return the first blocking hit along a world-space segment, or false and a default hit.</summary>
    public bool LineTraceSingleByChannel(FVector start, FVector end, out FHitResult hit,
        ECollisionChannel channel = ECollisionChannel.ECC_Visibility, AActor? ignoredActor = null,
        UPrimitiveComponent? ignoredComponent = null, bool traceComplex = false)
    {
        return Query(QueryKind.Line, start, end, default, default, channel, ignoredActor, ignoredComponent, traceComplex, out hit);
    }

    /// <summary>Sweep a box with fixed orientation. Location is its center at contact, ImpactPoint is on the surface.</summary>
    public bool SweepBoxByChannel(FVector start, FVector end, FVector halfExtent, out FHitResult hit,
        ECollisionChannel channel = ECollisionChannel.ECC_Visibility, AActor? ignoredActor = null,
        UPrimitiveComponent? ignoredComponent = null, bool traceComplex = false, FRotator rotation = default)
    {
        return Query(QueryKind.SweepBox, start, end, halfExtent, rotation, channel, ignoredActor, ignoredComponent, traceComplex, out hit);
    }

    /// <summary>Test for blocking geometry inside a box without moving it or collecting overlaps.</summary>
    public bool OverlapBlockingBoxByChannel(FVector center, FVector halfExtent,
        ECollisionChannel channel = ECollisionChannel.ECC_Visibility, AActor? ignoredActor = null,
        UPrimitiveComponent? ignoredComponent = null, bool traceComplex = false, FRotator rotation = default)
    {
        return Query(QueryKind.OverlapBox, center, center, halfExtent, rotation, channel, ignoredActor, ignoredComponent, traceComplex, out _);
    }

    private bool Query(QueryKind kind, FVector start, FVector end, FVector halfExtent, FRotator rotation,
        ECollisionChannel channel, AActor? ignoredActor, UPrimitiveComponent? ignoredComponent, bool traceComplex, out FHitResult hit)
    {
        start.Validate();
        end.Validate();
        if (kind != QueryKind.Line)
        {
            rotation.Validate();
            halfExtent.Validate();
            if (halfExtent.X is <= 0 or > float.MaxValue || halfExtent.Y is <= 0 or > float.MaxValue ||
                halfExtent.Z is <= 0 or > float.MaxValue)
                throw new ArgumentOutOfRangeException(nameof(halfExtent));
        }
        if (!Enum.IsDefined(channel))
            throw new ArgumentOutOfRangeException(nameof(channel));
        if (ignoredActor != null && !ReferenceEquals(ignoredActor.World, this))
            throw new ArgumentException("The actor belongs to a different world.", nameof(ignoredActor));

        NativeQuery query = new()
        {
            Start = start, End = end, HalfExtent = halfExtent, Rotation = rotation,
            IgnoredActor = ignoredActor?.Id.Key ?? 0,
            IgnoredComponent = ignoredComponent?.GetNativeKey(this) ?? 0,
            Channel = channel, TraceComplex = traceComplex ? (byte)1 : (byte)0, Kind = kind
        };
        var call = (delegate* unmanaged[Cdecl]<uint, NativeQuery*, NativeHit*, int>)Function(QueryCollisionSlot);
        NativeHit result;
        AActor.Check(call(_mount, &query, &result));
        hit = result.BlockingHit != 0 && kind != QueryKind.OverlapBox ? DecodeHit(result) : default;
        return result.BlockingHit != 0;
    }

    private AActor? BorrowedActor(ulong key)
    {
        if (key == 0) return null;
        if (key >> 32 != _mount)
            throw new InvalidOperationException("UE returned an actor outside the current world.");
        return _actors.Get(this, new ActorId(key));
    }

    internal FHitResult DecodeHit(in NativeHit hit)
    {
        return new(BorrowedActor(hit.Actor), hit.Component == 0 ? null : GetComponentProxy<UPrimitiveComponent>(hit.Component),
            hit.Location, hit.ImpactPoint, hit.Normal, hit.ImpactNormal, hit.Distance, hit.Time,
            hit.BlockingHit != 0, hit.StartPenetrating != 0);
    }
}
