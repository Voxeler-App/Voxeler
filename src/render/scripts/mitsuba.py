# SPDX-License-Identifier: MIT
# Renders the scene Voxeler left in a folder with Mitsuba 3.
import ctypes
import math
import sys

sys.path.insert(0, sys.argv[1])
if sys.platform == "linux":
    ctypes.CDLL("libatomic.so.1")  # Without it Mitsuba fails too, but does not say why.
import drjit as dr
import mitsuba as mi

mi.set_variant("metal_ad_rgb", "cuda_ad_rgb", "llvm_ad_rgb", "scalar_rgb")
if mi.variant() == "scalar_rgb":
    # One path after the other, in Python, would take days.
    sys.exit("Mitsuba needs an NVIDIA graphics card, or the LLVM library on this computer. Cycles and LuxCore work without.")

from voxeler_scene import BRIGHTEST, GLASS_BOUNCES, SCENE, SMOOTH, WAX_TURNS, absorption, ground_ply, kept_per_turn, parts, place, say

VIEW = SCENE["camera"]
WAX_SHINE = 0.08
LIMIT = max([BRIGHTEST] + [part["light"] * max(part["color"]) for part in SCENE["parts"]])  # of one path, which may see a lamp directly
TURNS = 8  # at least, to see how much the light varies
WAVE = 1 << 22  # paths at once

if VIEW["kind"] == "panorama":
    sys.exit("Mitsuba cannot make panoramas. Cycles, LuxCore and Voxeler can.")


def rgb(color):
    return {"type": "rgb", "value": list(color)}


def medium(scattered, lost):
    whole = [a + b for a, b in zip(scattered, lost)]
    return {"type": "homogeneous", "albedo": rgb(a / b if b > 0.0 else 0.0 for a, b in zip(scattered, whole)), "sigma_t": rgb(whole), "scale": 1.0}


def shape_of(part, mesh):
    color, alpha = part["color"], max(part["roughness"] ** 2, 1e-3)
    shape = {"type": "ply", "filename": mesh, "face_normals": True}
    matte = {"type": "twosided", "bsdf": {"type": "diffuse", "reflectance": rgb(color)}}
    kind = part["kind"]
    if kind == "matte":
        shape["bsdf"] = matte
    elif kind == "light":
        shape["bsdf"] = {"type": "diffuse", "reflectance": rgb([0.0] * 3)}
        shape["emitter"] = {"type": "area", "radiance": rgb(c * part["light"] for c in color)}
    elif kind == "plastic":
        shape["bsdf"] = {"type": "twosided", "bsdf": {"type": "roughplastic", "distribution": "ggx", "alpha": alpha, "int_ior": max(part["refraction"], 1.01), "diffuse_reflectance": rgb(color)}}
    elif kind == "metal":
        shape["bsdf"] = {"type": "twosided", "bsdf": {"type": "principled", "base_color": rgb(color), "metallic": part["metalness"], "roughness": part["roughness"], "specular": 0.0}}
    elif kind == "glass":
        surface = {"int_ior": max(part["refraction"], 1.01)}
        surface |= {"type": "dielectric"} if part["roughness"] < SMOOTH else {"type": "roughdielectric", "distribution": "ggx", "alpha": alpha}
        shape["bsdf"] = surface if part["clarity"] >= 1.0 else {"type": "blendbsdf", "weight": part["clarity"], "matte": matte, "clear": surface}
        shape["interior"] = medium([0.0] * 3, absorption(part))
    elif kind == "wax":
        kept = kept_per_turn(color)
        # Voxeler's coat shines more at grazing angles. This one always does as it does on average.
        shape["bsdf"] = {"type": "blendbsdf", "weight": WAX_SHINE, "inside": {"type": "null"}, "coat": {"type": "roughconductor", "material": "none", "distribution": "ggx", "alpha": alpha}}
        shape["interior"] = medium([k * part["extinction"] for k in kept], [(1.0 - k) * part["extinction"] for k in kept])
    return shape


def camera():
    T = mi.ScalarTransform4f
    eye, forward, up = VIEW["eye"], VIEW["forward"], VIEW["up"]
    height = math.sqrt(sum(c * c for c in up))
    turn = T().look_at(origin=eye, target=[e + f for e, f in zip(eye, forward)], up=up)
    sensor = {
        "near_clip": 0.01,
        "far_clip": 1e6,
        "film": {"type": "hdrfilm", "width": SCENE["width"], "height": SCENE["height"], "pixel_format": "rgba", "component_format": "float32", "rfilter": {"type": "box"}},
        "sampler": {"type": "independent"},
    }
    if VIEW["kind"] == "parallel":
        reach = height * SCENE["width"] / SCENE["height"]
        return sensor | {"type": "orthographic", "to_world": turn @ T().scale([reach, reach, 1.0])}
    sensor |= {"type": "perspective", "fov_axis": "y", "fov": math.degrees(2.0 * math.atan(height)), "to_world": turn}
    if VIEW["lens"] > 0.0:
        sensor |= {"type": "thinlens", "aperture_radius": VIEW["lens"], "focus_distance": VIEW["focus"]}
    return sensor


