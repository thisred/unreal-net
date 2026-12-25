namespace Orbit.Bindings;

[AttributeUsage(AttributeTargets.Method, Inherited = false)]
internal sealed class NativeHookAttribute(string name, string kind, bool constant, int references, params byte[] signature) : Attribute
{
    public string Name { get; } = name;
    public string Kind { get; } = kind;
    public bool Constant { get; } = constant;
    public int References { get; } = references;
    public byte[] Signature { get; } = signature;
}

// Only SDK roots can select UE headers. Reserve native fields and default
// subobject names even when a user declares them on a managed descendant.
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
internal sealed class NativeActorBaseAttribute(string header, params string[] reservedMembers) : Attribute
{
    internal string Header { get; } = header;
    public string? Module { get; set; }
    public string? Plugin { get; set; }
    internal string[] ReservedMembers { get; } = reservedMembers;
}

/// <summary>An Actor with Unreal's built-in static mesh as its root component.</summary>
[NativeActorBase("Engine/StaticMeshActor.h", "StaticMeshComponent", "StaticMeshComponent0",
    "StaticMeshComponentName", "GetStaticMeshComponent", "SetMobility", "bStaticMeshReplicateMovement",
    "StaticMeshPhysicsReplicationMode", "NavigationGeometryGatheringMode", "GetGeometryGatheringMode")]
public abstract class AStaticMeshActor : AActor
{
    protected AStaticMeshActor() { }
}

/// <summary>An Actor with Unreal's scene root and attached CameraComponent.</summary>
[NativeActorBase("Camera/CameraActor.h", "CameraComponent", "SceneComponent", "GetCameraComponent",
    "AutoActivateForPlayer", "GetAutoActivatePlayerIndex", "NotifyCameraCut", "GetDefaultAttachComponent")]
public abstract class ACameraActor : AActor
{
    protected ACameraActor() { }
}
