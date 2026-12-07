#!/bin/bash
# The Xbox 360 H.264 routines on a PowerPC emulator: each against FFmpeg's C, then whole videos with and without them.
set -e
s=/tmp/metrodash-work/videotest
src=/root/ffmpeg-src-test
b=/root/ffmpeg-ppc
if [ ! -f $b/ffbuild/config.mak ]; then
	bash $s/xenon/patch.sh $src
	mkdir -p $b
	cd $b
	$src/configure --enable-cross-compile --cross-prefix=powerpc-linux-gnu- --arch=powerpc --cpu=7400 --target-os=linux \
		--disable-altivec --disable-vsx --disable-power8 --disable-everything --disable-doc --disable-network --disable-autodetect \
		--disable-avdevice --disable-swscale --disable-swresample --enable-ffmpeg --enable-protocol=file,pipe \
		--enable-demuxer=matroska,mov,avi --enable-decoder=h264,huffyuv --enable-parser=h264 --enable-muxer=framemd5 \
		--enable-encoder=wrapped_avframe,rawvideo --enable-filter=null,format,scale \
		--extra-cflags="-mcpu=7400 -mno-altivec -DXENON_TEST" --extra-ldflags=-static > configure.log 2>&1 ||
		{ tail -30 configure.log; tail -30 ffbuild/config.log; exit 1; }
fi
cp $s/xenon/h264_xenon.c $src/libavcodec/ppc/h264dsp.c
cd $b
make -j2 > make.log 2>&1 || { grep -m30 -E 'error|h264dsp.*warning' make.log; exit 1; }
grep -E 'ppc/h264dsp.*warning' make.log | head || true
echo "== instructions the console lacks, in the new routines:"
powerpc-linux-gnu-objdump -d libavcodec/ppc/h264dsp.o | grep -cwE 'vmladduhm|vmhaddshs|vmhraddshs|vmsum[a-z]+|vmule[a-z]+|vmulo[a-z]+|vsum[a-z0-9]+' || true
powerpc-linux-gnu-gcc -O2 -mcpu=7400 -I$b -I$src $s/xenon/xtest.c libavcodec/libavcodec.a libavutil/libavutil.a -static -lm -lpthread -o xtest
qemu-ppc -cpu 7447a ./xtest
