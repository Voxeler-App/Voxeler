# SPDX-License-Identifier: MIT
# Renders the scene Voxeler left in a folder with Cycles, which comes as a part of Blender.
import json
import math
import os
import re
import sys

sys.path.insert(0, sys.argv[1])
import bpy
import numpy as np
from mathutils import Matrix, Vector

FOLDER = sys.argv[-1]
with open(os.path.join(FOLDER, "scene.json"), encoding="utf-8") as file:
    SCENE = json.load(file)


def say(kind, text):
    try:
        print(f"@{kind} {text}", flush=True)
    except BrokenPipeError:
        # Voxeler is gone. Blender would go on without it.
        os._exit(1)


def tree_of(owner):
    if owner.node_tree is None:
        owner.use_nodes = True
    owner.node_tree.nodes.clear()
    return owner.node_tree


def add(tree, kind, **inputs):
    node = tree.nodes.new(kind)
    for name, value in inputs.items():
        node.inputs[name.replace("_", " ")].default_value = value
    return node


def rgba(color, scale=1.0):
    return (*(c * scale for c in color), 1.0)


def material_of(part, name):
    material = bpy.data.materials.new(name)
    tree = tree_of(material)
    output = tree.nodes.new("ShaderNodeOutputMaterial")
    color = rgba(part["color"])
    if part["kind"] == "matte":
        surface = add(tree, "ShaderNodeBsdfDiffuse", Color=color)
    elif part["kind"] == "light":
        surface = add(tree, "ShaderNodeEmission", Color=color, Strength=part["light"])
    else:
        surface = add(tree, "ShaderNodeBsdfPrincipled", Base_Color=color, Roughness=part["roughness"], IOR=part["refraction"])
        if part["kind"] == "metal":
            surface.inputs["Metallic"].default_value = part["metalness"]
            surface.inputs["Specular IOR Level"].default_value = 0.0
        elif part["kind"] == "wax":
            surface.subsurface_method = "RANDOM_WALK"
            surface.inputs["Subsurface Weight"].default_value = 1.0
            surface.inputs["Subsurface Radius"].default_value = (1.0, 1.0, 1.0)
            surface.inputs["Subsurface Scale"].default_value = 1.0 / max(part["extinction"], 0.1)
        elif part["kind"] == "glass":
            clear = add(tree, "ShaderNodeBsdfPrincipled", Base_Color=(1.0, 1.0, 1.0, 1.0), Roughness=part["roughness"], IOR=part["refraction"], Transmission_Weight=1.0)
            matte = add(tree, "ShaderNodeBsdfDiffuse", Color=color)
            surface = add(tree, "ShaderNodeMixShader", Fac=part["clarity"])
            tree.links.new(matte.outputs[0], surface.inputs[1])
            tree.links.new(clear.outputs[0], surface.inputs[2])
            inside = add(tree, "ShaderNodeVolumeAbsorption", Color=color, Density=part["extinction"])
            tree.links.new(inside.outputs[0], output.inputs["Volume"])
    tree.links.new(surface.outputs[0], output.inputs["Surface"])
    return material


def add_faces(name, corners, material):
    count = len(corners)
    mesh = bpy.data.meshes.new(name)
    mesh.vertices.add(count)
    mesh.vertices.foreach_set("co", corners.ravel())
    mesh.loops.add(count)
    mesh.loops.foreach_set("vertex_index", np.arange(count, dtype=np.int32))
    mesh.polygons.add(count // 4)
    mesh.polygons.foreach_set("loop_start", np.arange(0, count, 4, dtype=np.int32))
    mesh.shade_flat()
    mesh.update(calc_edges=True)
    mesh.materials.append(material)
    thing = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(thing)
    return thing


def add_parts():
    corners = np.fromfile(os.path.join(FOLDER, "corners.raw"), "<f4").reshape(-1, 3)
    at = 0
    for i, part in enumerate(SCENE["parts"]):
        count = part["faces"] * 4
        add_faces(f"part {i}", corners[at:at + count], material_of(part, f"part {i}"))
        at += count


def add_ground():
    ground = SCENE.get("ground")
    if not ground:
        return
    x, y, _ = SCENE["center"]
    reach = 200.0 * SCENE["size"]
    corners = np.array([(x + a * reach, y + b * reach, ground["height"]) for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1))], dtype=np.float32)
    # Voxels stand on it, so it lies a little lower than their undersides.
    corners[:, 2] -= 2e-3
    plane = add_faces("ground", corners, material_of({"kind": "matte", "color": ground["color"]}, "ground"))
    plane.visible_camera = ground["shown"]


