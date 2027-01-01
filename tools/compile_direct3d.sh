#!/bin/sh
# Compiles the shaders for Direct3D into shaders/generated/direct3d.hpp. Run it after a change to a shader, before compile_shaders.cmake.
# Needs Docker, mingw-w64, glslangValidator and spirv-cross.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
docker build -q --platform linux/amd64 -t voxeler-direct3d - < "$root/tools/direct3d.Dockerfile" > /dev/null
cmake -DHLSL="$work" -DOUTPUT="$work/shaders.hpp" -P "$root/tools/compile_shaders.cmake"
x86_64-w64-mingw32-g++ -std=c++20 -O2 -static -o "$work/compile.exe" "$root/tools/compile_direct3d.cpp"
docker run --rm --platform linux/amd64 -v "$work":/work voxeler-direct3d sh -euc '
  cd /work
  ls *.hlsl | sed "s/\.hlsl$//" | xargs -P 4 -I NAME sh -euc "
    case NAME in *_vert) profile=vs_5_0 ;; *) profile=ps_5_0 ;; esac
    wine compile.exe \$profile < NAME.hlsl > NAME.dxbc || { echo NAME does not compile >&2; exit 255; }"'
cmake -DFROM="$work" -DTO="$root/shaders/generated/direct3d.hpp" -P "$root/cmake/embed_direct3d.cmake"
