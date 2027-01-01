# Software that comes with Voxeler

Voxeler itself is under the GPL 3.0.

Voxeler starts the renderers below as separate programs. They are either inside the offline release or downloaded from
their makers when the user asks for one. They are unmodified, except that files they do not need to make a picture are left out.
Mitsuba, Dr.Jit and nanobind are only used on a Mac.

| Software | Version | Licence | Source |
|---|---|---|---|
| Cycles, as part of Blender (`bpy`) | 5.3.1 | GPL 3 or later | https://download.blender.org/source/blender-5.3.1.tar.xz |
| LuxCore (`pyluxcore`) | 2.11.2 | Apache 2.0 | https://github.com/LuxCoreRender/LuxCore |
| Mitsuba | 3.10.0 | BSD 3-Clause | https://github.com/mitsuba-renderer/mitsuba3 |
| Dr.Jit | 1.6.0 | BSD 3-Clause | https://github.com/mitsuba-renderer/drjit |
| nanobind | 1.0.0 | BSD 3-Clause | https://github.com/wjakob/nanobind |
| NumPy | 2.6.0 | BSD 3-Clause | https://github.com/numpy/numpy |
| Python | 3.13.18 | PSF 2.0 | https://www.python.org/downloads/source/ |

Blender's licence and those of the libraries inside it are in `blender/`. The others are in the
`renderers` folder: `python/lib/python3.13/LICENSE.txt` for Python (`python/LICENSE.txt` on Windows), `*.dist-info/licenses` for the rest. nanobind's is here.
The scripts Voxeler gives to the renderers are under the MIT licence.

Inside Voxeler itself: Dear ImGui (MIT), GLFW (zlib), stb (MIT or public domain). Their licences are here too.
In the versions for Windows and Linux also: minih264 (public domain, CC0).
In the version for Windows also: the runtime of mingw-w64 and its winpthreads (MIT, BSD and public domain). Their licences are here too.

Inside the plugin for Godot: godot-cpp (MIT). Its licence is here and beside the plugin.
