namespace Orbit.Bindings;

/// <summary>Transient UE assets for a sequence of MoveTo and optional Wait tasks. Set the blackboard before RunBehaviorTree.</summary>
public sealed class MoveSequence
{
    internal MoveSequence(UObject tree, UObject board, int count) => (Tree, Blackboard, Count) = (tree, board, count);

    public UObject Tree { get; }
    public UObject Blackboard { get; }
    public int Count { get; }

    public string Key(int index)
    {
        if ((uint)index >= (uint)Count) throw new ArgumentOutOfRangeException(nameof(index));
        return "Waypoint" + index.ToString(System.Globalization.CultureInfo.InvariantCulture);
    }
}

public sealed unsafe partial class ActorWorld
{
    private readonly Dictionary<(int, float, bool), MoveSequence> _moveSequences = [];

    /// <summary>Controllers may share the template, but have independent blackboard components.</summary>
    public MoveSequence CreateMoveSequence(int count, float waitSeconds = 0, bool usePathfinding = true)
    {
        if (count is < 1 or > 64) throw new ArgumentOutOfRangeException(nameof(count));
        if (!float.IsFinite(waitSeconds) || waitSeconds < 0) throw new ArgumentOutOfRangeException(nameof(waitSeconds));
        if (IsReloading || !ActiveObjects.Writable) throw new InvalidOperationException("Cannot build AI during script recovery.");
        var key = (count, waitSeconds, usePathfinding);
        if (_moveSequences.TryGetValue(key, out var current) && current.Tree.IsValid() && current.Blackboard.IsValid())
            return current;
        var create = (delegate* unmanaged[Cdecl]<uint, int, float, int, ulong*, ulong*, int>)Function(CreateMoveSequenceSlot);
        ulong tree, board;
        AActor.Check(create(_mount, count, waitSeconds, usePathfinding ? 1 : 0, &tree, &board));
        return _moveSequences[key] = new MoveSequence(GetObjectProxy<UObject>(tree)!, GetObjectProxy<UObject>(board)!, count);
    }

    /// <summary>Returns false for missing navigation data or a point outside the requested search box.</summary>
    public bool TryProjectToNavigation(FVector point, FVector extent, out FVector location)
    {
        point.Validate();
        extent.Validate();
        if (extent.X <= 0 || extent.Y <= 0 || extent.Z <= 0) throw new ArgumentOutOfRangeException(nameof(extent));
        var project = (delegate* unmanaged[Cdecl]<uint, FVector*, FVector*, FVector*, int>)Function(ProjectNavigationSlot);
        FVector result = default;
        int status = project(_mount, &point, &extent, &result);
        if (status < 0) AActor.Check(status);
        location = result;
        return status == 0;
    }
}
