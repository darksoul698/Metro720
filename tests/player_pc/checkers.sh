#!/bin/bash
# Both sets of cases under the address checker and the thread checker, and what they found.
p=/tmp/metrodash-work/player/pc
w=/root/playtest
for kind in address thread; do
	for set in run run2; do
		bash $p/$set.sh $kind > $w/$kind-$set.log 2>&1
		echo "== $kind $set: $(grep -c '^== ' $w/$kind-$set.log) cases, $(grep -c '^decoded' $w/$kind-$set.log) finished"
		grep -E 'WRONG|STUCK|MOVED|overwritten [1-9]' $w/$kind-$set.log | head -8
		if [ $kind = address ]; then
			grep -E -m20 'ERROR: |runtime error|SUMMARY|^!!' $w/$kind-$set.log
		else
			python3 -I $p/races.py $w/$kind-$set.log
			grep -E '^!!' $w/$kind-$set.log | grep -v 'exit 66' | head
		fi
	done
done
