# Contributing

Bug reports are very welcome, most of all from Windows and Linux. Say what you did, what happened, your system and your graphics card.
For a larger change, open an issue first, so that we can agree on it before you spend time.

How to build: see the [front page](README.md#build-from-source). Contributions are under the GPL 3.0, like the rest.

## Where things are

`src/format` knows scenes and `.vxlr` files, `src/core` what can be done with voxels, `src/gpu` Metal and Vulkan. `src/render` draws, `src/app` is the interface,
`src/platform` the window, `src/mcp` the server for assistants, `src/plugin` what plugins for game engines use. A test makes sure that each only uses the layers below it.

The web page has [a repository of its own](https://github.com/Voxeler-App/voxeler-app.github.io).

## Tests

    ctest --test-dir build -j6
    tools/test_linux.sh <build dir> <image dir>    # Vulkan with validation layers, in Docker

`tests/ui/*.txt` replay mouse and keyboard input through the real interface, offscreen. Commands: `src/platform/headless/replay.cpp`.
Sanitizers: configure with `-DCMAKE_BUILD_TYPE=Debug -DVOXELER_SANITIZE=ON`.

## Shaders

After editing one: `cmake -P tools/compile_shaders.cmake`. It needs glslang and spirv-cross.

## Icon

The logo is a scene, `packaging/icon/voxeler.vxlr`: open it in Voxeler. The other files in that folder are made from one picture of it,
for the Mac app, the Windows program, the window on Linux, and everything else. Up to 32 pixels, the cube fills more of the icon.

## Releases

GitHub builds and tests every change on all three systems, on Windows without the tests that draw. A tag such as `v0.1.0` also prepares a draft with the files, which is then published by hand.
The web page finds the newest release by itself, as long as its files keep their names. To make them by hand, all from a Mac with Docker and mingw-w64:

    cmake --build build --target release             # macOS
    tools/release_linux.sh <file.tar.gz>
    tools/release_windows.sh <build dir> <file.zip>