def sky():
    if "image" not in SCENE["sky"]:
        return {"type": "constant", "radiance": rgb(SCENE["sky"]["light"])}
    # Mitsuba's skies have Y up.
    upright = mi.ScalarTransform4f([[0, 0, 1, 0], [1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 0, 1]])
    return {"type": "envmap", "filename": place(SCENE["sky"]["image"]), "to_world": upright}


def sun():
    """A glowing disk far away, because Mitsuba's own suns are points."""
    T, toward, far = mi.ScalarTransform4f, SCENE["sun"]["toward"], 1000.0 * SCENE["size"]
    reach = far * math.tan(SCENE["sun"]["radius"])
    disk = math.pi * math.sin(SCENE["sun"]["radius"]) ** 2
    center = [c + t * far for c, t in zip(SCENE["center"], toward)]
    side = [0.0, 0.0, 1.0] if abs(toward[2]) < 0.9 else [1.0, 0.0, 0.0]
    return {
        "type": "disk",
        "id": "sun",
        "to_world": T().look_at(origin=center, target=SCENE["center"], up=side) @ T().scale([reach, reach, 1.0]),
        "bsdf": {"type": "diffuse", "reflectance": rgb([0.0] * 3)},
        "emitter": {"type": "area", "radiance": rgb(c / disk for c in SCENE["sun"]["light"])},
    }


class Seen(mi.SamplingIntegrator):
    """What the camera sees directly: never the sun's disk, and the sky and ground only when asked."""

    def __init__(self, props):
        super().__init__(props)
        self.inner = props["inner"]

    def sample(self, scene, sampler, ray, medium=None, active=True):
        hit = scene.ray_intersect_preliminary(ray, coherent=True, active=active)
        solid = hit.is_valid() & (hit.t < 500.0 * SCENE["size"])
        if "ground" in SCENE and not SCENE["ground"]["shown"]:
            solid &= hit.shape != mi.ShapePtr(next(s for s in scene.shapes() if s.id() == "ground"))
        color, _ = self.inner.sample(scene, sampler, ray, medium, active & solid)
        color = dr.minimum(dr.select(dr.isfinite(color), color, 0.0), LIMIT)
        behind = 0.0
        if SCENE["open_sky"]:
            miss = dr.zeros(mi.SurfaceInteraction3f)
            miss.wi = -ray.d
            miss.wavelengths = ray.wavelengths
            behind = scene.environment().eval(miss, active & ~solid)
        return dr.select(solid, color, behind), solid | SCENE["open_sky"]

    def aov_names(self, film):
        return []


mi.register_integrator("seen", lambda props: Seen(props))


def save(tensor, name):
    # Reading the tensor itself would fetch every number from the GPU on its own.
    bitmap = mi.Bitmap(tensor)
    pixels = bitmap.__array_interface__["data"]
    with open(place(name), "wb") as out:
        out.write(pixels if isinstance(pixels, bytes) else ctypes.string_at(pixels[0], bitmap.buffer_size()))


def main():
    say("doing", "Building the scene")
    kinds = {part["kind"] for part in SCENE["parts"]}
    depth = SCENE["bounces"] + 1 + (GLASS_BOUNCES if "glass" in kinds else 0) + (WAX_TURNS if "wax" in kinds else 0)
    scene = {
        "type": "scene",
        "integrator": {"type": "seen", "inner": {"type": "volpath", "max_depth": depth, "rr_depth": SCENE["bounces"]}},
        "sensor": camera(),
        "sky": sky(),
    }
    for i, (part, mesh) in enumerate(parts()):
        scene[f"part{i}"] = shape_of(part, mesh)
    if "sun" in SCENE:
        scene["sun"] = sun()
    if "ground" in SCENE:
        scene["ground"] = shape_of({"kind": "matte", "color": SCENE["ground"]["color"], "roughness": 1.0}, ground_ply())
    # Optimized, shapes merge into one and lose their names.
    scene = mi.load_dict(scene, optimize=False)
    count = SCENE["width"] * SCENE["height"]
    turns = max(min(TURNS, SCENE["samples"]), math.ceil(SCENE["samples"] * count / WAVE))
    each = math.ceil(SCENE["samples"] / turns)
    say("doing", "Preparing the renderer")
    total, squares = 0.0, 0.0
    for turn in range(turns):
        light = mi.render(scene, spp=each, seed=turn)
        total += light
        brightness = mi.luminance(mi.Color3f(*(light[:, :, c].array for c in range(3))))
        squares += brightness * brightness
        dr.eval(total, squares)
        dr.sync_thread()
        say("done", (turn + 1) / turns)
    mean = total / turns
    save(mean, "picture.raw")
    if SCENE["denoise"] and turns > 1:
        brightness = mi.luminance(mi.Color3f(*(mean[:, :, c].array for c in range(3))))
        save(mi.TensorXf(dr.maximum(squares / turns - brightness * brightness, 0.0) / (turns - 1), (SCENE["height"], SCENE["width"], 1)), "noise.raw")


main()
