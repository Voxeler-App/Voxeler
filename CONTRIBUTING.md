# Contributing

Bug reports are very welcome, most of all from Windows and Linux. Say what you did, what happened, your system and your graphics card.
For a larger change, open an issue first, so that we can agree on it before you spend time.

How to build: see the [front page](README.md#build-from-source). Contributions are under the GPL 3.0, like the rest.

## Where things are

`src/format` knows scenes and `.vxlr` files, `src/core` what can be done with voxels, `src/gpu` Metal, Vulkan and Direct3D 11. `src/render` draws, `src/app` is the interface,
`src/platform` the window, `src/mcp` the server for assistants, `src/plugin` what plugins for game engines use. A test makes sure that each only uses the layers below it.

The web page has [a repository of its own](https://github.com/Voxeler-App/voxeler-app.github.io).

## Tests

    ctest --test-dir build -j6
    tools/test_linux.sh <build dir> <image dir>    # Vulkan with validation layers, in Docker

`tests/ui/*.txt` replay mouse and keyboard input through the real interface, offscreen. Commands: `src/platform/headless/replay.cpp`.
After a change to the other renderers, this also downloads them on GitHub's Linux and Windows, and compares a picture of each with one from a Mac:

    gh workflow run build.yml --ref <branch> -f renderers=true

Sanitizers: configure with `-DCMAKE_BUILD_TYPE=Debug -DVOXELER_SANITIZE=ON`.

## Shaders

After editing one, both of these. They need glslang and spirv-cross, and the first also Docker and mingw-w64, as it runs Microsoft's compiler in Wine:

    tools/compile_direct3d.sh
    cmake -P tools/compile_shaders.cmake

Direct3D cannot write to a component of a vector that is only known while running, so `v[i] = x` does not compile with an `i` like that.

## Icon

The logo is a scene, `packaging/icon/voxeler.vxlr`: open it in Voxeler. The other files in that folder are made from one picture of it,
for the Mac app, the Windows program, the window on Linux, and everything else. Up to 32 pixels, the cube fills more of the icon.

The window of the macOS disk image is in `packaging/disk`: the folder and the arrow are scenes too, and `DS_Store` has the places of the icons, written by `tools/disk_layout.py`.

## Releases

GitHub builds and tests every change on all three systems, on Windows without the tests that draw. For a release:

1. Set the version in `CMakeLists.txt`, push it to `main`, and wait until the build passes.
2. Push a tag with that version. GitHub then prepares a draft with the files for all systems and their checksums, which only maintainers see:

       git tag v0.1.1 && git push origin v0.1.1

3. Replace the disk image in the draft, as the one from GitHub is not signed: the certificate for macOS stays on the maintainer's Mac. `security find-identity -v -p codesigning` shows its SHA-1.

       VOXELER_CERTIFICATE=<SHA-1> cmake --build build --target release
       gh release download v0.1.1 --dir draft
       cp build/release/Voxeler.dmg draft/Voxeler-macos-arm64.dmg
       (cd draft && shasum -a 256 Voxeler-* > SHA256SUMS.txt && gh release upload v0.1.1 Voxeler-macos-arm64.dmg SHA256SUMS.txt --clobber)

4. Publish the draft on GitHub. The web page finds the newest release by itself, as long as its files keep their names.
5. For the Microsoft Store, download the artifact `store` from the build of the tag, and upload its `Voxeler-store.msix` in Partner Center. Microsoft signs it, and updates it for those who have it.

| | Signed by | By hand |
|---|---|---|
| macOS | the maintainer, and notarized by Apple | replaced in the draft |
| Windows, installer and `.zip` | nobody yet | |
| Microsoft Store | Microsoft | uploaded in Partner Center |
| Linux | nobody | |

The files can also be made without GitHub, from a Mac with Docker, mingw-w64 and makensis:

    tools/release_linux.sh <file.tar.gz>
    tools/release_windows.sh <build dir> <setup.exe> <file.zip>

Only the package for the Store needs Windows. `tools/windows_package.sh` makes it, and says how to try it there.
