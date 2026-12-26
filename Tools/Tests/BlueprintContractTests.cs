using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Orbit.Bindings;

namespace ContractTests;

public interface IStatus { object Target { get; } }

// Emulate the generated declarations. The game owns the partial classes that opt into the contract.
[BlueprintProxy("/Game/BP_Base.BP_Base_C")]
public sealed partial class BaseView : BlueprintProxy;
[BlueprintProxy("/Game/BP_Child.BP_Child_C")]
public sealed partial class ChildView : BlueprintProxy;
[BlueprintProxy("/Game/BP_Panel.BP_Panel_C")]
public sealed partial class PanelView : BlueprintProxy;

public sealed partial class BaseView : IStatus;
public sealed partial class ChildView : IStatus;
public sealed partial class PanelView : IStatus;

internal static unsafe class Probe
{
    private const string Other = "/Game/BP_Other.BP_Other_C";
    private static int _misses;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int IsA(ulong key, int kind, char* path, int length, int op, char* name, int names,
        byte* signature, int count, nint frame, char* constraints, int types)
    {
        if (op != 0 || names != 0 || count != 0 || frame != 0 || types != 0) return -2;
        if (key == 4) return -1;
        bool matches = (kind, new string(path, 0, length)) switch
        {
            (1, "/Game/BP_Base.BP_Base_C") => key is 1 or 2,
            (1, "/Game/BP_Child.BP_Child_C") => key == 2,
            (3, "/Game/BP_Panel.BP_Panel_C") => key == 3,
            _ => false
        };
        if (!matches) ++_misses;
        return matches ? 0 : -4;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ClassPath(ulong key, char* buffer, int capacity)
    {
        Other.AsSpan().CopyTo(new Span<char>(buffer, capacity));
        return Other.Length;
    }

    public static void Main()
    {
        var functions = new nint[ActorWorld.FunctionCount];
        functions[ActorWorld.BlueprintMemberSlot] =
            (nint)(delegate* unmanaged[Cdecl]<ulong, int, char*, int, int, char*, int, byte*, int, nint, char*, int, int>)&IsA;
        functions[ActorWorld.GetActorClassPathSlot] = (nint)(delegate* unmanaged[Cdecl]<ulong, char*, int, int>)&ClassPath;
        var world = new ActorWorld(1, functions);
        AActor Actor(ulong key) => new(world, new ActorId(key));
        var parent = Actor(1);
        var child = Actor(2);
        var mapping = new BlueprintContract<IStatus, AActor>().Bind<ChildView>();
        var fallback = mapping.Bind<BaseView>();
        if (mapping.TryResolve(null) != null || mapping.TryResolve(parent) != null || _misses != 1 ||
            fallback.Resolve(parent) is not BaseView || fallback.Resolve(child) is not ChildView ||
            new BlueprintContract<IStatus, AActor>().Bind<BaseView>().Bind<ChildView>().Resolve(child) is not BaseView)
            throw new InvalidDataException("Contract priority, inheritance, null check or immutable binding failed.");
        var widget = new UDataAsset(world, 3);
        if (new BlueprintContract<IStatus, UObject>().Bind<PanelView>().Resolve(widget).Target != widget)
            throw new InvalidDataException("Wrong object returned by a contract.");
        try { mapping.Bind<ChildView>(); throw new InvalidDataException("Duplicate mapping accepted."); }
        catch (InvalidOperationException e) when (e.Message.Contains("Duplicate")) { }
        try { fallback.Resolve(Actor(5)); throw new InvalidDataException("Wrong receiver accepted."); }
        catch (InvalidOperationException e) when (e.Message.Contains(Other) && e.Message.Contains(nameof(IStatus))) { }
        try { fallback.TryResolve(Actor(4)); throw new InvalidDataException("Disposed target hidden."); }
        catch (ObjectDisposedException) { }
        world.Disconnect();
        try { fallback.TryResolve(parent); throw new InvalidDataException("Closed world accepted."); }
        catch (ObjectDisposedException) { }
        Console.WriteLine("PASS Blueprint contract priority, inheritance, generated views, nulls, mismatches and lifetime.");
    }
}
