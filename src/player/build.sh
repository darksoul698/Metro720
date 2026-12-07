#!/bin/bash
# Builds playtest.xex from the player and the FFmpeg libraries of videotest/build_ffmpeg.sh, with CMake as the
# dashboard is built.
set -e
s=/tmp/metrodash-work
w=/root/playtest-xex
mkdir -p $w/src
cp $s/player/main.c $s/player/player.c $s/player/player.h $s/player/subs.c $s/player/subs.h $s/player/screen.vert \
	$s/player/yuv.frag $s/player/CMakeLists.txt $s/dash/fsx.c $s/dash/fsx.h $w/src/
# a changed list of files needs CMake run again
cmp -s $s/player/CMakeLists.txt $w/CMakeLists.last || { rm -rf $w/build; cp $s/player/CMakeLists.txt $w/CMakeLists.last; }
[ -f $w/build/build.ninja ] || cmake -S $w/src -B $w/build -G Ninja -DCMAKE_TOOLCHAIN_FILE=/root/xsdk/cmake/xsdk.cmake > $w/cmake.log 2>&1 ||
	{ cat $w/cmake.log; exit 1; }
cmake --build $w/build > $w/build.log 2>&1 || { grep -m30 -E -A6 'error|FAILED' $w/build.log; exit 1; }
grep -v rldic $w/build.log | tail -8
ls -l $w/build/playtest.xex
cp $w/build/playtest.xex $s/player/
