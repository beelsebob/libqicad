# Renders the solder reflow prototype's glTF scene (Tests/SolderReflowDemo.cpp,
# docs/SolderReflow.md) from a few viewpoints, with back-face culling on so that
# any face turned the wrong way shows as a hole.
#
#   Blender -b --python Tools/RenderSolderReflow.py -- scene.glb outDir [samples]

import math
import os
import sys

import bpy
from mathutils import Vector

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
if len(argv) < 2:
    raise SystemExit("usage: Blender -b --python RenderSolderReflow.py -- scene.glb outDir [samples]")
scene_path, out_dir = argv[0], argv[1]
samples = int(argv[2]) if len(argv) > 2 else 96
os.makedirs(out_dir, exist_ok=True)

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=scene_path)

# The file is in metres (a millimetre a thousandth); scale it up so that a
# millimetre is a Blender unit and the lights and cameras need no care.
roots = [o for o in bpy.context.scene.objects if o.parent is None]
for o in roots:
    o.scale = (o.scale[0] * 1000.0, o.scale[1] * 1000.0, o.scale[2] * 1000.0)
    o.location = o.location * 1000.0
bpy.context.view_layer.update()

for material in bpy.data.materials:
    material.use_backface_culling = True
    if hasattr(material, "use_backface_culling_shadow"):
        material.use_backface_culling_shadow = False

scene = bpy.context.scene
scene.render.engine = "CYCLES"
scene.cycles.device = "CPU"
scene.cycles.samples = samples
scene.cycles.use_denoising = True
scene.render.resolution_x = 1600
scene.render.resolution_y = 1000
scene.render.film_transparent = False
scene.view_settings.view_transform = "AgX" if "AgX" in [v.identifier for v in scene.view_settings.bl_rna.properties["view_transform"].enum_items] else "Filmic"

world = bpy.data.worlds.new("World")
scene.world = world
world.use_nodes = True
background = world.node_tree.nodes["Background"]
background.inputs[0].default_value = (0.8, 0.82, 0.85, 1.0)
background.inputs[1].default_value = 0.6


def light(name, kind, location, energy, size=1.0, rotation=None):
    data = bpy.data.lights.new(name, kind)
    data.energy = energy
    if kind == "AREA":
        data.size = size
    obj = bpy.data.objects.new(name, data)
    obj.location = location
    if rotation:
        obj.rotation_euler = rotation
    else:
        direction = Vector((0.0, 0.0, 0.0)) - Vector(location)
        obj.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
    scene.collection.objects.link(obj)
    return obj


light("Key", "AREA", (-3.0, -5.0, 6.0), 900.0, 4.0)
light("Fill", "AREA", (6.0, -2.0, 3.0), 300.0, 3.0)
light("Rim", "AREA", (2.0, 6.0, 4.0), 400.0, 3.0)

camera_data = bpy.data.cameras.new("Camera")
camera_data.lens = 85.0
camera_data.clip_start = 0.01
camera = bpy.data.objects.new("Camera", camera_data)
scene.collection.objects.link(camera)
scene.camera = camera


def shoot(name, target, distance, azimuth, elevation, lens=85.0):
    """Renders from `distance` away from `target`, at `azimuth` degrees round
    from -y and `elevation` degrees up."""
    a = math.radians(azimuth)
    e = math.radians(elevation)
    offset = Vector((math.sin(a) * math.cos(e), -math.cos(a) * math.cos(e), math.sin(e))) * distance
    camera.location = Vector(target) + offset
    camera.rotation_euler = (Vector(target) - camera.location).to_track_quat("-Z", "Y").to_euler()
    camera_data.lens = lens
    scene.render.filepath = os.path.join(out_dir, name + ".png")
    bpy.ops.render.render(write_still=True)
    print("rendered", scene.render.filepath)


# Board coordinates in millimetres, z up (the importer turns glTF's y up back).
shoot("overview", (0.4, 0.5, 0.0), 14.0, 20.0, 38.0, lens=60.0)
shoot("chip", (0.0, 0.0, 0.15), 6.0, 35.0, 25.0)
shoot("chipEnd", (1.0, 0.0, 0.15), 3.4, 70.0, 12.0)
shoot("lonePads", (-2.6, 0.8, 0.0), 5.5, 15.0, 22.0)
shoot("pin", (2.8, 0.0, 0.25), 4.5, 25.0, 25.0)
