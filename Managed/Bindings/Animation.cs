namespace Orbit.Bindings;

/// <summary>Game-thread callbacks for a UE-owned animation instance. Use Bind on a registered skeletal mesh.</summary>
[NativeObjectBase("Animation/AnimInstance.h", "NativeInitializeAnimation", "NativeUpdateAnimation",
    "NativeUninitializeAnimation", "GetOwningActor", "TryGetPawnOwner", "GetSkelMeshComponent", "Montage_Play")]
public abstract class UAnimInstance : UObject
{
    protected UAnimInstance() { }

    public static T Bind<T>(UActorComponent mesh) where T : UAnimInstance
    {
        ArgumentNullException.ThrowIfNull(mesh);
        return mesh.BindAnimation<T>();
    }

    [NativeHook("NativeInitializeAnimation", "Virtual", false, 0, 0)]
    public virtual void Override_NativeInitializeAnimation() { }

    [NativeHook("NativeUpdateAnimation", "Virtual", false, 0, 7, 0)]
    public virtual void Override_NativeUpdateAnimation(float deltaSeconds) { }

    [NativeHook("NativeUninitializeAnimation", "Virtual", false, 0, 0)]
    public virtual void Override_NativeUninitializeAnimation() { }
}

/// <summary>One notify can be shared between meshes. Store gameplay state on the owner or its animation instance.</summary>
[NativeObjectBase("Animation/AnimNotifies/AnimNotify.h", "Notify", "Received_Notify", "GetNotifyName", "MeshContext")]
public abstract class UAnimNotify : UObject
{
    protected UAnimNotify() { }

    [NativeHook("Received_Notify", "Notify", true, 0, 4, 9, 8)]
    public virtual bool Override_Received_Notify(AActor? owner, UObject? animation) => false;
}

public unsafe partial class UActorComponent
{
    internal T BindAnimation<T>() where T : UAnimInstance
    {
        var world = _world;
        if (world.IsReloading || !world.ActiveObjects.Writable || (NativeActor != null && Access is not { Enabled: true }))
            throw new InvalidOperationException("Cannot replace an animation instance during script recovery.");
        string name = world.ActiveObjects.CheckObjectType(typeof(T));
        ulong key;
        var bind = (delegate* unmanaged[Cdecl]<ulong, char*, int, ulong*, int>)world.Function(ActorWorld.BindAnimationSlot);
        fixed (char* type = name)
            AActor.Check(bind(_key, type, name.Length, &key));
        return world.GetObjectProxy<T>(key) ?? throw new InvalidOperationException($"UE could not bind {name}.");
    }
}
