import struct
from pathlib import Path

import unreal as ue


FOLDER = "/Game/Orbit/Signals"
SIZE = 256
EDIT = ue.MaterialEditingLibrary
EMISSIVE = ue.MaterialProperty.MP_EMISSIVE_COLOR
CAPTURE_DEFAULT = "/Engine/EngineResources/SlatePost0_RT"


def grid(x, y):
    dx, dy = x % 32, y % 32
    if dx < 3 and dy < 3:
        return 255
    if dx < 2 or dy < 2:
        return 212
    return 49 if dx == 2 or dy == 2 else 76


def stripes(x, y):
    offset = (x + y) % 64
    if offset < 2 or 35 <= offset < 38:
        return 245
    if offset < 26:
        return 211
    return 58


def create_texture(name, luminance):
    source = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_saved_dir())) / f"{name}.tga"
    # Uncompressed 24-bit TGA, top-left origin. Both periods divide SIZE to tile without a seam.
    header = struct.pack("<BBB5x4xHHBB", 0, 0, 2, SIZE, SIZE, 24, 32)
    texels = bytearray()
    for y in range(SIZE):
        for x in range(SIZE):
            value = luminance(x, y)
            texels.extend((value, value, value - 1))
    source.write_bytes(header + texels)

    task = ue.AssetImportTask()
    task.set_editor_property("factory", ue.TextureFactory())
    task.set_editor_property("filename", str(source))
    task.set_editor_property("destination_path", FOLDER)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", True)
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = ue.load_asset(f"{FOLDER}/{name}")
    if not isinstance(texture, ue.Texture2D):
        raise RuntimeError(f"Could not import {source}")
    return texture


def create_material(texture):
    material = ue.AssetToolsHelpers.get_asset_tools().create_asset(
        "M_Signal", FOLDER, ue.Material, ue.MaterialFactoryNew()
    )
    if not material:
        raise RuntimeError("Could not create M_Signal")
    material.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
    tint = EDIT.create_material_expression(material, ue.MaterialExpressionVectorParameter, -650, -120)
    tint.set_editor_property("parameter_name", "Color")
    tint.set_editor_property("default_value", ue.LinearColor(0.12, 0.84, 0.75, 1))
    pattern = EDIT.create_material_expression(material, ue.MaterialExpressionTextureSampleParameter2D, -650, 120)
    pattern.set_editor_property("parameter_name", "Pattern")
    pattern.set_editor_property("texture", texture)
    multiply = EDIT.create_material_expression(material, ue.MaterialExpressionMultiply, -290, 0)
    if not (
        EDIT.connect_material_expressions(tint, "", multiply, "A")
        and EDIT.connect_material_expressions(pattern, "RGB", multiply, "B")
        and EDIT.connect_material_property(multiply, "", EMISSIVE)
    ):
        raise RuntimeError("Failed to connect Color × Pattern to Emissive Color")
    EDIT.recompile_material(material)
    if not ue.EditorAssetLibrary.save_loaded_asset(material, False):
        raise RuntimeError("Could not save M_Signal")


def create_preview():
    preview = ue.AssetToolsHelpers.get_asset_tools().create_asset(
        "M_SignalPreview", FOLDER, ue.Material, ue.MaterialFactoryNew()
    )
    if not preview:
        raise RuntimeError("Could not create M_SignalPreview")
    preview.set_editor_property("material_domain", ue.MaterialDomain.MD_UI)
    preview.set_editor_property("blend_mode", ue.BlendMode.BLEND_TRANSLUCENT)
    capture = EDIT.create_material_expression(preview, ue.MaterialExpressionTextureSampleParameter2D, -610, 0)
    capture.set_editor_property("parameter_name", "Capture")
    capture.set_editor_property("texture", ue.load_asset(CAPTURE_DEFAULT))
    capture.set_editor_property("sampler_type", ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    # SceneColorHDR stores inverse opacity in alpha.
    opacity = EDIT.create_material_expression(preview, ue.MaterialExpressionOneMinus, -260, 100)
    if not (
        EDIT.connect_material_property(capture, "RGB", EMISSIVE)
        and EDIT.connect_material_expressions(capture, "A", opacity, "")
        and EDIT.connect_material_property(opacity, "", ue.MaterialProperty.MP_OPACITY)
    ):
        raise RuntimeError("Failed to connect the preview's final color or inverse opacity")
    EDIT.recompile_material(preview)
    if not ue.EditorAssetLibrary.save_loaded_asset(preview, False):
        raise RuntimeError("Could not save M_SignalPreview")


def verify():
    textures = [ue.load_asset(f"{FOLDER}/T_Signal{suffix}") for suffix in ("A", "B")]
    for texture in textures:
        if not isinstance(texture, ue.Texture2D) or (texture.blueprint_get_size_x(), texture.blueprint_get_size_y()) != (SIZE, SIZE):
            raise RuntimeError(f"Invalid signal texture {texture}")
        print(f"Verified {texture.get_path_name()} {SIZE}x{SIZE}")
    material = ue.load_asset(f"{FOLDER}/M_Signal")
    if not isinstance(material, ue.Material) or material.get_editor_property("shading_model") != ue.MaterialShadingModel.MSM_UNLIT:
        raise RuntimeError("M_Signal should be an unlit surface")
    if (
        EDIT.get_num_material_expressions(material) != 3
        or EDIT.get_material_default_texture_parameter_value(material, "Pattern") != textures[0]
        or EDIT.get_material_default_vector_parameter_value(material, "Color") != ue.LinearColor(0.12, 0.84, 0.75, 1)
    ):
        raise RuntimeError("Invalid M_Signal graph, Color or Pattern")
    print(f"Verified {material.get_path_name()} unlit Color=(0.12,0.84,0.75,1) Pattern=T_SignalA")
    preview = ue.load_asset(f"{FOLDER}/M_SignalPreview")
    if (
        not isinstance(preview, ue.Material)
        or preview.get_editor_property("material_domain") != ue.MaterialDomain.MD_UI
        or preview.get_editor_property("blend_mode") != ue.BlendMode.BLEND_TRANSLUCENT
        or EDIT.get_num_material_expressions(preview) != 2
        or EDIT.get_material_default_texture_parameter_value(preview, "Capture") != ue.load_asset(CAPTURE_DEFAULT)
    ):
        raise RuntimeError("Invalid preview domain, blend mode or Capture parameter")
    print(f"Verified {preview.get_path_name()} UI translucent Capture={CAPTURE_DEFAULT}")


if "-OrbitAssets=Create" in ue.SystemLibrary.get_command_line().split():
    first = create_texture("T_SignalA", grid)
    create_texture("T_SignalB", stripes)
    create_material(first)
    create_preview()
verify()
