set -e
w=/tmp/metrodash-work
mkdir -p /root/ttest
cp $w/dash/torrent.c $w/dash/torrent.h $w/dash/fsx.c $w/dash/fsx.h $w/torrenttest/harness.c $w/torrenttest/fuzz.c /root/ttest/
cd /root/ttest
F="-O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined -DFSX_POSIX"
gcc $F torrent.c fsx.c harness.c -o harness -lpthread
gcc $F torrent.c fsx.c fuzz.c -o fuzz -lpthread
# split downloads, with the drive's limit and the pieces' length made small
gcc $F -DTORRENT_PART=0x1F0000ULL -DTORRENT_BIG=0x200000ULL torrent.c fsx.c harness.c -o harness_split -lpthread
echo built
python3 $w/torrenttest/run.py
./fuzz pack.torrent
