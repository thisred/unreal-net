import unreal as ue


BLUEPRINT = "/Game/Orbit/Blueprints/BP_Monster"
LEVEL = "/Game/Orbit/Maps/MonsterLab"
TAG = "OrbitPlacedMonster"
MAX_HEALTH = 180
PARTS = (
    ("Body", "Sphere", (0, 0, 0), (1.1, 1.5, 1.25)),
    ("LeftHorn", "Cone", (0, -44, 56), (0.36, 0.36, 0.6)),
    ("RightHorn", "Cone", (0, 44, 56), (0.36, 0.36, 0.6)),
    ("LeftEye", "Sphere", (-51, -23, 6), (0.15, 0.15, 0.28)),
    ("RightEye", "Sphere", (-51, 23, 6), (0.15, 0.15, 0.28)),
    ("LeftGlint", "Sphere", (-58, -25, 12), (0.045, 0.045, 0.045)),
    ("RightGlint", "Sphere", (-58, 21, 12), (0.045, 0.045, 0.045)),
    ("LeftFoot", "Sphere", (-6, -31, -54), (0.49, 0.47, 0.30)),
    ("RightFoot", "Sphere", (-6, 31, -54), (0.49, 0.47, 0.30)),
)


def add_part(bp, name, shape, location, scale):
    props = ue.SubobjectDataBlueprintFunctionLibrary
    subsystem = ue.get_engine_subsystem(ue.SubobjectDataSubsystem)
    handles = subsystem.k2_gather_subobject_data_for_blueprint(bp)
    root = next(h for h in handles if props.is_root_component(props.get_data(h)))
    params = ue.AddNewSubobjectParams(
        parent_handle=root, new_class=ue.StaticMeshComponent, blueprint_context=bp
    )
    handle, reason = subsystem.add_new_subobject(params)
    if not props.is_handle_valid(handle) or not subsystem.rename_subobject(handle, name):
        raise RuntimeError(f"Could not create {name}: {reason}")
    part = props.get_object_for_blueprint(props.get_data(handle), bp)
    part.set_mobility(ue.ComponentMobility.MOVABLE)
    part.set_collision_profile_name("NoCollision")
    part.set_editor_property("generate_overlap_events", False)
    part.set_static_mesh(ue.load_asset(f"/Engine/BasicShapes/{shape}"))
    part.set_editor_property("relative_location", ue.Vector(*location))
    part.set_editor_property("relative_scale3d", ue.Vector(*scale))
    if name.endswith("Eye"):
        part.set_material(0, ue.load_asset("/Engine/EngineDebugMaterials/BlackUnlitMaterial"))


def create_blueprint():
    folder, name = BLUEPRINT.rsplit("/", 1)
    factory = ue.BlueprintFactory()
    factory.set_editor_property("parent_class", ue.Monster)
    tools = ue.AssetToolsHelpers.get_asset_tools()
    bp = tools.create_asset(name, folder, ue.Blueprint, factory)
    if not bp:
        raise RuntimeError(f"Could not create {BLUEPRINT}")
    for part in PARTS:
        add_part(bp, *part)
    ue.BlueprintEditorLibrary.compile_blueprint(bp)
    defaults = ue.get_default_object(bp.generated_class())
    defaults.set_editor_property("max_health", MAX_HEALTH)
    # Refresh the post-construction defaults before spawning the first instance.
    ue.BlueprintEditorLibrary.compile_blueprint(bp)
    if not ue.EditorAssetLibrary.save_loaded_asset(bp, only_if_is_dirty=False):
        raise RuntimeError(f"Could not save {BLUEPRINT}")


