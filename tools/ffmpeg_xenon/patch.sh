#!/bin/bash
# A copy of FFmpeg's source with the Xbox 360's H.264 routines in the place of its PowerPC ones: patch.sh <into>
set -e
s=$(cd "$(dirname "$0")" && pwd)
into=$1
rm -rf "$into"
mkdir -p "$into"
tar -xf /root/ffmpeg-dl/ffmpeg-8.1.3.tar.xz -C "$into" --strip-components=1
p="$into/libavcodec/ppc"
cp $s/h264_xenon.c $p/h264dsp.c
# their jobs are done in h264dsp.c now
for f in h264qpel.c h264chroma_init.c; do
	printf '// The Xbox 360 versions are in h264dsp.c.\ntypedef int ff_%s_empty;\n' "${f%.c}" > $p/$f
done
# no auto-vectorizing: the compiler would reach for the multiplies the console doesn't have
printf '\n$(SUBDIR)ppc/h264dsp.o: CFLAGS += -maltivec -fno-tree-vectorize\n' >> $p/Makefile
echo patched $into
