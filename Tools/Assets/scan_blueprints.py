import unreal as ue


FOLDER = "/Game/Orbit/Blueprints"
ASSETS = (("BP_ScanTarget", "Sphere"), ("BP_ScanRelay", "Cube"))


def create_blueprint(name, shape):
    factory = ue.BlueprintFactory()
    factory.set_editor_property("parent_class", ue.Actor)
    tools = ue.AssetToolsHelpers.get_asset_tools()
    bp = tools.create_asset(name, FOLDER, ue.Blueprint, factory)
    if not bp:
        raise RuntimeError(f"Could not create {name}")

    props = ue.SubobjectDataBlueprintFunctionLibrary
    subsystem = ue.get_engine_subsystem(ue.SubobjectDataSubsystem)
    handles = subsystem.k2_gather_subobject_data_for_blueprint(bp)
    root = next(h for h in handles if props.is_default_scene_root(props.get_data(h)))
    params = ue.AddNewSubobjectParams(
        parent_handle=root,
        new_class=ue.StaticMeshComponent,
        blueprint_context=bp,
    )
    handle, reason = subsystem.add_new_subobject(params)
    if not props.is_handle_valid(handle) or not subsystem.rename_subobject(handle, "SignalMesh"):
        raise RuntimeError(f"Could not create {name}.SignalMesh: {reason}")

    component = props.get_object_for_blueprint(props.get_data(handle), bp)
    component.set_mobility(ue.ComponentMobility.MOVABLE)
    component.set_collision_profile_name("NoCollision")
    component.set_editor_property("generate_overlap_events", False)
    component.set_static_mesh(ue.load_asset(f"/Engine/BasicShapes/{shape}"))
    ue.BlueprintEditorLibrary.compile_blueprint(bp)
    if not ue.EditorAssetLibrary.save_loaded_asset(bp):
        raise RuntimeError(f"Could not save {name}")


def check_blueprint(name, shape):
    actor_class = ue.EditorAssetLibrary.load_blueprint_class(f"{FOLDER}/{name}")
    actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
    actor = actors.spawn_actor_from_class(actor_class, ue.Vector(), transient=True)
    if not actor:
        raise RuntimeError(f"Could not spawn {name}")
    try:
        root = actor.root_component
        mesh, = actor.get_components_by_class(ue.StaticMeshComponent)
        if root.get_name() != "DefaultSceneRoot" or mesh.get_attach_parent() != root:
            raise RuntimeError(f"Incorrect component hierarchy on {name}")
        if mesh.get_name() != "SignalMesh" or mesh.static_mesh != ue.load_asset(f"/Engine/BasicShapes/{shape}"):
            raise RuntimeError(f"Incorrect mesh on {name}")
        if mesh.get_collision_enabled() != ue.CollisionEnabled.NO_COLLISION:
            raise RuntimeError(f"Unexpected collision on {name}")
        for component in (root, mesh):
            if component.get_editor_property("mobility") != ue.ComponentMobility.MOVABLE:
                raise RuntimeError(f"{component.get_path_name()} is not movable")
        print(f"Verified {actor_class.get_path_name()} DefaultSceneRoot/SignalMesh {shape} NoCollision")
    finally:
        actors.destroy_actor(actor)


for asset, model in ASSETS:
    if not ue.EditorAssetLibrary.does_asset_exist(f"{FOLDER}/{asset}"):
        create_blueprint(asset, model)
    check_blueprint(asset, model)
