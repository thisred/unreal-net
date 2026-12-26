namespace Orbit.Bindings;

/// <summary>A synchronous UBTTaskNode with a [UFunction] returning success for the controlled pawn.</summary>
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class BehaviorTaskAttribute(string method) : Attribute
{
    public string Method { get; } = method;
}

public unsafe partial class AActor
{
    /// <summary>Install sight and hearing on this pawn's AI controller.</summary>
    public bool ConfigurePerception(float sightRadius, float hearingRange)
    {
        if (!float.IsFinite(sightRadius) || sightRadius <= 0) throw new ArgumentOutOfRangeException(nameof(sightRadius));
        if (!float.IsFinite(hearingRange) || hearingRange <= 0) throw new ArgumentOutOfRangeException(nameof(hearingRange));
        return PerceptionCommand(0, null, sightRadius, hearingRange);
    }

    public bool Sees(AActor target) => PerceptionCommand(1, target ?? throw new ArgumentNullException(nameof(target)));
    public bool Hears(AActor target) => PerceptionCommand(2, target ?? throw new ArgumentNullException(nameof(target)));

    /// <summary>Send an AI hearing stimulus at this actor's current location.</summary>
    public bool ReportNoise(float loudness = 1f)
    {
        if (!float.IsFinite(loudness) || loudness <= 0) throw new ArgumentOutOfRangeException(nameof(loudness));
        return PerceptionCommand(3, null, loudness);
    }

    private bool PerceptionCommand(int action, AActor? other, float a = 0, float b = 0)
    {
        if ((action == 0 || action == 3) && (_world.IsReloading || !_world.ActiveObjects.Writable))
            throw new InvalidOperationException("Cannot change perception while recovering scripts.");
        var call = (delegate* unmanaged[Cdecl]<ulong, int, ulong, float, float, int>)
            _world.Function(ActorWorld.PerceptionSlot, recoverySafe: action is 1 or 2);
        int code = call(Id.Key, action, other?.Id.Key ?? 0, a, b);
        if (code < 0) Check(code);
        return code == 0;
    }
}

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
    private readonly Dictionary<(int, float, bool, Type?), MoveSequence> _moveSequences = [];

    /// <summary>Controllers may share the template, but have independent blackboard components.</summary>
    public MoveSequence CreateMoveSequence(int count, float waitSeconds = 0, bool usePathfinding = true) =>
        CreateSequence(count, waitSeconds, usePathfinding, null);

    /// <summary>Insert an instanced C# task before each native MoveTo.</summary>
    public MoveSequence CreateMoveSequence<TTask>(int count, float waitSeconds = 0, bool usePathfinding = true)
        where TTask : UObject => CreateSequence(count, waitSeconds, usePathfinding, typeof(TTask));

    private MoveSequence CreateSequence(int count, float waitSeconds, bool usePathfinding, Type? task)
    {
        if (count is < 1 or > 64) throw new ArgumentOutOfRangeException(nameof(count));
        if (!float.IsFinite(waitSeconds) || waitSeconds < 0) throw new ArgumentOutOfRangeException(nameof(waitSeconds));
        if (IsReloading || !ActiveObjects.Writable) throw new InvalidOperationException("Cannot build AI during script recovery.");
        var key = (count, waitSeconds, usePathfinding, task);
        if (_moveSequences.TryGetValue(key, out var current) && current.Tree.IsValid() && current.Blackboard.IsValid())
            return current;
        var create = (delegate* unmanaged[Cdecl]<uint, int, float, int, ulong*, ulong*, int>)Function(CreateMoveSequenceSlot);
        ulong tree, board;
        AActor.Check(create(_mount, count, waitSeconds, usePathfinding ? 1 : 0, &tree, &board));
        if (task != null)
        {
            if (!task.IsDefined(typeof(BehaviorTaskAttribute), false))
                throw new ArgumentException("Expected a [BehaviorTask] class.", nameof(task));
            var name = ActiveObjects.CheckObjectType(task);
            var attach = (delegate* unmanaged[Cdecl]<ulong, char*, int, int>)Function(InsertBehaviorTaskSlot);
            fixed (char* data = name) AActor.Check(attach(tree, data, name.Length));
        }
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
