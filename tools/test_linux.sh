#!/bin/sh
# Builds and tests in a container with a software Vulkan driver. Usage: test_linux.sh <build dir> <image output dir>
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
docker build -q -t voxeler-linux - < "$root/tools/linux.Dockerfile" > /dev/null
docker run --rm -v "$root":/src:ro -v "$1":/build -v "$2":/out voxeler-linux sh -c '
  cmake -S /src -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_COMPILE_WARNING_AS_ERROR=ON > /build/configure.log 2>&1 || { tail -20 /build/configure.log; exit 1; }
  cmake --build /build -j4 > /build/build.log 2>&1 || { grep -E "error|FAILED" /build/build.log | head -30; exit 1; }
  export VK_LOADER_LAYERS_ENABLE="*validation*"
  cd /build
  ./render_tests --dump /out > /build/dump.log 2>&1 & dump=$!
  ctest -j3 --output-on-failure > /build/test.log 2>&1 || failed=1
  wait $dump || failed=1
  tail -40 /build/test.log
  cat /build/dump.log /build/Testing/Temporary/LastTest.log | grep "VUID" > /build/validation.log && failed=1
  echo "validation messages: $(wc -l < /build/validation.log)"
  cut -c1-400 /build/validation.log | sort | uniq -c | head -10
  exit ${failed:-0}'