def add_fog():
    fog = SCENE.get("fog")
    if not fog:
        return
    material = bpy.data.materials.new("fog")
    tree = tree_of(material)
    output = tree.nodes.new("ShaderNodeOutputMaterial")
    place = tree.nodes.new("ShaderNodeNewGeometry")
    split = tree.nodes.new("ShaderNodeSeparateXYZ")
    tree.links.new(place.outputs["Position"], split.inputs[0])

    def math_node(kind, first, second):
        node = tree.nodes.new("ShaderNodeMath")
        node.operation = kind
        tree.links.new(first, node.inputs[0])
        node.inputs[1].default_value = second
        return node.outputs[0]

    up = math_node("SUBTRACT", split.outputs["Z"], fog["ground"])
    falling = math_node("MULTIPLY", up, -1.0 / fog["height"])
    thin = tree.nodes.new("ShaderNodeMath")
    thin.operation = "EXPONENT"
    tree.links.new(falling, thin.inputs[0])
    density = math_node("MULTIPLY", thin.outputs[0], fog["density"])
    scatter = add(tree, "ShaderNodeVolumeScatter", Color=rgba(fog["color"]), Anisotropy=fog["forward"])
    absorb = add(tree, "ShaderNodeVolumeAbsorption", Color=rgba(fog["color"]))
    both = tree.nodes.new("ShaderNodeAddShader")
    for i, node in enumerate((scatter, absorb)):
        tree.links.new(density, node.inputs["Density"])
        tree.links.new(node.outputs[0], both.inputs[i])
    tree.links.new(both.outputs[0], output.inputs["Volume"])
    x, y, _ = SCENE["center"]
    reach, low, high = 6.0 * SCENE["size"], fog["ground"], fog["ground"] + 7.0 * fog["height"]
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=(x, y, (low + high) / 2.0), scale=(2.0 * reach, 2.0 * reach, high - low))
    bpy.context.object.data.materials.append(material)


def add_lights():
    world = bpy.data.worlds.new("sky")
    bpy.context.scene.world = world
    tree = tree_of(world)
    output = tree.nodes.new("ShaderNodeOutputWorld")
    light = add(tree, "ShaderNodeBackground", Color=rgba(SCENE["sky"].get("light", (0.0, 0.0, 0.0))), Strength=1.0)
    tree.links.new(light.outputs[0], output.inputs["Surface"])
    if "image" in SCENE["sky"]:
        image = tree.nodes.new("ShaderNodeTexEnvironment")
        image.image = bpy.data.images.load(os.path.join(FOLDER, SCENE["sky"]["image"]))
        tree.links.new(image.outputs["Color"], light.inputs["Color"])
    sun = SCENE.get("sun")
    if not sun:
        return
    lamp = bpy.data.lights.new("sun", "SUN")
    strength = max(sun["light"])
    lamp.energy = strength
    lamp.color = [c / strength if strength > 0.0 else 0.0 for c in sun["light"]]
    lamp.angle = 2.0 * sun["radius"]
    thing = bpy.data.objects.new("sun", lamp)
    thing.rotation_mode = "QUATERNION"
    thing.rotation_quaternion = Vector(sun["toward"]).to_track_quat("Z", "Y")
    bpy.context.scene.collection.objects.link(thing)


