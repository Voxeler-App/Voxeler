<p align="center">
  <a href="https://voxeler-app.github.io/Voxeler/"><img src="site/media/title.webp" alt="VOXELER, written with voxels of plastic, light, glass and wax" width="100%"></a>
</p>

<h3 align="center">Build small worlds, one cube at a time. Then light them for real.</h3>

<p align="center">
  <a href="https://github.com/voxeler-app/Voxeler/releases/latest"><img src="https://img.shields.io/github/v/release/voxeler-app/Voxeler?label=release&color=ff9a2e" alt="Latest release"></a>
  <a href="https://github.com/voxeler-app/Voxeler/releases"><img src="https://img.shields.io/github/downloads/voxeler-app/Voxeler/total?label=downloads&color=35d6ff" alt="Downloads"></a>
  <a href="https://github.com/voxeler-app/Voxeler/actions/workflows/build.yml"><img src="https://github.com/voxeler-app/Voxeler/actions/workflows/build.yml/badge.svg?branch=main" alt="Build"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-8f62ff" alt="License: GPL 3.0"></a>
  <a href="https://github.com/sponsors/Voxeler-App"><img src="https://img.shields.io/badge/donate-GitHub_Sponsors-ff5fa2?logo=githubsponsors&logoColor=white" alt="Donate on GitHub Sponsors"></a>
</p>

<p align="center">
  <a href="https://github.com/voxeler-app/Voxeler/releases/latest/download/Voxeler-macos-arm64.dmg"><img src="https://img.shields.io/badge/macOS-Apple_silicon-ff4438?style=for-the-badge&logo=apple&logoColor=white" alt="Download for macOS"></a>
  <a href="https://github.com/voxeler-app/Voxeler/releases/latest/download/Voxeler-windows-x64.zip"><img src="https://img.shields.io/badge/Windows-64_bit-2f8fff?style=for-the-badge" alt="Download for Windows"></a>
  <a href="https://github.com/voxeler-app/Voxeler/releases/latest/download/Voxeler-linux-x64.tar.gz"><img src="https://img.shields.io/badge/Linux-64_bit-2fae6b?style=for-the-badge&logo=linux&logoColor=white" alt="Download for Linux"></a>
</p>

Voxeler is a free voxel editor with a path tracer inside. You stack cubes, paint them, turn some into glass, gold or neon,
press Render, and watch the light bounce around in what you just made.

<p align="center">
  <img src="site/media/astra.webp" alt="A glowing jellyfish of voxels, turning while its tentacles move" width="480">
  <br><sub>An animated turntable, straight out of Voxeler. <a href="https://voxeler-app.github.io/Voxeler/">See it in full on the website</a>.</sub>
</p>

## What you can do with it

**Sculpt.** Brushes, boxes, lines, stamps, mirrors, and one-line scripts that grow whole landscapes. Objects can be up to 16,384 voxels long.

![The Sculpt page, with a castle made of towers and walls](site/media/app-sculpt.webp)

**Light.** Six materials, four ready looks, and a sun you drag around. The picture sharpens while you watch. A Full HD image takes about three seconds on an M1.

![The Render page at night, with a flying saucer that lights the meadow below it](site/media/app-render-night.webp)

**Animate.** Move objects, change voxels from frame to frame, and save turntables as video or GIF, or sprite sheets for your game.

**Take it with you.** Export meshes with textures, levels of detail and animation as `.glb` or OBJ, open and write `.vox` files, or drop scenes straight into Godot.

**Invite a robot.** Voxeler comes with an MCP server, so an AI assistant can build next to you. Everything below was made and photographed that way:

![Eighteen models: castle, flying saucer, floating island, volcano, jellyfish, mushroom house, potions, steam train, owl, fireworks, cake, pumpkin, windmill, city, wave, stained glass, penguins, galaxy](site/media/gallery.webp)

## Download

| | | Needs |
|---|---|---|
| **macOS** | [Voxeler-macos-arm64.dmg](https://github.com/voxeler-app/Voxeler/releases/latest/download/Voxeler-macos-arm64.dmg) | macOS 12, a Mac with Apple silicon |
| **Windows** | [Voxeler-windows-x64.zip](https://github.com/voxeler-app/Voxeler/releases/latest/download/Voxeler-windows-x64.zip) | Windows 10, a graphics driver with Vulkan |
| **Linux** | [Voxeler-linux-x64.tar.gz](https://github.com/voxeler-app/Voxeler/releases/latest/download/Voxeler-linux-x64.tar.gz) | A system from 2023 or later, a graphics driver with Vulkan, `zenity` for file dialogs |

**The first start.** Voxeler is not signed with a paid certificate yet, so your system will ask about it once.
On a Mac, try to open it, then go to System Settings > Privacy & Security and choose Open Anyway. On Windows, choose More info > Run anyway.

**How ready is it?** It is young. macOS is where it grew up and where it is tested most. Windows and Linux are brand new:
if something breaks there, [tell us](https://github.com/voxeler-app/Voxeler/issues). The extra renderers (Cycles, LuxCore, Mitsuba) are for Macs only so far.

## Build from source

You need Git, CMake 3.24 or later, Ninja and a C++20 compiler. Everything else is fetched for you, at fixed versions.

**1. Get the tools**

<details open>
<summary>macOS</summary>

```sh
xcode-select --install
brew install cmake ninja
```
</details>

<details>
<summary>Windows</summary>

Install [MSYS2](https://www.msys2.org), open its **UCRT64** terminal, and use that for all steps:

```sh
pacman -S git mingw-w64-ucrt-x86_64-{gcc,cmake,ninja}
```
</details>

<details>
<summary>Linux (Debian 12, Ubuntu 24.04 or later)</summary>

```sh
sudo apt install git cmake ninja-build g++ pkg-config libwayland-dev libwayland-bin libxkbcommon-dev xorg-dev zenity
```
</details>

**2. Build**

```sh
git clone https://github.com/voxeler-app/Voxeler.git
cd Voxeler
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

On Windows, add `-DCMAKE_EXE_LINKER_FLAGS=-static` to the third line, so that the program also starts outside of MSYS2.

**3. Play**

```sh
open build/Voxeler.app     # macOS
./build/voxeler            # Linux and Windows
```

## Find out more

- [Guide](docs/GUIDE.md): every tool, key, script function and export setting
- [Contributing](CONTRIBUTING.md): tests, shaders, and how the code is laid out
- [File format](docs/FORMAT.md) of `.vxlr` scenes, with a small library that other programs can use
- [Status](docs/STATUS.md): what works, what does not, what comes next

## Say thanks

Voxeler is free, without accounts, ads or tracking. If it made you smile, you can [buy its maker some time](https://github.com/sponsors/Voxeler-App),
star the repository, or show what you built. All three help.

## License

[GPL 3.0](LICENSE). What you make with Voxeler is yours. The software that comes along is listed in [`packaging/licenses`](packaging/licenses/README.md).
