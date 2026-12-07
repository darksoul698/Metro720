w=/tmp/metrodash-work
cp $w/dash/fileops.[ch] $w/dash/tweb.[ch] $w/dash/torrent.[ch] $w/dash/fsx.[ch] $w/torrenttest/ops.c /root/ttest/
cd /root/ttest || exit 1
F="-O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined -DFSX_POSIX"
gcc $F fileops.c tweb.c torrent.c fsx.c ops.c -o ops -lpthread || exit 1
fails=0
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; fails=$((fails+1)); fi; }
rm -rf fo; mkdir -p "fo/src/folder/sub dir" fo/dst
head -c 3000000 /dev/urandom > "fo/src/folder/sub dir/big.bin"; echo hi > fo/src/folder/a.txt; : > fo/src/folder/empty; echo one > fo/src/one.txt
./ops copy fo/dst fo/src/folder fo/src/one.txt
check "copy" "diff -r fo/src/folder fo/dst/folder && cmp -s fo/src/one.txt fo/dst/one.txt"
./ops copy fo/dst fo/src/one.txt fo/src/folder
check "copy again gets new names" "[ -f 'fo/dst/one (2).txt' ] && [ -d 'fo/dst/folder (2)' ] && diff -r fo/src/folder 'fo/dst/folder (2)'"
./ops copy "fo/src/folder/sub dir" fo/src/folder
check "a folder into itself is refused" "[ $? = 0 ] && [ ! -e 'fo/src/folder/sub dir/folder' ]"
mkdir fo/moved; cp -r fo/src/folder fo/expect
./ops move fo/moved fo/src/folder
check "move" "[ ! -e fo/src/folder ] && diff -r fo/expect fo/moved/folder"
./ops move fo/moved fo/moved/folder
check "move to where it is does nothing" "diff -r fo/expect fo/moved/folder && [ ! -e 'fo/moved/folder (2)' ]"
./ops delete . fo/moved/folder "fo/dst/one (2).txt"
check "delete" "[ ! -e fo/moved/folder ] && [ ! -e 'fo/dst/one (2).txt' ] && [ -e fo/dst/one.txt ]"
./ops copy fo/dst fo/src/missing; check "a missing source fails" "[ $? != 0 ]"

# the phone page
./ops web 18080 12 > web.log & P=$!; sleep 0.5
U=http://127.0.0.1:18080
check "the page" "curl -s $U/ | grep -q 'Send to Xbox'"
check "no PIN refused" "[ \$(curl -s -o /dev/null -w '%{http_code}' $U/list) = 403 ]"
check "list with the PIN" "[ \"\$(curl -s -H 'X-Pin: 4321' $U/list)\" = '[]' ]"
check "torrent file taken" "curl -s -H 'X-Pin: 4321' --data-binary @pack.torrent $U/torrent | grep -q Sent"
check "magnet taken" "curl -s -H 'X-Pin: 4321' --data-binary 'magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567&dn=Hello&tr=http%3A%2F%2Fx' $U/magnet | grep -q Sent"
check "rubbish refused" "[ \$(curl -s -o /dev/null -w '%{http_code}' -H 'X-Pin: 4321' --data-binary garbage $U/torrent) = 400 ]"
head -c 5000000 /dev/zero > toobig
check "too large refused" "[ \$(curl -s -o /dev/null -w '%{http_code}' -H 'X-Pin: 4321' -H 'Expect:' --data-binary @toobig $U/torrent) != 200 ]"
for i in 1 2 3 4 5; do curl -s -o /dev/null -H 'X-Pin: 0000' $U/list; done
check "five wrong PINs shut it" "[ \$(curl -s -o /dev/null -w '%{http_code}' -H 'X-Pin: 4321' $U/list) = 429 ]"
wait $P; check "the server ended cleanly" "[ $? = 0 ]"
cat web.log
check "both arrived" "grep -q 'took file \"Pack\"' web.log && grep -q 'took magnet \"Hello\"' web.log"
echo "FAILURES: $fails"
