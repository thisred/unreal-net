namespace Orbit.Bindings;

public unsafe partial class USceneComponent : UActorComponent
{
    protected USceneComponent() { }

    internal USceneComponent(ActorWorld world, ulong key) : base(world, key)
    {
    }

    /// <summary>Reparent without welding bodies. By default the local transform is kept.</summary>
    public bool AttachTo(USceneComponent parent, EAttachmentRule rule = EAttachmentRule.KeepRelative, string socketName = "")
    {
        return AttachToComponent(parent, socketName, rule, rule, rule, false);
    }

    private protected void WriteVisibility(int slot, bool visible, bool propagateToChildren)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, byte, byte, int>)_world.Function(slot);
        Check(call(_key, visible ? (byte)1 : (byte)0, propagateToChildren ? (byte)1 : (byte)0));
    }
}
