"""Run in the Calibration editor world or during single-player PIE, after the first frame."""
from collections import Counter
import math
import unreal as ue

editor = ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
game = editor.get_game_world()
world = game or editor.get_editor_world()
parent = ue.load_class(None, "/Script/OrbitBridge.PowerLab")
assert parent, "Missing generated PowerLab class"
labs = ue.GameplayStatics.get_all_actors_of_class(world, parent)
assert len(labs) == 1, len(labs)
lab = labs[0]
light_scale = lab.get_editor_property("light_scale")
assert lab.get_class().get_path_name() == "/Game/PowerShift/Blueprints/BP_Calibration.BP_Calibration_C"
assert lab.get_editor_property("root_component").get_name() == "Facility"
assert "PowerShift.Lab" in [str(t) for t in lab.get_editor_property("tags")]
assert light_scale == 1 and lab.get_editor_property("reach") == 280
for field, blueprint in (("rules_class", "BP_Rules"), ("gate_class", "BP_Lift")):
    selected = lab.get_editor_property(field)
    assert selected and selected.get_path_name() == f"/Game/PowerShift/Blueprints/{blueprint}.{blueprint}_C"
bridge = lab.get_component_by_class(ue.OrbitScriptComponent)
assert bridge.get_editor_property("primary_component_tick").get_editor_property("tick_group") == ue.TickingGroup.TG_PRE_PHYSICS
print("POWER SHIFT BLUEPRINT PASSED", "PIE" if game else "Editor", "Facility, BP_Rules, BP_Lift, PrePhysics")


def tagged(components, name, count=1):
    matches = [c for c in components if c.component_has_tag("PowerShift." + name)]
    assert len(matches) == count, (name, len(matches), count)
    return matches


# UE Python exposes FCollisionResponse as CollisionResponse, shadowing the enum.
# Check ECollisionResponse values returned by the component (EngineTypes.h).
IGNORE, BLOCK = 0, 2


def check_devices(parts):
    pivots = [c for c in parts if type(c) is ue.SceneComponent]
    meshes = [c for c in parts if type(c) is ue.StaticMeshComponent]
    buttons = [c for c in parts if isinstance(c, ue.BoxComponent)]
    shapes = Counter(c.get_editor_property("static_mesh").get_name() for c in meshes)
    assert shapes == {"Cube": 218, "Cylinder": 12}, shapes
    assert (len(pivots), len(buttons)) == (13, 2), (len(pivots), len(buttons))
    assert len(pivots) + len(meshes) + len(buttons) == 245

    for i, count in enumerate((7, 4, 11, 4)):
        tagged(pivots, f"Gate.{i}")
        tagged(meshes, f"Indicator.{i}", count)
    pad, = tagged(pivots, "Pad")
    assert all(c.get_attach_parent() == pad for c in tagged(meshes, "Corner", 8))
    cables = [tagged(meshes, f"Cable.{i}.{k}")[0]
              for i, length in enumerate((14, 3, 24)) for k in range(length)]
    assert len({c.get_path_name() for c in cables}) == 41

    for i, name in enumerate(("Circuit", "Locker")):
        cap, = tagged(pivots, f"Cap.{i}")
        bulb, = tagged(meshes, f"Bulb.{i}")
        button, = tagged(buttons, name)
        assert bulb.get_attach_parent() == cap, name
        assert button.get_attach_parent() == cap.get_attach_parent(), name
        extent = button.get_unscaled_box_extent()
        assert (extent.x, extent.y, extent.z) == (8, 25, 25), (name, extent)
        if game:
            assert button.get_collision_enabled() == ue.CollisionEnabled.QUERY_ONLY, name
            assert button.get_collision_response_to_channel(ue.CollisionChannel.ECC_VISIBILITY).value == BLOCK, name
            assert button.get_collision_response_to_channel(ue.CollisionChannel.ECC_PAWN).value == IGNORE, name
        else:
            assert button.get_collision_enabled() == ue.CollisionEnabled.NO_COLLISION, name

    crate, = tagged(meshes, "Crate")
    assert sum(c.get_attach_parent() == crate for c in meshes) == 72
    if game:
        assert crate.is_simulating_physics()
        assert math.isclose(crate.get_mass(), 12, abs_tol=1e-3), crate.get_mass()
        assert crate.get_collision_response_to_channel(ue.CollisionChannel.ECC_VISIBILITY).value == BLOCK


