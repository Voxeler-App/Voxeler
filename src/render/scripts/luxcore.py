# SPDX-License-Identifier: MIT
# Renders the scene Voxeler left in a folder with LuxCore.
import array
import math
import os
import sys
import time

sys.path.insert(0, sys.argv[1])
import pyluxcore

from voxeler_scene import BRIGHTEST, FOLDER, GLASS_BOUNCES, SCENE, SMOOTH, WAX_TURNS, absorption, ground_ply, kept_per_turn, parts, place, say

# On Windows, LuxCore cannot open a path with letters that are not in the code page of the system. So it only gets names.
os.chdir(FOLDER)

VIEW = SCENE["camera"]
PASSES = SCENE["samples"]


def add_part(put, name, part, mesh):
    color, rough = part["color"], max(part["roughness"] ** 2, 1e-3)
    material = f"scene.materials.{name}."
    kind = part["kind"]
    if kind == "matte":
        put(material + "type", "matte")
        put(material + "kd", color)
    elif kind == "light":
        put(material + "type", "matte")
        put(material + "kd", [0.0, 0.0, 0.0])
        put(material + "emission", color)
        put(material + "emission.gain", [part["light"]] * 3)
    elif kind == "plastic":
        put(material + "type", "glossy2")
        put(material + "kd", color)
        put(material + "ks", [0.0, 0.0, 0.0])
        put(material + "index", part["refraction"])
        put(material + "uroughness", rough)
        put(material + "vroughness", rough)
    elif kind == "metal":
        put(material + "type", "disney")
        put(material + "basecolor", color)
        put(material + "metallic", part["metalness"])
        put(material + "roughness", part["roughness"])
        put(material + "specular", 0.0)
    elif kind == "glass":
        inside = f"scene.volumes.{name}inside."
        put(inside + "type", "clear")
        put(inside + "absorption", absorption(part))
        put(inside + "ior", part["refraction"])
        clear, matte = f"scene.materials.{name}clear.", f"scene.materials.{name}matte."
        put(clear + "type", "glass" if part["roughness"] < SMOOTH else "roughglass")
        put(clear + "kr", [1.0, 1.0, 1.0])
        put(clear + "kt", [1.0, 1.0, 1.0])
        put(clear + "uroughness", rough)
        put(clear + "vroughness", rough)
        put(clear + "volume.interior", name + "inside")
        put(matte + "type", "matte")
        put(matte + "kd", color)
        put(material + "type", "mix")
        put(material + "material1", name + "matte")
        put(material + "material2", name + "clear")
        put(material + "amount", part["clarity"])
        put(material + "volume.interior", name + "inside")
    elif kind == "wax":
        inside = f"scene.volumes.{name}inside."
        kept = kept_per_turn(part["color"])
        put(inside + "type", "homogeneous")
        put(inside + "scattering", list(k * part["extinction"] for k in kept))
        put(inside + "absorption", list((1.0 - k) * part["extinction"] for k in kept))
        put(inside + "asymmetry", [0.0, 0.0, 0.0])
        put(inside + "multiscattering", 1)
        put(inside + "ior", 1.0)
        put(material + "type", "null")
        put(material + "volume.interior", name + "inside")
    put(f"scene.objects.{name}.ply", os.path.basename(mesh))
    put(f"scene.objects.{name}.material", name)


