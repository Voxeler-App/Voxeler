<p align="center">
  <a href="https://voxeler-app.github.io/"><img src="docs/media/title.webp" alt="VOXELER, written with voxels of plastic, light, glass and wax" width="100%"></a>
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

Voxeler is a free app for making voxel art. You stack cubes, give them color, press Render,
and something that looked like a toy a minute ago suddenly has sunlight on it.

<p align="center">
  <img src="docs/media/astra.webp" alt="A glowing jellyfish of voxels, turning while its tentacles move" width="480">
  <br><sub>This is Astra. She is made of cubes, and she has never been told. <a href="https://voxeler-app.github.io/">Watch her in full size</a>.</sub>
</p>

## What you can do with it

### Build the castle you drew when you were eight

Pull up a wall. Carve a gate. Dig a moat, because of course there is a moat. Finish one tower, make three copies,
then give one of them a blue roof and watch all four change their hats together.

![The Sculpt page, with a castle of blue-roofed towers, red flags and a moat](docs/media/app-sculpt.webp)

### Steal a cow

Any cube can be a lamp. Here a flying saucer lights up the whole meadow: green spills over the grass, glints on the hull,
and catches one very surprised cow on her way up. Switch off the sun and see what your own lights do.

![The Render page at night, with a flying saucer whose green beam lifts a cow from a meadow](docs/media/app-render-night.webp)

### Change the light, change the story

The same pumpkin, twice. On the left, it is a nice vegetable. On the right, it knows your name. Nothing was rebuilt in between, only the
light went out. Drag the sun lower, try dusk, try midnight, and stop when it gives you goosebumps.

![The same carved pumpkin in a bright studio, and glowing from the inside at night](docs/media/pumpkin.webp)

### Fill a shelf with little worlds

A slice of cake. A volcano with a temper. An owl that judges you. A whole galaxy, small enough to hold.
These were built by an AI assistant that Voxeler lets in as a helper. Yours can build beside you too, or you can keep the cubes all to yourself.

![Eighteen models: castle, flying saucer, floating island, volcano, jellyfish, mushroom house, potions, steam train, owl, fireworks, cake, pumpkin, windmill, city, wave, stained glass, penguins, galaxy](docs/media/gallery.webp)

### And for those who read the back of the box

- **Sculpt:** brushes, boxes, lines, stamps, mirrors, selections, and one-line scripts that grow landscapes. Objects up to 16,384 voxels long
- **Light:** a path tracer on your graphics card, six materials (matte, plastic, metal, glass, wax, light), four ready looks, fog, bloom and depth of field. A Full HD image takes about three seconds on an M1
- **Animate:** keys for objects and for voxels. Turntables as MP4, GIF or images, and sprite sheets
- **Export:** `.glb` with textures, levels of detail and animation, OBJ, `.vox`, and a plugin for Godot
- **Import:** `.vox`, Qubicle, OBJ meshes, point clouds, pictures and height maps
- **Assistants:** an MCP server that only sees the folders you choose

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