def add_camera():
    view = SCENE["camera"]
    right, up, forward = (Vector(view[name]) for name in ("right", "up", "forward"))
    camera = bpy.data.cameras.new("camera")
    thing = bpy.data.objects.new("camera", camera)
    turn = Matrix((right.normalized(), up.normalized(), -forward.normalized())).transposed()
    thing.matrix_world = Matrix.Translation(view["eye"]) @ turn.to_4x4()
    camera.sensor_fit = "VERTICAL"
    camera.clip_start, camera.clip_end = 0.01, 1e6
    if view["kind"] == "panorama":
        camera.type = "PANO"
        camera.panorama_type = "EQUIRECTANGULAR"
    elif view["kind"] == "parallel":
        camera.type = "ORTHO"
        camera.ortho_scale = 2.0 * up.length
    else:
        camera.angle_y = 2.0 * math.atan(up.length)
    if view["lens"] > 0.0 and view["kind"] != "panorama":
        camera.dof.use_dof = True
        camera.dof.focus_distance = view["focus"]
        unit = 1.0 if view["kind"] == "parallel" else camera.lens * 1e-3
        camera.dof.aperture_fstop = unit / (2.0 * view["lens"])
        camera.dof.aperture_blades = view["blades"] if view["blades"] > 2 else 0
        camera.dof.aperture_rotation = view["blade_turn"]
    bpy.context.scene.collection.objects.link(thing)
    bpy.context.scene.camera = thing


def use_gpu():
    preferences = bpy.context.preferences.addons["cycles"].preferences
    for kind in ("METAL", "OPTIX", "CUDA", "HIP", "ONEAPI"):
        try:
            preferences.compute_device_type = kind
        except TypeError:
            continue
        preferences.refresh_devices()
        found = [d for d in preferences.devices if d.type == kind]
        for device in preferences.devices:
            device.use = device.type == kind
        if found:
            return True
    return False


def set_up():
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.render.resolution_x, scene.render.resolution_y = SCENE["width"], SCENE["height"]
    scene.render.resolution_percentage = 100
    scene.render.film_transparent = not SCENE["open_sky"]
    cycles = scene.cycles
    gpu = use_gpu()
    cycles.device = "GPU" if gpu else "CPU"
    cycles.samples = SCENE["samples"]
    cycles.use_adaptive_sampling = True
    cycles.adaptive_threshold = 0.01
    cycles.use_denoising = SCENE["denoise"]
    if SCENE["denoise"]:
        cycles.denoiser = "OPENIMAGEDENOISE"
        cycles.denoising_input_passes = "RGB_ALBEDO_NORMAL"
        cycles.denoising_prefilter = "ACCURATE"
        cycles.denoising_use_gpu = gpu
    bounces = SCENE["bounces"]
    cycles.diffuse_bounces = cycles.glossy_bounces = bounces
    # Light needs several to cross glass, however few the rest gets.
    cycles.transmission_bounces = bounces + 12
    cycles.volume_bounces = SCENE["scatter_bounces"]
    cycles.max_bounces = bounces + 12
    cycles.sample_clamp_indirect = 24.0


STEP = re.compile(r"Sample (\d+)/(\d+)")


def follow(stats, *_):
    step = STEP.search(stats)
    if step:
        say("done", int(step[1]) / int(step[2]))
    else:
        say("doing", stats.split("|")[-1].strip())


def save_picture():
    scene = bpy.context.scene
    output = scene.render.image_settings
    output.file_format = "OPEN_EXR"
    output.color_mode = "RGBA"
    output.color_depth = "32"
    path = os.path.join(FOLDER, "picture.exr")
    bpy.data.images["Render Result"].save_render(path)
    image = bpy.data.images.load(path)
    pixels = np.empty(SCENE["width"] * SCENE["height"] * 4, dtype=np.float32)
    image.pixels.foreach_get(pixels)
    rows = pixels.reshape(SCENE["height"], -1)[::-1]
    rows.astype("<f4").tofile(os.path.join(FOLDER, "picture.raw"))


bpy.ops.wm.read_factory_settings(use_empty=True)
say("doing", "Building the scene")
add_parts()
add_ground()
add_fog()
add_lights()
add_camera()
set_up()
bpy.app.handlers.render_stats.append(follow)
bpy.ops.render.render()
save_picture()
