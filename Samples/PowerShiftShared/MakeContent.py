"""Run in a UE 5.9 Editor with Python and Editor Scripting enabled."""
import unreal as ue
from pathlib import Path

dst = "/Game/PowerShift"
assets = ue.AssetToolsHelpers.get_asset_tools()
lib = ue.EditorAssetLibrary
graph = ue.MaterialEditingLibrary
root = Path(__file__).resolve().parent
tasks = []
for wav in sorted((root / "Audio").glob("*.wav")):
    t = ue.AssetImportTask()
    t.filename = str(wav)
    t.automated = True
    t.destination_path = dst + "/Audio"
    t.replace_existing = True
    t.save = True
    tasks.append(t)
assets.import_asset_tasks(tasks)
assert len(tasks)==8 and all(t.imported_object_paths for t in tasks)
mat = lib.load_asset(dst+"/M_Facility") if lib.does_asset_exist(dst+"/M_Facility") else assets.create_asset("M_Facility",dst,ue.Material,ue.MaterialFactoryNew())
graph.delete_all_material_expressions(mat)
mat.set_editor_property("used_with_instanced_static_meshes",True)
def param(name,value,prop,y):
    is_color = isinstance(value,ue.LinearColor)
    kind=ue.MaterialExpressionVectorParameter if is_color else ue.MaterialExpressionScalarParameter
    n=graph.create_material_expression(mat,kind,-420,y)
    n.set_editor_property("parameter_name",name)
    n.set_editor_property("default_value",value)
    assert graph.connect_material_property(n,"",prop)
param("Tint",ue.LinearColor(0.45,0.5,0.52,1),ue.MaterialProperty.MP_BASE_COLOR,-340)
param("Roughness",0.47,ue.MaterialProperty.MP_ROUGHNESS,-70)
param("Emission",ue.LinearColor(0.13,0.14,0.15,1),ue.MaterialProperty.MP_EMISSIVE_COLOR,100)
graph.recompile_material(mat)
lib.save_loaded_asset(mat,False)
level=ue.get_editor_subsystem(ue.LevelEditorSubsystem)
if not lib.does_asset_exist(dst+"/Calibration"):
    assert level.new_level(dst+"/Calibration")
    actors=ue.get_editor_subsystem(ue.EditorActorSubsystem)
    start=actors.spawn_actor_from_class(ue.PlayerStart,ue.Vector(120,0,98))
    start.set_actor_label("01  |  South entrance")
    assert level.save_current_level()
lib.save_directory(dst)
