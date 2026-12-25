"""Blender 5.x, factory-startup, background. Export the PowerShift interceptor in centimetres.
blender -b --factory-startup --python MakeSentinel.py -- path/to/SK_Sentinel.fbx
"""
import math
import sys
from pathlib import Path

import bpy
from mathutils import Euler

out = Path(sys.argv[sys.argv.index("--") + 1]).resolve()
assert bpy.app.background and out.suffix.lower() == ".fbx"
out.parent.mkdir(parents=True, exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.context.scene.unit_settings.system = 'METRIC'
bpy.context.scene.unit_settings.scale_length = .01
parts = []
materials = {name: bpy.data.materials.new(name) for name in ("Armor", "Graphite", "Alloy", "Rescue", "Lens", "Drive")}
pi = math.pi
face = (0, pi / 2, 0)


def part(mat, size, rotation, bevel=0):
    obj = bpy.context.object
    obj.data.materials.append(materials[mat])
    obj.scale = size
    obj.rotation_euler = Euler(rotation)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    if bevel:
        edge = obj.modifiers.new("Fillets", 'BEVEL')
        edge.width = bevel
        edge.segments = 3
        edge.harden_normals = True
        bpy.ops.object.modifier_apply(modifier=edge.name)
    parts.append(obj)
    return obj


def box(mat, at, size, bevel=.6, rot=(0, 0, 0)):
    bpy.ops.mesh.primitive_cube_add(size=1, location=at)
    part(mat, size, rot, bevel)


def barrel(mat, at, r, depth, front=True, edge=.35, sides=48):
    bpy.ops.mesh.primitive_cylinder_add(vertices=sides, radius=r, depth=depth, location=at)
    part(mat, (1, 1, 1), face if front else (0, 0, 0), edge)


def torus(mat, at, r, tube, front=True):
    bpy.ops.mesh.primitive_torus_add(major_segments=48, minor_segments=10,
                                    major_radius=r, minor_radius=tube, location=at)
    part(mat, (1, 1, 1), face if front else (0, 0, 0))
    bpy.ops.object.shade_smooth()


# The optic sits inside a recessed, armoured ball turret. Forward is +X.
box("Graphite", (-3, 0, 1), (44, 53, 41), 12)
box("Armor", (-5, 0, 19), (48, 52, 14), 6, (0, -.08, 0))
box("Graphite", (1, 0, 26.7), (22, 21, 1.6), .7, (0, -.08, 0))
for i in range(5):
    box("Alloy", (-6 + i * 3.4, 0, 27.4 + i * .27), (1.1, 16, .9), .33)
box("Alloy", (-3, 0, -17), (34, 50, 11), 5)
box("Rescue", (5, 0, -22), (18, 25, 6), 2)
for x, radius, depth, mat in [(12, 23, 18, "Graphite"), (21, 21, 3, "Alloy"),
                             (23, 19.8, 4, "Graphite"), (24, 15.4, 3, "Rescue"),
                             (26, 13.7, 3, "Graphite"), (27.5, 9, 2, "Lens")]:
    barrel(mat, (x, 0, 0), radius, depth)
torus("Lens", (26, 0, 0), 16.9, .94)
torus("Alloy", (27.7, 0, 0), 11.9, .73)
torus("Graphite", (28.5, 0, 0), 7.2, .8)
bpy.ops.mesh.primitive_uv_sphere_add(segments=40, ring_count=16, location=(28, 0, 0))
part("Lens", (2.8, 6.5, 6.5), (0, 0, 0))
bpy.ops.object.shade_smooth()
for i in range(12):
    angle = i * pi / 6
    y, z = math.cos(angle), math.sin(angle)
    box("Alloy" if i % 3 else "Graphite", (26, 18.3 * y, 18.3 * z),
        (2, 3.2, 1.6 if i % 3 else 4), .3, (angle, 0, 0))

# Twin lift nacelles. The fairings, fins, recessed vents and rails make a
# distinct silhouette even with a fully dark optic or in side view.
for s in (-1, 1):
    box("Graphite", (-3, s * 35, 1), (26, 32, 13), 4, (s * .16, 0, 0))
    box("Rescue", (4, s * 33, 5), (13, 28, 8), 2.4, (s * .16, 0, 0))
    box("Armor", (8, s * 24, 0), (35, 11, 35), 5, (-s * .18, 0, 0))
    box("Rescue", (25, s * 25.7, 9), (2, 6, 10), .7, (-s * .18, 0, 0))
    for i in range(3):
        box("Graphite", (25.4, s * (23.7 - i * .63), 1 - i * 3.4),
            (1.6, 6, 1.5), .45, (-s * .18, 0, 0))
    box("Graphite", (-7, s * 51, 5), (54, 27, 31), 9, (0, -.08, 0))
    box("Armor", (-4, s * 52, 15), (52, 29, 18), 7, (0, -.13, 0))
    box("Rescue", (-3, s * 54, 24), (40, 5, 1.2), .45, (0, -.13, 0))
    box("Armor", (-6, s * 60, -3), (40, 12, 18), 5, (s * .30, 0, 0))
    box("Graphite", (-9, s * 66, -1), (24, 2, 7), .8)
    for i in range(5):
        box("Alloy", (-17 + 4 * i, s * 67, -1), (1.3, 1, 5), .35, (0, -.35, 0))
    box("Rescue", (-24, s * 62, 22), (15, 4, 28), 1.8, (-s * .38, -.45, 0))
    box("Graphite", (-29, s * 66.1, 32), (15, 4.2, 4), .9, (-s * .38, -.45, 0))
    box("Drive", (-30, s * 65, 33), (9, 4.4, 1.7), .45, (-s * .38, -.45, 0))
    box("Graphite", (19, s * 51, 6), (10, 25, 18), 4)
    for i in (-1, 0, 1):
        box("Lens" if i == 1 else "Alloy", (24, s * 51, 6 + i * 4.1), (1.6, 17, 1.7), .6)
    for y in (41, 61):
        barrel("Alloy", (23.8, s * y, 6), .95, 1.3, edge=.16, sides=12)
    for z, radius, depth, mat in [(-10, 13, 7, "Alloy"), (-15, 12, 5, "Graphite"),
                                  (-18, 11, 2, "Drive"), (-20, 10, 3, "Graphite"),
                                  (-21.8, 8, 1.2, "Drive")]:
        barrel(mat, (-5, s * 50, z), radius, depth, False)
    torus("Alloy", (-5, s * 50, -14), 12, .74, False)
    box("Graphite", (1, s * 22, -21), (26, 6, 12), 2.7, (0, -.32, 0))
    box("Drive", (14, s * 22, -17), (1.8, 4, 5), .6, (0, -.32, 0))
    barrel("Alloy", (-32, s * 51, 4), 10, 6)
    barrel("Graphite", (-36, s * 51, 4), 8, 4)
    torus("Drive", (-38, s * 51, 4), 5.7, .98)

bpy.ops.object.select_all(action='SELECT')
bpy.context.view_layer.objects.active = parts[0]
bpy.ops.object.join()
body = bpy.context.object
body.name = "Interceptor"
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
# A rigid single-bone skin keeps the normal UE animation instance and notify path.
bpy.ops.object.armature_add(enter_editmode=True, location=(0, 0, 0))
rig = bpy.context.object
rig.name = "Armature"
root = rig.data.edit_bones[0]
root.name = "Root"
root.tail = (0, 0, 12)
bpy.ops.object.mode_set(mode='OBJECT')
body.parent = rig
body.modifiers.new("Armature", 'ARMATURE').object = rig
body.vertex_groups.new(name="Root").add(range(len(body.data.vertices)), 1, 'REPLACE')
bpy.ops.export_scene.fbx(filepath=str(out), object_types={'ARMATURE', 'MESH'},
                         add_leaf_bones=False, use_armature_deform_only=True,
                         mesh_smooth_type='FACE', bake_anim=False, use_triangles=True)
print(f"Sentinel: {len(body.data.vertices)} vertices, bounds {body.dimensions[:]}, {out}")
