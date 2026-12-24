#requires -Version 7.2
[CmdletBinding()]
param(
    [Alias('Project')] [string] $Destination,
    [Alias('Sdk')] [string] $SdkRoot = "$PSScriptRoot/../..",
    [string] $Engine,
    [switch] $WithShipping
)

# The original FirstGame entry still spawns its Beacon. Only the GameMode can
# create the local controller and its initial character.
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace __GAME__;
'@
$family = @'

[UClass]
public abstract partial class __LEAF__Base : __PARENT__
{
    [UProperty(17, BlueprintReadWrite = true)] public partial int ProbeVisits { get; set; }
    // NEW_FIELD
    [UFunction] public virtual int PlayerSignal(int amount) => ProbeVisits + amount + GameEntry.Revision * 100;
    internal bool Ticked;
    internal int Callback;
    public override void BeginPlay() => Callback = 1;
    public override void OnReload() => Callback = 2;
    public override void Tick(float deltaSeconds) => Ticked = true;
}

[UClass__DEFAULT__]
public sealed partial class __LEAF__ : __LEAF__Base
{
    [UProperty(5, BlueprintReadWrite = true)] public partial int Multiplier { get; set; }
    public override int PlayerSignal(int amount) => base.PlayerSignal(amount) + Multiplier;
    __MEMBER__
}
'@
foreach ($row in 'APawn APlScout', 'ACharacter APlHero', 'APlayerController APlPilot') {
    $parent, $leaf = $row.Split(' ')
    $selection = switch ($parent) {
        ACharacter { '(DefaultPawn = true)' }
        APlayerController { '(DefaultPlayerController = true)' }
        default { '' }
    }
    $member = if ($parent -eq 'APlayerController') {
        '[UProperty(BlueprintReadWrite = true)] public partial AActor? SparePawn { get; set; }'
    } else {
        '[DefaultComponent] public USceneComponent ProbeMarker { get; private set; } = null!;'
    }
    $source += $family.Replace('__LEAF__', $leaf).Replace('__PARENT__', $parent).
        Replace('__DEFAULT__', $selection).Replace('__MEMBER__', $member)
}

$probe = @'
if (World.GetPlayerController() is not { } local || local.GetScript<APlPilotBase>() is not APlPilot pilot ||
                World.GetPlayerPawn() is not ACharacter player || player.GetScript<APlHeroBase>() is not APlHero hero ||
                pilot.GetPawn() != player || hero.GetController() != local || !pilot.IsLocalController() ||
                !hero.IsLocallyControlled() || !hero.IsPlayerControlled())
                throw new InvalidDataException("GameMode did not create and possess the managed character.");
            if (DistanceMoved == 0)
            {
                pilot.SparePawn = World.SpawnActor<APlScout>(new FVector(0, -10000, 1000));
                // Entry is empty. Keep the character above KillZ while the editor builds the patch.
                var floor = World.SpawnTargetPoint(hero.GetActorLocation() - new FVector(0, 0, 180));
                floor.SetActorEnableCollision(true);
                var box = floor.AddComponent<UBoxComponent>();
                box.SetBoxExtent(new FVector(2000, 2000, 25));
                box.SetCollisionObjectType(ECollisionChannel.ECC_WorldStatic);
                box.SetCollisionResponseToAllChannels(ECollisionResponse.ECR_Ignore);
                box.SetCollisionResponseToChannel(ECollisionChannel.ECC_Pawn, ECollisionResponse.ECR_Block);
                box.SetCollisionEnabled(ECollisionEnabled.QueryAndPhysics);
            }
            if (pilot.SparePawn is not APawn other || other is ACharacter || other.GetScript<APlScoutBase>() is not APlScout scout ||
                scout.IsPlayerControlled() || scout.GetRootComponent() is not { } root || scout.ProbeMarker.GetAttachParent() != root ||
                hero.GetCapsuleComponent() != hero.GetRootComponent() || hero.ProbeMarker.GetAttachParent() != hero.GetRootComponent() ||
                hero.GetCharacterMovement().GetOwner()?.Id != hero.Id || hero.GetMesh().GetOwner()?.Id != hero.Id)
                throw new InvalidDataException("Incorrect Pawn, native Character components or default attachment.");
            for (int i = 0; i < 24 && (!scout.Ticked || !hero.Ticked || !pilot.Ticked); i++)
                await World.NextFrameAsync();
            int expected = DistanceMoved switch { 0 => 17, 10 => 18, 35 => 19, _ => -1 };
            int callback = DistanceMoved == 0 ? 1 : 2;
            if (!scout.Ticked || !hero.Ticked || !pilot.Ticked ||
                scout.Callback != callback || hero.Callback != callback || pilot.Callback != callback ||
                scout.ProbeVisits++ != expected || hero.ProbeVisits++ != expected || pilot.ProbeVisits++ != expected)
                throw new InvalidDataException("Player lifecycle or reflected state was lost.");
            if (!pilot.Possess(other) || World.GetPlayerPawn() != other || other.GetController() != local ||
                !pilot.Possess(player) || World.GetPlayerPawn() != player || other.GetController() != null)
                throw new InvalidDataException("Could not switch from Character to Pawn and back.");
            __COOKED__
            var before = GetActorLocation();
'@
$shipping = if ($WithShipping) {
    $probe.Replace('__COOKED__', @'
if (hero.GetClassPath() != "/Game/UnrealNet/Generated/CS_PlHero.CS_PlHero_C" ||
                pilot.GetClassPath() != "/Game/UnrealNet/Generated/CS_PlPilot.CS_PlPilot_C" ||
                scout.GetClassPath() != "/Game/UnrealNet/Generated/CS_PlScout.CS_PlScout_C")
                throw new InvalidDataException("GameMode or SpawnActor bypassed a cooked player class.");
'@)
}
& "$PSScriptRoot/Run-DynamicTests.ps1" -Destination $Destination -SdkRoot $SdkRoot -Engine $Engine `
    -Kind Players -Source $source -Probe $probe.Replace('__COOKED__', '') -ShippingProbe $shipping
