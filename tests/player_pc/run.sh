#!/bin/bash
# Every case through one build of the harness: run.sh [plain|address|thread]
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
one $c/sync.mkv --language eng
one $c/sync.mkv --language ukr
one $c/sync.mkv --language eng --stereo
one $c/sync.mp4
one $c/sync.ts
one $c/silent.mkv
one $c/late.mkv
one $c/verylate.mkv
one $c/shortsound.mkv
one $c/shortpicture.mkv
one $c/sync.mkv --language eng --pause 4 3
one $c/sync.mkv --language eng --pause 0 2
one $c/silent.mkv --pause 4 3
one $c/sync.mkv --language eng --stall 5 3
one $c/sync.mkv --language eng --stall 1 12
one $c/sync.mkv --language eng --stall 1 8 --pause 4 3
one $c/sync.mkv --language eng --slow-store 55
one $c/sync.mkv --language eng --slow-read 40
one $c/sync.mkv --language eng --slots 6
one $c/sync.mkv --language eng --ahead 0.033
for at in 0 0.01 0.03 0.08 0.2 0.6 3; do one $c/sync.mkv --close $at; done
one $c/sync.mkv --pause 2 100 --close 4
one $c/tenbit.mkv
one $c/soundonly.mkv
one $c/junk.mkv
one $c/nothing-there.mkv
