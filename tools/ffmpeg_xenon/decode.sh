#!/bin/bash
# Whole videos decoded on the emulator with the new routines, with FFmpeg's C, and on the PC: every picture's checksum
# the same.
s=/tmp/metrodash-work/videotest
cd /root/ffmpeg-ppc
failed=0
for clip in /root/videoclips/1_480p_h264.mkv /root/videoclips/3_720p_h264_12M.mkv /root/videoclips/4_1080p_h264_8M.mkv \
	/root/videoclips/5_1080p_h264_20M.mkv $s/media/sample.mkv; do
	frames=96
	case $clip in *1080p*) frames=48 ;; *sample*) frames=240 ;; esac
	for threads in 1 6; do
		args="-v error -nostdin -threads $threads -i $clip -map 0:v:0 -frames:v $frames -f framemd5 -"
		x=$(qemu-ppc -cpu 7447a ./ffmpeg_g $args 2>&1 | grep -v '^#')
		c=$([ $threads = 1 ] && XENON_OFF=1 qemu-ppc -cpu 7447a ./ffmpeg_g $args 2>&1 | grep -v '^#')
		# the PC's build has no pipe to write to
		/root/ffmpeg-native/ffmpeg_g ${args% -} -y /root/pc.md5
		pc=$(grep -v '^#' /root/pc.md5)
		result=ok
		[ "$x" = "$pc" ] || result="DIFFERENT from the PC"
		[ $threads != 1 ] || [ "$x" = "$c" ] || result="$result, DIFFERENT from FFmpeg's C"
		[ $(echo "$x" | wc -l) = $frames ] || result="$result, only $(echo "$x" | wc -l) pictures: $(echo "$x" | head -3)"
		[ "$result" = ok ] || failed=1
		echo "$(basename $clip), $frames pictures, $threads thread(s): $result"
	done
done
echo failed=$failed
