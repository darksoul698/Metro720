#!/bin/bash
# Does xtest notice small mistakes? Each is put in on its own, then the good file is put back.
s=/tmp/metrodash-work/videotest
src=/root/ffmpeg-src-test
b=/root/ffmpeg-ppc
run() {
	sed "$1" $s/xenon/h264_xenon.c > $src/libavcodec/ppc/h264dsp.c
	if cmp -s $s/xenon/h264_xenon.c $src/libavcodec/ppc/h264dsp.c; then echo "NOT APPLIED: $1"; return; fi
	(cd $b && make -j2 libavcodec/libavcodec.a > make.log 2>&1 && powerpc-linux-gnu-gcc -O2 -mcpu=7400 -I$b -I$src $s/xenon/xtest.c \
		libavcodec/libavcodec.a libavutil/libavutil.a -static -lm -lpthread -o xtest) || { echo "did not build: $1"; return; }
	out=$(cd $b && qemu-ppc -cpu 7447a ./xtest)
	echo "$2: $(echo "$out" | grep -c FAILED) reported; $(echo "$out" | tail -1)"
}
run 's/splat_byte((alpha >> 2) + 2)/splat_byte((alpha >> 2) + 3)/' "intra limit off by one"
run 's/const vec_s32 half = vec_sl(vec_splat_s32(1), vec_splat_u32(9));/const vec_s32 half = vec_sl(vec_splat_s32(1), vec_splat_u32(8));/' "middle position rounding"
run 's/return vec_add(eight, times(vec_sub(high_half(load_u(src + 1)), a), b0, b1, b2));/return vec_add(eight, times(vec_sub(high_half(load_u(src + 1)), a), b0, b1, b1));/' "chroma weight bit"
run 's/delta = vec_sra(vec_add(delta, vec_splat_s16(4)), vec_splat_u16(3));/delta = vec_sra(vec_add(delta, vec_splat_s16(3)), vec_splat_u16(3));/' "chroma edge rounding"
cp $s/xenon/h264_xenon.c $src/libavcodec/ppc/h264dsp.c
cd $b && make -j2 > make.log 2>&1 && echo restored
