namespace Orbit.Bindings;

internal sealed unsafe partial class ScriptAccess(ActorWorld world, ulong owner, uint id,
    Dictionary<string, int> properties, Dictionary<string, int> events)
{
    // A cached live collection can outlast the scope in which it was acquired.
    // Recheck the current version and its write permission even after recovery or rollback.
    // Keep just the token. Holding the registry here could pin a previous gameplay DLL.
    internal object? BindingVersion { get; set; } = world.ObjectScope?.Token;
    internal ActorWorld World => world;
    internal bool IsCurrent => ReferenceEquals(world.ObjectScope?.Token, BindingVersion);
    internal bool Enabled
    {
        // Script id zero is reserved for UObjects. Actors are enabled individually after OnReload.
        get => IsCurrent && (id == 0 ? world.ObjectScope is { Writable: true } : field);
        set;
    }

    internal ulong Read(int slot)
    {
        var read = (delegate* unmanaged[Cdecl]<ulong, uint, int, ulong*, int>)world.Function(ActorWorld.ReadScriptValueSlot);
        ulong value;
        if (read(owner, id, slot, &value) != 0)
        {
            throw new InvalidOperationException($"UE rejected property slot {slot} on {owner}/{id}.");
        }
        return value;
    }

    internal uint Read(string name)
    {
        return unchecked((uint)Read(properties[name]));
    }

    internal void Write(string name, uint value)
    {
        CheckEnabled();
        var write = (delegate* unmanaged[Cdecl]<ulong, uint, int, uint, int>)world.Function(ActorWorld.WriteScriptValueSlot);
        if (write(owner, id, properties[name], value) != 0)
        {
            throw new InvalidOperationException($"UE rejected a write to {name} on {owner}/{id}.");
        }
    }

    internal int Invoke(string name, int argument)
    {
        CheckEnabled();
        var invoke = (delegate* unmanaged[Cdecl]<ulong, uint, int, int, int*, int>)world.Function(ActorWorld.InvokeScriptEventSlot);
        int result;
        if (invoke(owner, id, events[name], argument, &result) != 0)
        {
            throw new InvalidOperationException($"UE could not dispatch {name} on {owner}/{id}.");
        }
        return result;
    }

    internal float CallParentDamage(float amount)
    {
        CheckEnabled();
        var call = (delegate* unmanaged[Cdecl]<ulong, uint, float, float*, int>)world.Function(ActorWorld.CallParentDamageSlot);
        float result;
        if (!float.IsFinite(amount) || call(owner, id, amount, &result) != 0)
        {
            throw new InvalidOperationException("base.TakeDamage requires the active UE damage callback.");
        }
        return result;
    }

    private void CheckEnabled()
    {
        if (!Enabled || world.IsReloading)
        {
            throw new InvalidOperationException("A candidate script cannot change the live world during recovery.");
        }
    }
}
