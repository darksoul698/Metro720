#!/bin/bash
# FFmpeg's reading and decoding libraries for the console, built with xsdk's toolchain. No AltiVec: the 360's vector
# unit lacks instructions that both FFmpeg's PowerPC code and GCC's own vectorizing use.
set -e
x=/root/xsdk
t=/root/xsdk-gcc/bin/powerpc-xsdk-elf-
s=$(cd "$(dirname "$0")" && pwd)
src=/root/ffmpeg-src-xenon
b=/root/ffmpeg-build-xenon
# the source with the 360's H.264 routines
[ -d $src ] || bash $s/ffmpeg_xenon/patch.sh $src
cmp -s $s/ffmpeg_xenon/h264_xenon.c $src/libavcodec/ppc/h264dsp.c || cp $s/ffmpeg_xenon/h264_xenon.c $src/libavcodec/ppc/h264dsp.c
mkdir -p $b
cd $b
if [ ! -f ffbuild/config.mak ]; then
	$src/configure \
		--prefix=/root/ffmpeg-x360 \
		--enable-cross-compile --cross-prefix=$t --arch=powerpc --cpu=cell --target-os=none \
		--disable-altivec --disable-vsx --disable-power8 \
		--disable-everything --disable-programs --disable-doc --disable-network --disable-autodetect \
		--disable-avdevice --disable-avfilter --disable-swscale --enable-swresample \
		--disable-shared --enable-static --enable-pthreads \
		--enable-protocol=file \
		--enable-demuxer=matroska,mov,avi,mpegts,mpegps,flv,asf,ogg \
		--enable-decoder=h264,hevc,mpeg4,msmpeg4v3,mpeg2video,vp8,vp9,vc1,wmv3,mjpeg \
		--enable-decoder=aac,ac3,eac3,mp3,mp3float,mp2,dca,opus,vorbis,flac,truehd,pcm_s16le,wmav2 \
		--enable-parser=h264,hevc,mpeg4video,mpegvideo,vp8,vp9,vc1,aac,ac3,mpegaudio,dca,opus,vorbis,flac \
		--extra-cflags="-mcpu=cell -mno-altivec -fno-pic -O3 -I$x/include" \
		--extra-ldflags="-static -nostdlib -T $x/src/xsdk.ld" \
		--extra-libs="-Wl,--start-group $x/build/libxsdk.a -lc -lm -lgcc -Wl,--end-group" \
		> configure.log 2>&1 || { tail -30 configure.log; tail -60 ffbuild/config.log; exit 1; }
	grep -E 'threading|ARCH|AltiVec|big-endian|network|pthread' configure.log || true
fi
grep -E '^#define (HAVE_PTHREADS|HAVE_THREADS|HAVE_ALTIVEC|HAVE_BIGENDIAN|CONFIG_H264_DECODER|CONFIG_HEVC_DECODER) ' config.h config_components.h
make -j2 > make.log 2>&1 || { grep -E -m20 'error|Error' make.log; exit 1; }
grep -E 'ppc/h264dsp.*warning' make.log || true
make install > install.log 2>&1
ls -l /root/ffmpeg-x360/lib
echo "instructions the console lacks, in the 360 routines:"
${t}objdump -d libavcodec/ppc/h264dsp.o | grep -cwE 'vmladduhm|vmhaddshs|vmhraddshs|vmsum[a-z]+|vmule[a-z]+|vmulo[a-z]+|vsum[a-z0-9]+|mfvscr|mtvscr' || true
