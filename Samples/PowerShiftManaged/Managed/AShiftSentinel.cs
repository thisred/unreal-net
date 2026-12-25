using Orbit.Bindings;
using Orbit.Contracts;
using Engine = Orbit.Bindings.Native.Engine;

namespace PowerShiftManaged;

[UClass]
public sealed partial class UShiftScanAnimation : UAnimInstance
{
    [UProperty(0, VisibleInstanceOnly = true)] public partial int Starts { get; set; }
    [UProperty(0f, VisibleInstanceOnly = true)] public partial float Phase { get; set; }

    public override void Override_NativeInitializeAnimation() => Starts++;

    public override void Override_NativeUpdateAnimation(float deltaSeconds)
    {
        Phase = (Phase + deltaSeconds * 2f) % MathF.Tau;
    }
}

[UClass]
public sealed partial class UShiftPulseNotify : UAnimNotify
{
    public override bool Override_Received_Notify(AActor? actor, UObject? animation)
    {
        if (animation == null || actor?.GetScript<AShiftSentinel>() is not { } owner) return false;
        owner.PulseCount++;
        return true;
    }
}

[UClass]
[CharacterDefaults(CapsuleRadius = 32, CapsuleHalfHeight = 58, MaxWalkSpeed = 180)]
public sealed partial class AShiftSentinel : ACharacter
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int PulseCount { get; set; }
    [UProperty(VisibleInstanceOnly = true)] public partial UShiftScanAnimation? Scanner { get; set; }

    public override void BeginPlay()
    {
        var mesh = GetMesh();
        mesh.SetSkeletalMeshAsset(new Engine.USkeletalMeshProxy(World.Load<UObject>("/Engine/EngineMeshes/SkeletalCube.SkeletalCube")));
        mesh.SetRelativeScale3D(new FVector(.44, .44, .44));
        Scanner = UAnimInstance.Bind<UShiftScanAnimation>(mesh);
    }

    public override void Tick(float deltaSeconds)
    {
        if (Scanner is not { } scanner) return;
        float wave = MathF.Sin(scanner.Phase);
        GetMesh().SetRelativeLocationAndRotation(new FVector(0, 0, 12 + wave * 6),
            new FRotator(0, scanner.Phase * 57.29578, wave * 8));
    }

    [UFunction]
    public bool PlayPulse(UObject? sequence)
    {
        if (sequence == null || Scanner == null) return false;
        // Binding the current class again must keep the UE instance and its running pose.
        var active = UAnimInstance.Bind<UShiftScanAnimation>(GetMesh());
        if (active != Scanner) return false;
        var anim = new Engine.UAnimInstanceProxy(active);
        var montage = new Engine.UAnimMontageProxy(sequence);
        return anim.Montage_Play(montage, 1f, Engine.EMontagePlayReturnType.Duration, 0f, true) > 0 &&
            anim.Montage_IsPlaying(montage);
    }
}