def scene_properties():
    properties = pyluxcore.Properties()

    def put(name, value):
        properties.Set(pyluxcore.Property(name, value))

    eye, forward, up = VIEW["eye"], VIEW["forward"], VIEW["up"]
    height = math.sqrt(sum(c * c for c in up))
    aspect = SCENE["width"] / SCENE["height"]
    put("scene.camera.type", {"parallel": "orthographic", "panorama": "environment"}.get(VIEW["kind"], "perspective"))
    put("scene.camera.lookat.orig", eye)
    put("scene.camera.lookat.target", list(e + f * VIEW["focus"] for e, f in zip(eye, forward)))
    put("scene.camera.up", up)
    if VIEW["kind"] == "parallel":
        put("scene.camera.screenwindow", [-aspect * height, aspect * height, -height, height])
    elif VIEW["kind"] == "perspective":
        put("scene.camera.screenwindow", [-aspect, aspect, -1.0, 1.0])
        put("scene.camera.fieldofview", math.degrees(2.0 * math.atan(height)))
    put("scene.camera.autofocus.enable", False)
    put("scene.camera.cliphither", 0.01)
    put("scene.camera.clipyon", 1e6)
    if VIEW["lens"] > 0.0:
        put("scene.camera.lensradius", VIEW["lens"])
        put("scene.camera.focaldistance", VIEW["focus"])

    if "image" in SCENE["sky"]:
        put("scene.lights.sky.type", "infinite")
        put("scene.lights.sky.file", SCENE["sky"]["image"])
        put("scene.lights.sky.gamma", 1.0)
        put("scene.lights.sky.transformation", [-1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0])
    else:
        put("scene.lights.sky.type", "constantinfinite")
        put("scene.lights.sky.color", SCENE["sky"]["light"])
    if "sun" in SCENE:
        sun = SCENE["sun"]
        put("scene.lights.sun.type", "distant")
        put("scene.lights.sun.direction", list(-c for c in sun["toward"]))
        put("scene.lights.sun.color", [1.0, 1.0, 1.0])
        # LuxCore counts the light per area of the disk.
        disk = math.pi * math.sin(sun["radius"]) ** 2
        put("scene.lights.sun.gain", list(c / disk for c in sun["light"]))
        put("scene.lights.sun.theta", math.degrees(sun["radius"]))
    for i, (part, mesh) in enumerate(parts()):
        add_part(put, f"part{i}", part, mesh)
    if "ground" in SCENE:
        add_part(put, "ground", {"kind": "matte", "color": SCENE["ground"]["color"], "roughness": 1.0}, ground_ply())
        put("scene.objects.ground.camerainvisible", not SCENE["ground"]["shown"])
    return properties


def config_properties():
    bounces = SCENE["bounces"]
    turns = WAX_TURNS if any(part["kind"] == "wax" for part in SCENE["parts"]) else 0
    properties = pyluxcore.Properties()
    settings = {
        "renderengine.type": "PATHCPU",
        "sampler.type": "SOBOL",
        "film.hw.enable": False,  # Finishing the picture with OpenCL fails on some Macs.
        "film.width": SCENE["width"],
        "film.height": SCENE["height"],
        "path.pathdepth.total": bounces + 32 + turns,
        "path.pathdepth.diffuse": bounces + turns,
        "path.pathdepth.glossy": bounces,
        "path.pathdepth.specular": bounces + GLASS_BOUNCES,
        "path.clamping.variance.maxvalue": BRIGHTEST,
        "path.forceblackbackground.enable": not SCENE["open_sky"],
        "batch.haltspp": PASSES,
        "film.imagepipelines.0.0.type": "INTEL_OIDN" if SCENE["denoise"] else "NOP",
        "film.outputs.0.type": "RGB_IMAGEPIPELINE",
        "film.outputs.0.filename": "picture.exr",
        "film.outputs.1.type": "ALPHA",
        "film.outputs.1.filename": "alpha.exr",
        "film.outputs.2.type": "ALBEDO",
        "film.outputs.2.filename": "albedo.exr",
        "film.outputs.3.type": "AVG_SHADING_NORMAL",
        "film.outputs.3.filename": "normal.exr",
    }
    for name, value in settings.items():
        properties.Set(pyluxcore.Property(name, value))
    return properties


def main():
    pyluxcore.Init(lambda text: None)
    say("doing", "Building the scene")
    scene = pyluxcore.Scene()
    scene.Parse(scene_properties())
    session = pyluxcore.RenderSession(pyluxcore.RenderConfig(config_properties(), scene))
    session.Start()
    while not session.HasDone():
        time.sleep(0.25)
        session.UpdateStats()
        say("done", session.GetStats().Get("stats.renderengine.pass").GetInt() / PASSES)
    session.Stop()
    film = session.GetFilm()
    say("doing", "Finishing the picture")
    count = SCENE["width"] * SCENE["height"]
    color, alpha = array.array("f", bytes(count * 12)), array.array("f", bytes(count * 4))
    film.GetOutputFloat(pyluxcore.FilmOutputType.RGB_IMAGEPIPELINE, color, 0, True)
    film.GetOutputFloat(pyluxcore.FilmOutputType.ALPHA, alpha)
    row = SCENE["width"]
    out = array.array("f", bytes(count * 16))
    # LuxCore starts at the bottom row.
    for y in range(SCENE["height"]):
        source, to = (SCENE["height"] - 1 - y) * row, y * row * 4
        for c in range(3):
            out[to + c:to + row * 4:4] = color[source * 3 + c:(source + row) * 3:3]
        out[to + 3:to + row * 4:4] = alpha[source:source + row] if not SCENE["open_sky"] else array.array("f", [1.0]) * row
    with open(place("picture.raw"), "wb") as file:
        out.tofile(file)


main()
sys.stdout.flush()
# LuxCore 2.11 crashes while Python takes it apart.
os._exit(0)
