"""UE 5.9 Python commandlet. Set SHIFT_ART_DIR to a scratch directory containing SK_Sentinel.fbx.
This is a build tool for the managed example. The game only needs the resulting Combat assets.
"""
import os
import sys
from pathlib import Path
import unreal as ue

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import MakeSounds as fx

work = Path(os.environ["SHIFT_ART_DIR"])
fx.OUT = work
dst = "/Game/PowerShift/Combat"
tools = ue.AssetToolsHelpers.get_asset_tools()
lib = ue.EditorAssetLibrary
graph = ue.MaterialEditingLibrary


def sound_effects():
    # An accelerating, gated scanner chirp. The cue ends before the impact.
    c = fx.Cue("Charge", 1.32)
    for i, t in enumerate((0, .43, .75, .98, 1.14)):
        c.tone(t, .14, .5, 495 + 67 * i, 720 + 110 * i, decay=17)
        c.air(t, .09, .3, 1750, 1.1)
    c.tone(.22, 1.06, .24, 118, 410, decay=0, attack=.71, release=.07)
    c.write(-9)
    c = fx.Cue("Impact", .62)
    c.tone(0, .45, .94, 135, 39, decay=10)
    c.air(0, .29, 1.25, 570, .8, decay=11)
    c.air(.01, .24, .6, 2300, 1.25, decay=24)
    c.hit(.042, .31, 194)
    c.write(-5)
    c = fx.Cue("Deflect", .57)
    c.air(0, .27, 1.2, 2900, .73, decay=16)
    c.tone(0, .36, .48, 390, 1540, decay=10)
    c.tone(.022, .48, .25, 1195, 1220, decay=8)
    c.write(-8)
    c = fx.Cue("Discharge", .26)
    c.air(0, .14, .74, 1560, .62, decay=29)
    c.tone(.005, .19, .67, 1240, 115, decay=22)
    c.write(-11)
    c = fx.Cue("Rupture", .92)
    c.air(0, .68, 1.2, 700, .85, decay=7)
    c.tone(0, .66, .94, 163, 34, decay=6)
    for t in (.028, .11, .18, .32):
        c.hit(t, .29 - .51 * t, 603 - t * 813)
    c.write(-6)


def import_asset(path, options=None):
    task = ue.AssetImportTask()
    task.filename = str(path)
    task.destination_path = dst
    task.automated = True
    task.replace_existing = True
    task.save = True
    if options:
        task.options = options
    tools.import_asset_tasks([task])
    assert task.imported_object_paths, path
    ue.log(f"Combat import {task.imported_object_paths}")


def asset(name, cls, factory):
    if lib.does_asset_exist(dst + "/" + name):
        return lib.load_asset(dst + "/" + name)
    return tools.create_asset(name, dst, cls, factory())


def surface():
    master = asset("M_Sentinel", ue.Material, ue.MaterialFactoryNew)
    master.set_editor_property("used_with_skeletal_mesh", True)
    graph.delete_all_material_expressions(master)
    for i, (key, value, output) in enumerate([
        ("Tint", ue.LinearColor(.4, .48, .5, 1), ue.MaterialProperty.MP_BASE_COLOR),
        ("Metal", .1, ue.MaterialProperty.MP_METALLIC),
        ("Roughness", .35, ue.MaterialProperty.MP_ROUGHNESS),
        ("Emission", ue.LinearColor(0, 0, 0, 1), ue.MaterialProperty.MP_EMISSIVE_COLOR),
    ]):
        cls = ue.MaterialExpressionScalarParameter if isinstance(value, float) else ue.MaterialExpressionVectorParameter
        node = graph.create_material_expression(master, cls, -430, -360 + i * 200)
        node.set_editor_property("parameter_name", key)
        node.set_editor_property("default_value", value)
        assert graph.connect_material_property(node, "", output)
    graph.recompile_material(master)
    assert lib.save_loaded_asset(master, False)
    return master


def paint(model):
    # Color, metallic, roughness and self-illumination in the facility's fixed exposure.
    palette = {
        "Armor": ((.83, .88, .89), .12, .29, .26),
        "Alloy": ((.30, .39, .43), .68, .27, .18),
        "Graphite": ((.028, .047, .068), .53, .41, .25),
        "Rescue": ((1., .22, .018), .16, .32, .35),
        "Lens": ((1., .052, .006), .15, .19, 5.),
        "Drive": ((.013, .65, 1.), .22, .18, 3.5),
    }
    slots = list(model.get_editor_property("materials"))
    names = [str(slot.get_editor_property("material_slot_name")) for slot in slots]
    ue.log(f"Sentinel slots {names} bounds {model.get_bounds().box_extent}")
    assert set(names) == set(palette), names
    master = surface()
    for slot, name in zip(slots, names):
        color, metal, roughness, gain = palette[name]
        mat = asset("MI_" + name, ue.MaterialInstanceConstant, ue.MaterialInstanceConstantFactoryNew)
        graph.set_material_instance_parent(mat, master)
        graph.set_material_instance_vector_parameter_value(mat, "Tint", ue.LinearColor(*color, 1))
        graph.set_material_instance_vector_parameter_value(mat, "Emission", ue.LinearColor(*(v * gain for v in color), 1))
        graph.set_material_instance_scalar_parameter_value(mat, "Metal", metal)
        graph.set_material_instance_scalar_parameter_value(mat, "Roughness", roughness)
        graph.update_material_instance(mat)
        assert lib.save_loaded_asset(mat, False)
        slot.set_editor_property("material_interface", mat)
    model.set_editor_property("materials", slots)
    assert lib.save_loaded_asset(model, False)


sound_effects()
options = ue.FbxImportUI()
options.automated_import_should_detect_type = False
options.mesh_type_to_import = ue.FBXImportType.FBXIT_SKELETAL_MESH
options.import_as_skeletal = True
options.import_mesh = True
options.import_materials = False
options.import_textures = False
options.import_animations = False
options.create_physics_asset = False
options.skeletal_mesh_import_data.normal_import_method = ue.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
import_asset(work / "SK_Sentinel.fbx", options)
model = lib.load_asset(dst + "/SK_Sentinel")
assert isinstance(model, ue.SkeletalMesh) and model.get_editor_property("skeleton")
paint(model)
for name in ("Charge", "Impact", "Deflect", "Discharge", "Rupture"):
    import_asset(work / (name + ".wav"))
ue.log("Sentinel combat assets ready")
