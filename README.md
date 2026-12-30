# Voxeler

Palette-based voxel editor with a GPU path tracer. Reads and writes MagicaVoxel `.vox` files.
C++20, native Metal on Apple, native Vulkan on Windows and Linux, Dear ImGui.

## Build

Needs CMake 3.24+ and Ninja. Dependencies are fetched at pinned commits.

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build build
    open build/Voxeler.app      # macOS
    ./build/voxeler scene.vox   # Linux

Linux: needs a Vulkan driver, and `zenity` for file dialogs. Packages: `tools/linux.Dockerfile`.
Windows from macOS: `-DCMAKE_TOOLCHAIN_FILE=tools/mingw.cmake`.

After editing a shader: `cmake -P tools/compile_shaders.cmake` (needs glslang and spirv-cross).

## Controls

| Input | Action |
|---|---|
| Right drag, middle drag, wheel | Orbit, pan, zoom. Shift + right drag or Space + left drag also pan |
| Tab, Home, O | Sculpt/Stage, frame all, orthographic |
| T, R, G | Add, erase, paint |
| V, B, L, F, H | Voxel, box, line, face, region |
| S, W, E, M | Select area, connected, by color; move |
| I, or Alt + click | Pick a color |
| [ and ] | Brush size |
| Arrows, Page Up, Page Down | Nudge by 1, with Shift by 8 |
| Cmd/Ctrl + Z, C, X, V, A, D | Undo, copy, cut, paste, select all, deselect (Stage: D duplicates, G groups) |
| Stage: click, Alt + click, double-click | Select group, select one model, sculpt it |
| Escape | Cancel the current drag |

Drop a `.vox` file to open it, or a `.hdr` image to use it as the sky.

## Tests

    ctest --test-dir build -j6
    tools/test_linux.sh <build dir> <image dir>    # Vulkan with validation layers, in Docker

`tests/ui/*.txt` replay mouse and keyboard input through the real UI, offscreen.
Sanitizers: configure with `-DCMAKE_BUILD_TYPE=Debug -DVOXELER_SANITIZE=ON`.

Design and feature list: `docs/SPEC.md`.
