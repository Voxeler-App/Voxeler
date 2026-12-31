# Contributing

Bug reports are very welcome, most of all from Windows and Linux. Say what you did, what happened, your system and your graphics card.
For a larger change, open an issue first, so that we can agree on it before you spend time.

How to build: see the [front page](README.md#build-from-source). Contributions are under the GPL 3.0, like the rest.

## Where things are

`src/core` knows voxels, `src/gpu` knows Metal and Vulkan, `src/render` draws, `src/app` is the interface, `src/platform` the window, `src/mcp` the server
for assistants. A test makes sure that each only uses the layers below it. The whole design is in [`docs/SPEC.md`](docs/SPEC.md),
progress and known problems in [`docs/STATUS.md`](docs/STATUS.md).

## Tests

    ctest --test-dir build -j6
    tools/test_linux.sh <build dir> <image dir>    # Vulkan with validation layers, in Docker

`tests/ui/*.txt` replay mouse and keyboard input through the real interface, offscreen. Commands: `src/platform/headless/replay.cpp`.
Sanitizers: configure with `-DCMAKE_BUILD_TYPE=Debug -DVOXELER_SANITIZE=ON`.

## Shaders

After editing one: `cmake -P tools/compile_shaders.cmake`. It needs glslang and spirv-cross.

## Releases

A tag such as `v0.1.0` makes GitHub build all three systems and prepare a draft. By hand, all from a Mac with Docker and mingw-w64:

    cmake --build build --target release             # macOS
    tools/release_linux.sh <file.tar.gz>
    tools/release_windows.sh <build dir> <file.zip>
