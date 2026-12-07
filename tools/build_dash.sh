#!/bin/bash
set -e
SRC=/tmp/metrodash-work/dash
mkdir -p /root/dash
cp $SRC/icons_data.c $SRC/icons_data.h $SRC/main.c $SRC/font.c $SRC/font.h $SRC/font.vert $SRC/font.frag $SRC/stb_truetype.h $SRC/ftp.c $SRC/ftp.h $SRC/sfx.c $SRC/sfx.h $SRC/xexpatch.h $SRC/stb_image.h $SRC/stb_impl.c $SRC/iso2god.c $SRC/iso2god.h $SRC/god_template.h $SRC/quad.vert $SRC/quad.frag $SRC/CMakeLists.txt /root/dash/
cp $SRC/zipiso.c $SRC/zipiso.h /root/dash/
cp $SRC/stub.c $SRC/stub_data.c $SRC/launch_request.h /root/dash/
cp $SRC/fsx.[ch] $SRC/torrent.[ch] $SRC/tweb.[ch] $SRC/fileops.[ch] $SRC/apps_ui.h $SRC/qr.[ch] /root/dash/
cp $SRC/video.c $SRC/video.h $SRC/video_ui.h $SRC/media_ui.h /root/dash/
cp $SRC/../player/player.c $SRC/../player/player.h $SRC/../player/subs.c $SRC/../player/subs.h $SRC/../player/screen.vert $SRC/../player/yuv.frag /root/dash/
mkdir -p /root/dash/zlib
cp $SRC/zlib/* /root/dash/zlib/
cd /root/dash
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=$HOME/xsdk/cmake/xsdk.cmake -DXSDK_TOOLCHAIN=$HOME/xsdk-gcc -DCMAKE_BUILD_TYPE=RelWithDebInfo > /tmp/cfg.log 2>&1 || { cat /tmp/cfg.log; exit 1; }
cmake --build build 2>&1
ls -l build/dash.xex
