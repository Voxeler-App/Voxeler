# Voxeler

Palette-based voxel editor with a GPU path tracer. Saves scenes as `.vxlr`, and imports and exports MagicaVoxel `.vox` files.
C++20, native Metal on Apple, native Vulkan on Windows and Linux, Dear ImGui.

In development, macOS first. There is no release yet. What works and what is missing: `docs/STATUS.md`.

## Build

Needs CMake 3.24+ and Ninja. Dependencies are fetched at pinned commits.

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build build
    open build/Voxeler.app      # macOS
    ./build/voxeler scene.vxlr  # Linux

Linux: needs a Vulkan driver, and `zenity` for file dialogs. Packages: `tools/linux.Dockerfile`.
Windows from macOS: `-DCMAKE_TOOLCHAIN_FILE=tools/mingw.cmake`.

After editing a shader: `cmake -P tools/compile_shaders.cmake` (needs glslang and spirv-cross).

## Controls

| Input | Action |
|---|---|
| Move the view | See Navigation below |
| Home, `.`, O | Frame all, frame the object, orthographic |
| 0 to 9 | Go to a stored view. Store them in the Render page |
| T, R, G, C | Add, erase, paint, script |
| V, B, L, F, H, P | Voxel, box, line, face, region, stamp |
| Click another object | Work on that one |
| Tab | Show only the current object |
| Q, or Move in the Objects panel | Drag objects around the scene, or drag around them to select several. Alt or Cmd/Ctrl + click picks inside a group, double-click goes back to the brush |
| Box: drag onto a wall or other voxels | Raises it to that height, up to the top of the wall. Pull a side with Face to go further |
| S, W, E, M | Select area, linked, by color; move |
| I, or Alt + click | Pick a color. With the Maya navigation only I, since Alt moves the view |
| [ and ] | Brush size |
| Arrows, Page Up, Page Down | Nudge voxels, or objects with Q, by 1. With Shift by 8 |
| Cmd/Ctrl + Z, C, X, V, A, D, I | Undo, copy, cut, paste, select all, deselect, invert the selection. With Q: D duplicates, G groups |
| Cmd/Ctrl + Shift + Z, or Y | Redo |
| Shift + H; Shift + X, Y, Z; Cmd/Ctrl + E | Hide or show the selected objects, turn them around an axis, merge them |
| Edit menu, Shortcuts | Change any of these keys, except arrows, digits, Delete, Escape and what goes with the mouse |
| Render page: left drag | Orbit, or turn and raise the sun while "Move sun" is on |
| Drag a panel's tab | Dock it at an edge, stack it on another panel, or let it float. View > Reset panels undoes it |
| View menu, Panels | Show or hide each panel |
| View menu, View cube | Show a cube in the corner. Clicking a side of it, such as the top or the front, looks from there |
| View menu, Interface size | Make everything smaller or larger |
| Palette: right-click a color | Blend, swap, replace, select |
| Escape | Cancel the current drag |
| Cmd/Ctrl + N, O, S, Shift + S | New, open, save, save as |

Files to drop on the window: `.vxlr` or `.vox` scene, `.qb`, `.xyz` or `.ply` points, `.png` (height map, picture or palette), `.obj` mesh,
`.gpl`, `.pal` or `.hex` palette, `.hdr` sky, `.vxscript` brush script.
Several at once are taken one after the other.

## Navigation

View > Navigation chooses how the view moves. On a Mac it starts as Trackpad, elsewhere as Mouse.

| | Orbit | Pan | Zoom | Two fingers on a trackpad |
|---|---|---|---|---|
| Mouse | Right | Middle | Wheel | Zoom |
| Trackpad | Right | Middle | Wheel | Orbit. Shift: pan. Cmd/Ctrl: zoom |
| Blender | Middle | Shift + middle | Wheel, Cmd/Ctrl + middle | Orbit. Shift: pan. Cmd/Ctrl: zoom |
| Fusion 360 | Shift + middle | Middle | Wheel | Pan. Shift: orbit. Cmd/Ctrl: zoom |
| Autodesk Maya | Alt + left | Alt + middle | Wheel, Alt + right | Zoom |

In all of them right drag orbits, Shift + right drag and Space + left drag pan, and pinching zooms. The view turns around and zooms toward
what is under the pointer. Two fingers are only told from a wheel on a Mac; elsewhere all scrolling counts as a wheel, except with Trackpad.

Fly: hold the right button and press W, A, S, D, with Q and E for down and up, and Shift for faster. On a French keyboard these are Z, Q, S, D, A and E.

## Stamps

2D: draw on the black and white grid in the Tools panel. White places the current color, on whichever side you click.
3D: voxels taken from the selection, the object or a file. "Fill with stamp" repeats either one inside any other brush.

## Scripts

One formula computes the palette index of each voxel. 0 removes it. Scripts work with every brush, on a selection,
on the whole object, or once per animation frame.

    # Rolling ground
    arg scale = 28 [4 .. 128]            # becomes a slider
    top = sz / 3 + noise(x / scale, y / scale) * 12
    z < top ? color : old

| | |
|---|---|
| Position and size | `x y z`, `sx sy sz` |
| Other values | `color` (brush), `old` (current voxel), `frame`, `pi` |
| Operators | `+ - * / %`, `< <= > >= == !=`, `&& \|\| !`, `a ? b : c` |
| Math | `abs floor ceil round fract sqrt sin cos tan exp log sign min max mod pow atan step clamp mix smooth length` |
| Texture | `noise` and `fbm` (-1 to 1), `cells` (distance to scattered points), `random` (0 to 1) |
| Neighbors | `voxel(x, y, z)` |

