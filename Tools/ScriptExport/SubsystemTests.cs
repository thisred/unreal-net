#if !ORBIT_STANDALONE
using System.Runtime.InteropServices;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifySubsystems()
    {
        Type[] family = [typeof(UWorldServiceBase), typeof(UWorldService), typeof(UGameService), typeof(UPlayerService)];
        VerifyReferenceGroups([.. family, typeof(USubsystemObserver)], family);
        string header = Program.Generate(family, report: false);
        foreach (var token in new[]
        {
            "#include \"Subsystems/WorldSubsystem.h\"", "#include \"Subsystems/GameInstanceSubsystem.h\"",
            "#include \"Subsystems/LocalPlayerSubsystem.h\"",
            "UWorldServiceBase : public UWorldSubsystem, public IOrbitObjectBinding",
            "UWorldService : public UWorldServiceBase\n",
            "UGameService : public UGameInstanceSubsystem, public IOrbitObjectBinding",
            "UPlayerService : public ULocalPlayerSubsystem, public IOrbitObjectBinding",
            "UCLASS(NotBlueprintable, BlueprintType)\nclass ORBITBRIDGE_API UWorldService ",
            "virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override",
            "return UWorldService::StaticClass();"
        })
            if (!header.Contains(token)) throw new InvalidDataException($"Missing native subsystem token {token}.");
        if (header.Contains("OnWorldStart(") || header.Contains("OnWorldStop(") ||
            new ScriptSurface(typeof(UWorldService)).InheritedPropertyCount != 1)
            throw new InvalidDataException("Managed world hooks must not create additional UHT slots.");
        Reject("Invalid or duplicate UE member name", typeof(UBadLifecycle));
        Reject("Invalid or duplicate UE member name", typeof(UBadSubsystemMethod));
        VerifySubsystemLookup();
        Console.WriteLine("PASS  UE-owned world, game instance and local player subsystems, scope identity, recovery and creation guards.");
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int FindSystem(uint mount, nint route, int length, nint key);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ReadSystemKind(ulong key, nint kind);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ReadSystemName(ulong key, nint name, int capacity);

    // Exercise the real object table and managed proxy cache without starting UE.
    private static void VerifySubsystemLookup()
    {
        Type[] types = [typeof(UWorldService), typeof(UGameService), typeof(UPlayerService)];
        string[] routes = [$"subsystem:world:{types[0].FullName}", $"subsystem:game:{types[1].FullName}",
            $"subsystem:local:{types[2].FullName}"];
        bool hasPlayer = false;
        int lookups = 0;
        FindSystem find = (mount, route, length, key) =>
        {
            lookups++;
            int i = Array.IndexOf(routes, Marshal.PtrToStringUni(route, length));
            if (mount != 7 || i < 0) return -4;
            Marshal.WriteInt64(key, i == 2 && !hasPlayer ? 0 : ((long)mount << 32) | (uint)(i + 1));
            return 0;
        };
        ReadSystemKind kind = (_, result) =>
        {
            Marshal.WriteByte(result, (byte)NativeObjectKind.ManagedObject);
            return 0;
        };
        ReadSystemName name = (key, result, capacity) =>
        {
            int index = unchecked((int)key) - 1;
            if ((uint)index >= types.Length) return -1;
            string text = types[index].FullName!;
            if (text.Length <= capacity) Marshal.Copy(text.ToCharArray(), 0, result, text.Length);
            return text.Length;
        };
        var slots = new nint[ActorWorld.ReadManagedObjectTypeSlot + 1];
        slots[ActorWorld.NewManagedObjectSlot] = Marshal.GetFunctionPointerForDelegate(find);
        slots[ActorWorld.ObjectKindSlot] = Marshal.GetFunctionPointerForDelegate(kind);
        slots[ActorWorld.ReadManagedObjectTypeSlot] = Marshal.GetFunctionPointerForDelegate(name);
        var world = new ActorWorld(7, slots);
        ManagedObjectScope Scope() => new(route => types.Single(t => t.FullName == route), (type, key, version) =>
        {
            var proxy = (USubsystem)Activator.CreateInstance(type)!;
            proxy.Attach(world, key, new ScriptAccess(world, key, 0, [], []), version, []);
            return proxy;
        });
        if (world.GetSubsystem<UWorldService>() != null) throw new InvalidDataException("No active gameplay module.");
        world.ObjectScope = Scope();
        var original = world.GetSubsystem<UWorldService>();
        if (original == null || !ReferenceEquals(original, world.ResolveSubsystem(typeof(UWorldService))) ||
            world.GetSubsystem<UGameService>() == null || world.GetSubsystem<UPlayerService>() != null)
            throw new InvalidDataException("Wrong owner, unavailable player or duplicate subsystem proxy.");
        hasPlayer = true;
        if (world.GetSubsystem<UPlayerService>() == null)
            throw new InvalidDataException("A missing local player cannot be cached permanently.");
        world.ObjectScope.Writable = true;
        int before = lookups;
        try
        {
            world.NewObject<UWorldService>();
            throw new InvalidDataException("Subsystem creation was allowed.");
        }
        catch (InvalidOperationException e) when (e.Message.Contains("GetSubsystem")) { }
        if (lookups != before) throw new InvalidDataException("NewObject reached the native subsystem route.");
        var active = world.ObjectScope;
        world.ObjectScope = Scope();
        var candidate = world.GetSubsystem<UWorldService>();
        if (candidate == null || ReferenceEquals(candidate, original) || original.IsValid() || !candidate.IsValid())
            throw new InvalidDataException("A new gameplay version reused a retired subsystem proxy.");
        world.ObjectScope = active;
        if (!ReferenceEquals(world.GetSubsystem<UWorldService>(), original) || candidate.IsValid())
            throw new InvalidDataException("Subsystem proxy did not survive gameplay rollback.");
        world.Disconnect();
        if (world.GetSubsystem<UWorldService>() != null)
            throw new InvalidDataException("Retrieved a subsystem after disconnect.");
        GC.KeepAlive(find);
        GC.KeepAlive(kind);
        GC.KeepAlive(name);
    }
}

[UClass] public abstract class UWorldServiceBase : UWorldSubsystem
{
    [GeneratedBinding, UProperty(0, BlueprintReadWrite = true)] public int Starts { get; set; }
}
[UClass] public sealed class UWorldService : UWorldServiceBase
{
    public override void OnWorldStart() => Starts++;
    public override void OnWorldStop() => Starts--;
}
[UClass] public sealed class UGameService : UGameInstanceSubsystem { }
[UClass] public sealed class UPlayerService : ULocalPlayerSubsystem { }
[UClass] public sealed class USubsystemObserver : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UWorldService? Service { get; set; }
}
[UClass] public sealed class UBadLifecycle : UWorldServiceBase { [UFunction] public override void OnWorldStart() { } }
[UClass] public sealed class UBadSubsystemMethod : UGameInstanceSubsystem { [UFunction] public void Initialize() { } }
#endif
