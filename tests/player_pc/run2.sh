#!/bin/bash
# Places, tracks and subtitles, through one build of the harness: run2.sh [plain|address|thread]
w=/root/playtest
c=$w/clips
h=$w/harness_${1:-plain}
cd $w
export ASAN_OPTIONS=detect_leaks=1 TSAN_OPTIONS="halt_on_error=0 second_deadlock_stack=1"
one() {
	echo "== $*"
	timeout 90 setarch -R $h "$@" 2>&1
	local r=$?
	[ $r = 0 ] || echo "!! exit $r"
}
# forward, back, to the start, past the end
one $c/num.mkv --language eng --numbered --subs --seek 2 20 --seek 5 30 --seek 8 12 --seek 11 0 --limit 14
one $c/numlong.mkv --language eng --numbered --subs --seek 2 20 --seek 5 33 --seek 8 23 --seek 11 25 --limit 14
one $c/num.mp4 --language eng --numbered --subs --seek 2 40 --seek 5 15 --limit 8
one $c/num.ts --language eng --numbered --seek 2 40 --seek 5 15 --seek 8 55 --limit 14
one $c/nums.mkv --numbered --seek 2 40 --seek 5 15 --limit 8
# paused: going somewhere stays paused, and plays from there
one $c/num.mkv --language eng --numbered --subs --pause 2 5 --seek 3 40 --seek 4.5 25 --limit 11
# to near the end, and after the end back again
one $c/num.mkv --language eng --numbered --seek 1 56 --seek 8 10 --limit 12
one $c/num.mkv --language eng --seek 1 500
# the sound track changed, the place kept
one $c/num.mkv --language eng --numbered --subs --audio 4 0 --audio 7 1 --limit 10
one $c/num.mkv --language ukr --numbered --pause 2 4 --audio 3 1 --limit 9
# subtitle tracks: inside, styled, off, and files beside in four encodings
one $c/num.mkv --language eng --subs --limit 4
one $c/num.mkv --language rus --subs --limit 4
one $c/num.mkv --language eng --subs --sub 1 -1 --sub 2 1 --limit 5
one $c/ext.mkv --language eng --subs --limit 4
for track in 1 2 3; do one $c/ext.mkv --language eng --subs --sub 0.5 $track --limit 4; done
one $c/num.mkv --language eng --numbered --subs --ahead 0.033 --seek 2 20 --limit 5
# slow reading while going places
one $c/num.mkv --language eng --numbered --slow-read 60 --seek 1 40 --seek 3 10 --limit 7
# at random
for seed in 1 2 3 4; do one $c/num.mkv --language eng --numbered --chaos $seed 20; done
for seed in 5 6; do one $c/numlong.mkv --language eng --numbered --chaos $seed 15; done
one $c/num.mp4 --numbered --chaos 7 12
one $c/num.ts --numbered --chaos 8 12
one $c/nums.mkv --numbered --chaos 9 12
one $c/num.mkv --numbered --chaos 10 12 --slow-store 30
for at in 1.001 1.01 1.05 1.2; do one $c/num.mkv --seek 1 30 --close $at; done