def check_facility():
    parts = lab.get_components_by_tag(ue.SceneComponent, "FacilityPart")
    assert len(parts) == 300, len(parts)
    batches = [c for c in parts if isinstance(c, ue.InstancedStaticMeshComponent)]
    labels = [c for c in parts if isinstance(c, ue.TextRenderComponent)]
    lights = [c for c in parts if isinstance(c, ue.PointLightComponent)]
    # One extra batch holds the five dark trays under the animated cables.
    assert len(batches) == 29, len(batches)
    assert sum(c.get_instance_count() for c in batches) == 1685 + 5
    assert sum(c.get_instance_count() for c in batches if str(c.get_collision_profile_name()) == "BlockAll") == 56
    assert len(labels) == 9 and len(lights) == 17, (len(labels), len(lights))
    assert any(str(c.get_editor_property("text")) == "STORAGE   /   03" for c in labels)
    assert sum(c.get_editor_property("cast_shadows") for c in lights) == 4
    key = next(c for c in lights if c.get_editor_property("relative_location").x == 3200)
    assert math.isclose(key.get_editor_property("intensity"), 3.45 * light_scale, abs_tol=1e-5)

    architecture = lab.get_components_by_tag(ue.SceneComponent, "PowerShift.Architecture")
    preview = lab.get_components_by_tag(ue.SceneComponent, "UnrealNet.EditorPreview")
    assert len(architecture) == (54 if game else 0), len(architecture)
    assert len(preview) == (0 if game else 300), len(preview)
    if game:
        buildings = tagged(batches, "Architecture", 28)
        assert sum(c.get_instance_count() for c in buildings) == 1685
        tagged(labels + lights, "Architecture", 26)
    check_devices(parts)
    return {c.get_path_name(): c for c in parts}


before = check_facility()
if game:
    rules = lab.get_editor_property("logic")
    assert rules and rules.get_class() == lab.get_editor_property("rules_class")
    pawn = ue.GameplayStatics.get_player_pawn(game, 0)
    controller = ue.GameplayStatics.get_player_controller(game, 0)
    assert pawn.get_class().get_name() == "ShiftPlayer"
    assert controller.get_class().get_name() == "ShiftController"
    assert controller.get_hud().get_class().get_name() == "OrbitHUD"
    capsule = pawn.get_component_by_class(ue.CapsuleComponent)
    assert capsule.get_unscaled_capsule_radius() == 40
    assert capsule.get_unscaled_capsule_half_height() == 90
    camera = pawn.get_component_by_class(ue.CameraComponent)
    assert camera.get_attach_parent() == capsule
    assert camera.get_editor_property("relative_location").z == 70
    assert camera.get_editor_property("use_pawn_control_rotation")
    movement = pawn.get_component_by_class(ue.CharacterMovementComponent)
    assert movement.get_editor_property("max_walk_speed") == 400
    assert movement.get_editor_property("max_step_height") == 15
    motors = rules.get_editor_property("motors")
    assert len(motors) == 4 and all(m.get_class() == lab.get_editor_property("gate_class") for m in motors)
    assert math.isclose(motors[2].get_editor_property("open_seconds"), .4, abs_tol=1e-5)
    clips = rules.get_editor_property("samples")
    assert len(clips) == 8 and all(isinstance(clips[k], ue.SoundBase) for k in clips)
    print("POWER SHIFT PLAYER PASSED, 4 gate scripts, 8 audio assets")
    assert rules and rules.build_architecture(light_scale) == 28
    assert check_facility() == before, "Repeated BuildArchitecture replaced live components"
else:
    # The editor replaces transient preview components. It must never accumulate a second set.
    assert ue.OrbitScenePreview.build_scene_preview(lab, "Facility", light_scale)
    check_facility()

print("POWER SHIFT FACILITY PASSED", "PIE" if game else "Editor",
      "1685 instances, 56 blocking, 28 architectural batches, 9 labels, 17 lights, 245 devices, 300 parts")
