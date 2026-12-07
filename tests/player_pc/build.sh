#!/bin/bash
# The PC test of the player: FFmpeg for the PC with the parts the console's has, the test videos, and the harness in
# three builds: plain, with the address checker and with the thread checker.
set -e
s=/tmp/metrodash-work
b=/root/ffmpeg-pcplay
w=/root/playtest
mkdir -p $b $w/clips $w/include/xsdk
if [ ! -f $b/ffbuild/config.mak ]; then
	(cd $b && /root/ffmpeg-dl/src/configure --prefix=$w/ffmpeg --disable-asm --disable-programs --disable-doc \
		--disable-everything --disable-network --disable-autodetect --disable-avdevice --disable-avfilter --disable-swscale \
		--enable-swresample --enable-pthreads --enable-protocol=file \
		--enable-demuxer=matroska,mov,avi,mpegts,mpegps,flv,asf,ogg \
		--enable-decoder=h264,hevc,mpeg4,msmpeg4v3,mpeg2video,vp8,vp9,vc1,wmv3,mjpeg \
		--enable-decoder=aac,ac3,eac3,mp3,mp3float,mp2,dca,opus,vorbis,flac,truehd,pcm_s16le,wmav2 \
		--enable-parser=h264,hevc,mpeg4video,mpegvideo,vp8,vp9,vc1,aac,ac3,mpegaudio,dca,opus,vorbis,flac \
		> configure.log 2>&1) || { tail -20 $b/configure.log; exit 1; }
fi
[ -f $w/ffmpeg/lib/libavcodec.a ] || (cd $b && make -j2 > make.log 2>&1 && make install > install.log 2>&1) ||
	{ grep -m10 -i error $b/make.log; exit 1; }

p=$s/player
cp $s/dash/fsx.c $s/dash/fsx.h $p/player.c $p/player.h $p/subs.c $p/subs.h $p/pc/harness.c $w/
cp /root/xsdk/include/xsdk/audio.h /root/xsdk/include/xsdk/thread.h $p/pc/include/xsdk/kernel.h $w/include/xsdk/
cd $w
common="-std=gnu17 -g -Wall -Wextra -Werror -D_GNU_SOURCE -DFSX_POSIX -D_FILE_OFFSET_BITS=64 -Iinclude -I. -Iffmpeg/include"
libs="ffmpeg/lib/libavformat.a ffmpeg/lib/libavcodec.a ffmpeg/lib/libswresample.a ffmpeg/lib/libavutil.a -lm -lpthread"
for kind in plain address thread; do
	extra="-O2"
	[ $kind = address ] && extra="-O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined"
	[ $kind = thread ] && extra="-O1 -fsanitize=thread"
	gcc $common $extra -Dfsx_read=test_read -c player.c -o player.o
	gcc $common $extra -c fsx.c -o fsx.o
	gcc $common $extra -c harness.c -o harness.o
	gcc $common $extra -c subs.c -o subs.o
	gcc $extra player.o subs.o fsx.o harness.o $libs -o harness_$kind
done
echo "built"

c=$w/clips
flash="color=c=black:s=320x180:r=25:d=20,drawbox=x=0:y=0:w=320:h=180:color=white:t=fill:enable='lt(mod(t+0.001,1),0.02)'"
beep="aevalsrc='if(lt(mod(t,1),0.04),0.8*sin(2*PI*1000*t),0)':d=20"
f="ffmpeg -v error -nostdin -y"
x="-c:v libx264 -preset veryfast -pix_fmt yuv420p -bf 3 -g 50"
if [ ! -f $c/sync.mkv ]; then
	$f -f lavfi -i "$flash" -f lavfi -i "$beep:s=44100" -f lavfi -i "$beep:s=48000" -map 0 -map 1 -map 2 $x \
		-c:a:0 aac -ac:a:0 2 -c:a:1 ac3 -ac:a:1 6 -metadata:s:a:0 language=ukr -metadata:s:a:1 language=eng $c/sync.mkv
	$f -i $c/sync.mkv -map 0:v -c copy $c/silent.mkv
	# sound that starts 3 s in, and 14 s in; sound that stops half way; picture that stops half way
	$f -i $c/sync.mkv -itsoffset 3 -i $c/sync.mkv -map 0:v -map 1:a:1 -c copy -t 20 $c/late.mkv
	$f -i $c/sync.mkv -itsoffset 14 -i $c/sync.mkv -map 0:v -map 1:a:1 -c copy -t 20 $c/verylate.mkv
	$f -i $c/sync.mkv -t 8 -i $c/sync.mkv -map 0:v -map 1:a:1 -c copy $c/shortsound.mkv
	$f -t 8 -i $c/sync.mkv -i $c/sync.mkv -map 0:v -map 1:a:1 -c copy $c/shortpicture.mkv
	$f -f lavfi -i "$flash" -f lavfi -i "$beep:s=48000" $x -pix_fmt yuv420p10le -c:a ac3 -t 3 $c/tenbit.mkv
	$f -f lavfi -i "$beep:s=48000" -c:a ac3 -t 3 $c/soundonly.mkv
	$f -i $c/sync.mkv -map 0:v -map 0:a:0 -c copy $c/sync.mp4
	$f -i $c/sync.mkv -map 0:v -map 0:a:1 -c copy $c/sync.ts
	head -c 20000 /dev/urandom > $c/junk.mkv
fi
ls $c
