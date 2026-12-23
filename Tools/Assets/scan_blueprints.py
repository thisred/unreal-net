import unreal as ue


FOLDER = "/Game/Orbit/Blueprints"
ASSETS = (("BP_ScanTarget", "Sphere", 120, 1.0), ("BP_ScanRelay", "Cube", 240, 2.0))
SCRIPT_TYPE = "Orbit.Game.ScanTargetScript"
MESH_NAME = "SignalMesh"


def add_component(bp, component_type, name, parent_filter):
    props = ue.SubobjectDataBlueprintFunctionLibrary
    subsystem = ue.get_engine_subsystem(ue.SubobjectDataSubsystem)
    handles = subsystem.k2_gather_subobject_data_for_blueprint(bp)
    parent = next(h for h in handles if parent_filter(props.get_data(h)))
    params = ue.AddNewSubobjectParams(
        parent_handle=parent,
        new_class=component_type,
        blueprint_context=bp,
    )
    handle, reason = subsystem.add_new_subobject(params)
    if not props.is_handle_valid(handle) or not subsystem.rename_subobject(handle, name):
        raise RuntimeError(f"Could not create {bp.get_name()}.{name}: {reason}")
    return props.get_object_for_blueprint(props.get_data(handle), bp)


def create_blueprint(name, shape, max_charge, charge_scale):
    factory = ue.BlueprintFactory()
    factory.set_editor_property("parent_class", ue.Actor)
    tools = ue.AssetToolsHelpers.get_asset_tools()
    bp = tools.create_asset(name, FOLDER, ue.Blueprint, factory)
    if not bp:
        raise RuntimeError(f"Could not create {name}")

    props = ue.SubobjectDataBlueprintFunctionLibrary
    component = add_component(bp, ue.StaticMeshComponent, MESH_NAME, props.is_default_scene_root)
    component.set_mobility(ue.ComponentMobility.MOVABLE)
    component.set_collision_profile_name("NoCollision")
    component.set_editor_property("generate_overlap_events", False)
    component.set_static_mesh(ue.load_asset(f"/Engine/BasicShapes/{shape}"))
    script = add_component(bp, ue.OrbitScanTargetScriptComponent, "ManagedScript", props.is_actor)
    source = ue.OrbitComponentReference()
    source.set_editor_property("component_name", ue.Name(MESH_NAME))
    script.set_editor_property("max_charge", max_charge)
    script.set_editor_property("charge_scale", charge_scale)
    script.set_editor_property("can_charge", True)
    script.set_editor_property("signal_source", source)
    ue.BlueprintEditorLibrary.compile_blueprint(bp)
    if not ue.EditorAssetLibrary.save_loaded_asset(bp):
        raise RuntimeError(f"Could not save {name}")


def check_blueprint(name, shape, max_charge, charge_scale):
    actor_class = ue.EditorAssetLibrary.load_blueprint_class(f"{FOLDER}/{name}")
    actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
    actor = actors.spawn_actor_from_class(actor_class, ue.Vector(), transient=True)
    if not actor:
        raise RuntimeError(f"Could not spawn {name}")
    try:
        root = actor.root_component
        mesh, = actor.get_components_by_class(ue.StaticMeshComponent)
        script, = actor.get_components_by_class(ue.OrbitScriptComponent)
        if not isinstance(script, ue.OrbitScanTargetScriptComponent) or script.get_name() != "ManagedScript":
            raise RuntimeError(f"{name} does not have the generated ManagedScript component")
        if script.get_editor_property("script_type") != SCRIPT_TYPE:
            raise RuntimeError(f"Incorrect script binding on {name}")
        if (
            script.get_editor_property("max_charge") != max_charge
            or script.get_editor_property("charge_scale") != charge_scale
            or not script.get_editor_property("can_charge")
        ):
            raise RuntimeError(f"Incorrect ManagedScript settings on {name}")
        source = script.get_editor_property("signal_source").get_editor_property("component_name")
        if str(source) != mesh.get_name():
            raise RuntimeError(f"{name}.SignalSource did not resolve to {mesh.get_name()}")
        # The commandlet has no running game session. Reflected calls must reject an unbound script.
        replies = (script.charge(3), script.query_ticks(), script.query_limit(), script.query_height())
        if replies != (-1, -1, -1, -1):
            raise RuntimeError(f"Unexpected unbound replies on {name}: {replies}")
        if root.get_name() != "DefaultSceneRoot" or mesh.get_attach_parent() != root:
            raise RuntimeError(f"Incorrect component hierarchy on {name}")
        if mesh.get_name() != MESH_NAME or mesh.static_mesh != ue.load_asset(f"/Engine/BasicShapes/{shape}"):
            raise RuntimeError(f"Incorrect mesh on {name}")
        if mesh.get_collision_enabled() != ue.CollisionEnabled.NO_COLLISION:
            raise RuntimeError(f"Unexpected collision on {name}")
        for component in (root, mesh):
            if component.get_editor_property("mobility") != ue.ComponentMobility.MOVABLE:
                raise RuntimeError(f"{component.get_path_name()} is not movable")
        print(
            f"Verified {actor_class.get_path_name()} DefaultSceneRoot/{MESH_NAME} {shape} NoCollision "
            f"ManagedScript {SCRIPT_TYPE} MaxCharge={max_charge} ChargeScale={charge_scale} CanCharge=true "
            f"SignalSource={source} Charge/QueryTicks/QueryLimit/QueryHeight={replies}"
        )
    finally:
        actors.destroy_actor(actor)


create = "-OrbitAssets=Create" in ue.SystemLibrary.get_command_line().split()
defaults = ue.get_default_object(ue.OrbitScanTargetScriptComponent)
print(f"Generated CanCharge default={defaults.get_editor_property('can_charge')}")
for asset in ASSETS:
    if create:
        create_blueprint(*asset)
    check_blueprint(*asset)