There are no loops, so every script ends. One that would take too long on a large object is refused: select a part of it.

## Pictures

On the Render page, choose what to make at the top: one image, a turntable, the animation, or a sprite sheet. Then quality, size and
save. The four looks set the light, "Move sun" lets you drag it in the view, and the folded sections below hold everything else.

"Preview" turns the view the way the turntable will be saved. It becomes an MP4 video (macOS only so far), a GIF, or numbered images. Keep a GIF small, as its file grows fast. An animation plays meanwhile, unless you switch that off.

## Materials and renderers

Six ready materials next to the palette: matte, plastic, metal, glass, wax, light. Each color has its own.

The live view is Voxeler's own path tracer. Final images can also come from Cycles, LuxCore or Mitsuba, chosen in the
Render page. They are downloaded when first wanted, straight from their makers, and can be removed there again.

| | Download | On disk | Needs |
|---|---|---|---|
| Cycles | 255 MB | 640 MB | macOS 13 |
| LuxCore | 84 MB | 110 MB | macOS 14 |
| Mitsuba | 60 MB | 180 MB | |
| Python, once for all | 34 MB | 110 MB | |

They go to `~/Library/Application Support/Voxeler/renderers`, for Apple silicon only so far. `packaging/renderers.txt` lists
every file with its checksum, and `tools/fetch_renderers.sh` downloads them. Voxeler runs them as separate programs, each driven
by one script in `src/render/scripts`. Licences: `packaging/licenses`.

## Files

Scenes are saved as `.vxlr`: small files that keep everything, with objects of any size in one piece. `docs/FORMAT.md` describes them.
A `.vox` file can be opened too, which imports it: saving asks for a `.vxlr` file, and the `.vox` file stays as it was. File > Export > VOX writes one for other programs.

Both name the sky image, but do not contain it. Keep the `.hdr` file with the scene when you move it or pass it on.

## Export for games

File > Export > For games. Shows the result before saving.

- Merges flat areas into as few triangles as it finds, then reduces to the chosen detail. The mesh stays closed.
- Up to 5 levels of detail, UVs, and one texture for all: color, roughness and metal, glow.
- `.glb` has everything in one file. OBJ comes with `.mtl` and `.png` files, without roughness and metal.
- One mesh or separate objects, where copies share a mesh. Pivot at the feet, center or scene origin. Meters, Y up.
- One frame or the whole animation, as an animation in the `.glb`. Objects move in steps, and voxels that change are meshes shown in turn, hidden by a scale of 0.
  Godot reports such a scale as an error while it imports the file, but shows it correctly.

Levels are nodes named `_LOD0`, `_LOD1` and so on. How they are grouped depends on the engine's importer.

## Godot

The plugin turns `.vxlr` files in a project into scenes, and does so again whenever a file changes. It needs Godot 4.7 or later, on macOS for now.

    cmake -S . -B build -DVOXELER_GODOT=ON
    cmake --build build --target voxeler_godot

Copy `build/godot/addons` into the project while its editor is open. If it was closed, open the project twice: the first start only finds the plugin.
Then put `.vxlr` files anywhere in the project and drag them into a scene.

- Each object is a `MeshInstance3D` with its name. Copies share a mesh. Groups are not kept.
- Levels of detail are in the mesh, and Godot switches between them by itself. One set of textures for the whole file.
- An `AnimationPlayer` holds the animation, called `animation`, when something moves or changes its voxels.
- The Import tab has the size of a voxel, pivot, detail, levels, pixels per voxel, one mesh or separate objects, and the speed of the animation (0 is that of the scene).
- Games do not need the plugin. Leave `addons/voxeler/*` out when exporting one, or Godot warns that the plugin has no version for games.

## Assistants

`voxeler_mcp` lets an AI assistant build and change scenes, over the Model Context Protocol. It needs no window, and works on files, not on
what is open in the app. The assistant starts it by itself. File > Connect an assistant asks for the folder it may use, and copies the command
for Claude Code or the settings for others. By hand, with one folder or more:

    claude mcp add -s user voxeler -- /path/to/build/voxeler_mcp ~/models

Other assistants take the same in their settings, with full paths:

    {"mcpServers": {"voxeler": {"command": "/path/to/build/voxeler_mcp", "args": ["/Users/me/models"]}}}

- It makes, opens and saves `.vxlr` scenes, imports and exports `.vox` files, edits voxels, objects, colors and materials, animates them with keys, runs scripts, undoes, sets the light, takes pictures and exports. Pictures can go to `.png` files.
- It films a scene from all around, as an `.mp4` (macOS only so far), a `.gif` or numbered `.png` files. That goes on in the background and can be stopped.
- It reads and writes only inside these folders. It replaces a file only when the scene came from it or was saved to it, or when the call says `overwrite`.
- It opens no port and never goes online. What the assistant reads, pictures included, goes wherever that assistant sends it.
- Scenes are gone when it stops, except what was saved.

## Tests

    ctest --test-dir build -j6
    tools/test_linux.sh <build dir> <image dir>    # Vulkan with validation layers, in Docker

`tests/ui/*.txt` replay mouse and keyboard input through the real UI, offscreen. Commands: `src/platform/headless/replay.cpp`.
Sanitizers: configure with `-DCMAKE_BUILD_TYPE=Debug -DVOXELER_SANITIZE=ON`.

Design and features: `docs/SPEC.md`. Progress, open work and known problems: `docs/STATUS.md`.