def create_level(levels, actors):
    if not levels.new_level(LEVEL, False):
        raise RuntimeError(f"Could not create {LEVEL}")
    actor_class = ue.EditorAssetLibrary.load_blueprint_class(BLUEPRINT)
    actor = actors.spawn_actor_from_class(actor_class, ue.Vector(450, -100, 0))
    actor.set_editor_property("tags", [ue.Name(TAG)])
    actors.spawn_actor_from_class(ue.PlayerStart, ue.Vector())
    camera = actors.spawn_actor_from_class(ue.CameraActor, ue.Vector(0, 0, 8))
    camera.set_editor_property("auto_activate_for_player", ue.AutoReceiveInput.PLAYER0)
    camera.camera_component.set_field_of_view(60.0)
    for yaw, pitch, color, intensity in (
        (35, -35, (0.45, 0.85, 1.0), 4.0),
        (-135, -20, (1.0, 0.28, 0.13), 6.0),
    ):
        lamp = actors.spawn_actor_from_class(
            ue.DirectionalLight, ue.Vector(0, yaw, 200), ue.Rotator(yaw=yaw, pitch=pitch)
        )
        light = lamp.get_component_by_class(ue.DirectionalLightComponent)
        light.set_mobility(ue.ComponentMobility.MOVABLE)
        light.set_light_color(ue.LinearColor(*color, 1.0))
        light.set_intensity(intensity)
    if not levels.save_current_level():
        raise RuntimeError(f"Could not save {LEVEL}")


def check_level(actors):
    actor_class = ue.EditorAssetLibrary.load_blueprint_class(BLUEPRINT)
    native = ue.get_default_object(ue.Monster)
    defaults = ue.get_default_object(actor_class)
    if not isinstance(defaults, ue.Monster) or native.get_editor_property("max_health") != 100:
        raise RuntimeError("Incorrect generated Monster parent or native defaults")
    if defaults.get_editor_property("max_health") != MAX_HEALTH:
        raise RuntimeError("Missing Blueprint MaxHealth override")
    probe = actors.spawn_actor_from_class(actor_class, ue.Vector(), transient=True)
    try:
        if probe.get_editor_property("max_health") != MAX_HEALTH:
            raise RuntimeError(f"New Monster inherited {probe.get_editor_property('max_health')} instead of {MAX_HEALTH}")
    finally:
        actors.destroy_actor(probe)
    placed, = (actor for actor in actors.get_all_level_actors() if isinstance(actor, ue.Monster))
    if placed.get_class() != actor_class or not placed.actor_has_tag(ue.Name(TAG)):
        raise RuntimeError(f"Expected a placed {BLUEPRINT} tagged {TAG}")
    if placed.get_editor_property("max_health") != MAX_HEALTH:
        raise RuntimeError(f"Incorrect placed Monster health {placed.get_editor_property('max_health')}")
    if placed.hit(1) != -1 or placed.query_health() != -1:
        raise RuntimeError("Reflected calls must reject unbound Monster instances")
    bridge, = placed.get_components_by_class(ue.OrbitScriptComponent)
    if bridge.get_editor_property("script_type") != "Orbit.Game.AMonster":
        raise RuntimeError("Incorrect Monster script type")
    parts = placed.get_components_by_class(ue.StaticMeshComponent)
    if {part.get_name() for part in parts} != {part[0] for part in PARTS}:
        raise RuntimeError("Missing Monster mesh components")
    for part in parts:
        if (
            part.get_attach_parent() != placed.root_component
            or part.get_editor_property("mobility") != ue.ComponentMobility.MOVABLE
            or part.get_collision_enabled() != ue.CollisionEnabled.NO_COLLISION
            or not part.static_mesh
        ):
            raise RuntimeError(f"Incorrect settings on {part.get_name()}")
    print(
        f"Verified {LEVEL} {actor_class.get_path_name()} parent={native.get_class().get_path_name()} "
        f"MaxHealth={MAX_HEALTH} tag={TAG} bridge={bridge.get_name()} meshes={len(parts)}"
    )


levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
if "-OrbitMonster=Create" in ue.SystemLibrary.get_command_line().split():
    create_blueprint()
    create_level(levels, actors)
elif not levels.load_level(LEVEL):
    raise RuntimeError(f"Could not reload {LEVEL}")
check_level(actors)
