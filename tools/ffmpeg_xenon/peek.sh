#!/bin/bash
cd /root/ffmpeg-ppc
a="-v error -nostdin -threads 1 -i /root/videoclips/1_480p_h264.mkv -map 0:v:0 -frames:v 3 -f framemd5 -"
echo "--- emulator"
qemu-ppc -cpu 7447a ./ffmpeg_g $a 2>&1 | tail -6
echo "--- PC"
/root/ffmpeg-native/ffmpeg_g $a 2>&1 | tail -6
