"""Assemble project-specific Blueprint references in the shared shell. Run once per editor."""
import unreal as ue

name = ue.SystemLibrary.get_game_name()
assert name in ("PowerShiftNative", "PowerShiftManaged"), name
managed = name.endswith("Managed")
out = "/Game/PowerShift/Blueprints"
assets = ue.AssetToolsHelpers.get_asset_tools()
lib = ue.EditorAssetLibrary
level = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
editor = ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
if not editor.get_editor_world().get_path_name().endswith("/Calibration.Calibration"):
    assert level.load_level("/Game/PowerShift/Calibration")

def child(asset, parent):
    path = out+"/"+asset
    if not lib.does_asset_exist(path):
        factory = ue.BlueprintFactory()
        base = ue.load_class(None, "/Script/"+parent)
        assert base, parent
        factory.set_editor_property("parent_class",base)
        bp = assets.create_asset(asset,out,ue.Blueprint,factory)
        assert bp
        ue.BlueprintEditorLibrary.compile_blueprint(bp)
        assert lib.save_loaded_asset(bp, False)
    cls = lib.load_blueprint_class(path)
    assert cls, asset
    return cls

rules = child("BP_Rules", "OrbitBridge.PowerRules" if managed else name+".NativeRules")
lift = child("BP_Lift", "OrbitBridge.PowerGate" if managed else name+".NativeGate")
shell = child("BP_Calibration", "OrbitBridge.PowerLab" if managed else name+".PowerLab")
lab = next((a for a in actors.get_all_level_actors() if a.get_class()==shell), None)
if not lab:
    lab = actors.spawn_actor_from_class(shell,ue.Vector(0,0,0))
lab.set_actor_label("Power Shift  |  Calibration")
lab.set_editor_property("rules_class", rules)
lab.set_editor_property("gate_class", lift)
lab.set_editor_property("reach", 280.0)
editor.set_level_viewport_camera_info(ue.Vector(126,0,162),ue.Rotator(0,0,0))
actors.select_nothing()
assert level.save_current_level()
lib.save_directory(out)
