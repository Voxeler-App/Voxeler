# SPDX-License-Identifier: MIT
# What the scripts for the other renderers share: reading the scene Voxeler left, and handing the picture back.
import json
import os
import struct
import sys

FOLDER = sys.argv[-1]
with open(os.path.join(FOLDER, "scene.json"), encoding="utf-8") as file:
    SCENE = json.load(file)

# The same as in Voxeler's own renderer, path_trace.frag.
BRIGHTEST = 24.0  # of light by way of other surfaces. More would leave lone bright dots.
SMOOTH = 0.03  # Below this roughness, surfaces are mirrors.
# Crossing glass and turning inside wax count as bounces, which Voxeler does not limit the same way.
GLASS_BOUNCES = 12
WAX_TURNS = 64


def say(kind, text):
    try:
        print(f"@{kind} {text}", flush=True)
    except BrokenPipeError:
        # Voxeler is gone. Blender would go on without it.
        os._exit(1)


def place(name):
    return os.path.join(FOLDER, name)


def write_ply(name, corners):
    """`corners`: the bytes of 4 corners of 3 floats for each face."""
    count = len(corners) // 48
    header = f"ply\nformat binary_little_endian 1.0\nelement vertex {count * 4}\nproperty float x\nproperty float y\nproperty float z\nelement face {count * 2}\nproperty list uchar int vertex_indices\nend_header\n"
    faces = bytearray(count * 26)
    for i in range(count):
        a = i * 4
        struct.pack_into("<BiiiBiii", faces, i * 26, 3, a, a + 1, a + 2, 3, a, a + 2, a + 3)
    with open(place(name), "wb") as out:
        out.write(header.encode())
        out.write(corners)
        out.write(faces)
    return place(name)


def parts():
    """Each part with the file of its faces."""
    with open(place("corners.raw"), "rb") as corners:
        for i, part in enumerate(SCENE["parts"]):
            yield part, write_ply(f"part{i}.ply", corners.read(part["faces"] * 48))


def ground_corners():
    x, y, _ = SCENE["center"]
    # Voxels stand on it, so it lies a little lower than their undersides.
    reach, z = 200.0 * SCENE["size"], SCENE["ground"]["height"] - 2e-3
    return [(x + a * reach, y + b * reach, z) for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1))]


def ground_ply():
    return write_ply("ground.ply", b"".join(struct.pack("<3f", *corner) for corner in ground_corners()))


def kept_per_turn(color):
    """How much light one turn inside wax must keep for the whole to show this color. Kulla and Conty, 2017."""
    from math import exp
    return [1.0 - exp(c * (-5.09406 + c * (2.61188 - c * 4.31805))) for c in color]


def absorption(part):
    return [(1.0 - c) * part["extinction"] for c in part["color"]]
