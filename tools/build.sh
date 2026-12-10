#!/bin/bash
set -e
set -o pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(dirname "$HERE")
XSDK=${XSDK:-/workspaces/xsdk}
TOOLCHAIN=${TOOLCHAIN:-/workspaces/xsdk-gcc}
TOOLCHAIN=${TOOLCHAIN%/bin/powerpc-xsdk-elf-}
WORK=${WORK:-/workspaces/metro720-build}
mkdir -p "$WORK/zlib" "$ROOT/build"

if ! grep -q lut_filled "$XSDK/src/display.c"; then
        git -C "$XSDK" apply --whitespace=nowarn "$ROOT/src/plugins/xsdk-changes/display-lut.patch"
fi
if ! grep -q xsdk_gpu_guide_words "$XSDK/src/gpu.c"; then
        git -C "$XSDK" apply --whitespace=nowarn "$ROOT/src/plugins/xsdk-changes/gpu-guide-words.patch"
fi
if ! grep -q WIDTH_1080P "$XSDK/src/display.c"; then
        git -C "$XSDK" apply --whitespace=nowarn "$ROOT/src/plugins/xsdk-changes/display-1080p.patch"
fi
if [ ! -f "$XSDK/build/libxsdk.a" ] || [ ! -f "$XSDK/build/host/libxsc.so" ]; then
        make -C "$XSDK" -j"$(nproc)" TOOLCHAIN="$TOOLCHAIN/bin/powerpc-xsdk-elf-" build/libxsdk.a build/host/libxsc.so
fi

cp "$ROOT"/src/dash/*.c "$ROOT"/src/dash/*.h "$ROOT"/src/dash/*.vert "$ROOT"/src/dash/*.frag "$ROOT"/src/dash/CMakeLists.txt "$WORK"/
cp "$ROOT"/src/dash/zlib/* "$WORK"/zlib/
cd "$WORK"
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE="$XSDK/cmake/xsdk.cmake" -DXSDK_TOOLCHAIN="$TOOLCHAIN" \
        -DCMAKE_BUILD_TYPE=RelWithDebInfo > cmake.log 2>&1 || { cat cmake.log; exit 1; }
cmake --build build 2>&1 | { grep -v rldic || true; } | tail -25
cp build/dash.xex "$ROOT/build/Metrodash.xex"
cp build/updater.xex "$ROOT/build/updater.xex"
cp -r "$ROOT"/assets/fonts "$ROOT"/assets/sounds "$ROOT"/assets/names.txt "$ROOT/build/"
ls -lh "$ROOT/build/"*.xex
