#!/bin/bash
# The episode's own opening, made whole again (its list of places written anew), played with skips, a change of sound
# track and subtitles.
s=/tmp/metrodash-work
w=/root/playtest
cd $w
ffmpeg -v error -nostdin -y -i $s/videotest/media/sample.mkv -map 0 -c copy -t 31 clips/episode.mkv 2>&1 | tail -3
python3 -I $s/player/pc/keys.py clips/episode.mkv
./harness_plain clips/episode.mkv --language eng --subs --seek 4 20 --seek 8 30 --seek 11 5 --audio 14 0 --seek 17 15 --limit 21 |
	grep -v -E '^(peaks|apart)'
echo "== at random, under the address checker"
ASAN_OPTIONS=detect_leaks=1 setarch -R ./harness_address clips/episode.mkv --language eng --chaos 11 18 | grep -E '^after|^state|^decoded|ERROR|SUMMARY'
echo "== the file as it was cut off, without its list of places"
./harness_plain $s/videotest/media/sample.mkv --language eng --seek 3 15 --seek 7 5 --seek 10 600 --seek 13 8 --limit 17 |
	grep -E '^asked|^state|^seeks|^decoded'
echo "== the episode's first subtitles"
ffmpeg -v error -nostdin -i clips/episode.mkv -map 0:s:0 -f srt - | head -12
