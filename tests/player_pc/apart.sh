#!/bin/bash
# When picture and sound come apart after going places or changing the sound track.
cd /root/playtest
for run in 'num.mkv --language eng --numbered --seek 2 20 --seek 5 30 --seek 8 12 --seek 11 0 --limit 14' \
	'num.ts --language eng --numbered --seek 2 40 --seek 5 15 --seek 8 55 --limit 14' \
	'num.mkv --language eng --numbered --audio 4 0 --audio 7 1 --limit 10' \
	'num.mkv --language eng --numbered --seek 1 56 --seek 8 10 --limit 12'; do
	echo "== $run"
	./harness_plain clips/$run | grep -E '^apart|^asked|^sync'
done
