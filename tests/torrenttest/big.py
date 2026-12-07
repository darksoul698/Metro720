"""A very large torrent: the user's own file, 64 MB pieces, hundreds of thousands of pieces, and the web page's upload."""
import hashlib, sys

S = '/tmp/metrodash-work'
REAL = '/path/to/metrodash/tests/torrenttest/XBOX 360 Test torrent.torrent'
# the tracker and the helpers of the other tests
exec(open(S + '/torrenttest/run.py').read().split('\nfor d in (')[0])

for d in ('src', 'big1', 'bst1', 'big2', 'bst2', 'bst3', 'many', 'mst', 'leech2'):
    shutil.rmtree(W + '/' + d, ignore_errors=True)
    os.makedirs(W + '/' + d)
for name in ('torrent.c', 'torrent.h', 'fsx.c', 'fsx.h', 'tweb.c', 'tweb.h'):
    shutil.copy(S + '/dash/' + name, W)
failures = 0


def check(label, ok):
    global failures
    print('    ->', 'ok ' if ok else 'FAILED ', label)
    failures += not ok


def build(out, source, flags):
    open(W + '/' + out + '.c', 'w').write(source)
    subprocess.run('gcc %s -g -Wall -Wextra -Werror -DFSX_POSIX torrent.c fsx.c %s %s.c -o %s -lpthread'
                   % (flags, 'tweb.c' if out == 'web' else '', out, out), shell=True, check=True, cwd=W)


print('1. the real torrent')
build('look', r'''#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "torrent.h"
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
int main(int argc, char **argv) {
	(void)argc;
	static uint8_t data[TORRENT_FILE_MAX];
	FILE *f = fopen(argv[1], "rb");
	const size_t n = fread(data, 1, sizeof data, f);
	fclose(f);
	TorrentPreview look; char why[96] = "";
	double t = now();
	if (!torrent_look(data, n, &look, why, sizeof why)) { printf("refused: %s\n", why); return 1; }
	printf("name %s, %d files, %llu bytes, look took %.3f s\n", look.name, look.files, (unsigned long long)look.size, now() - t);
	TorrentFile *files; const int count = torrent_look_files(data, n, &files);
	printf("listed %d\n", count);
	FILE *o = fopen("paths.txt", "w");
	for (int i = 0; i < count; i++) fprintf(o, "%s\t%s\n", files[i].path, files[i].name);
	fclose(o); free(files);
	return count != look.files;
}''', '-O2')
r = subprocess.run([W + '/look', REAL], capture_output=True, text=True, cwd=W, timeout=60)
print('   ', r.stdout.strip().replace('\n', '\n    '), r.stderr[:2000])
check('it is accepted and listed', r.returncode == 0)
rows = [l.split('\t') for l in open(W + '/paths.txt').read().splitlines()]
paths = [p for p, n in rows]
check('every saved path is its own', len({p.lower() for p in paths}) == len(paths))
check('saved names fit 42 characters', all(len(x) <= 42 for p in paths for x in p.split('/')))
check('full names are kept for showing', max(len(n) for p, n in rows) > 100 and all(n for p, n in rows))
print('    renamed to tell apart:', sum(p.split('/')[-1].split('_')[0].isdigit() and not n.startswith(p.split('/')[-1][:3]) for p, n in rows))

ses = session(SEED_PORT)
print('2. 64 MB pieces: one file out of three, then all')
files = {'Big/Sys/Game A (USA, Europe) (En,Fr,De,Es,It) (Disc 1).zip': (150 << 20) + 5,
         'Big/Sys/Game A (USA, Europe) (En,Fr,De,Es,It) (Disc 2).zip': (140 << 20) + 77,
         'Big/Sys/other.zip': 70 << 20}
t = make('Big', files, 64 << 20, ['http://127.0.0.1:%d/announce' % HTTP_PORT])
open(W + '/pieces64.torrent', 'wb').write(t)
h = seed(ses, t)
time.sleep(4)


def saved(folder):
    out = []
    for base, _, names in os.walk(W + '/' + folder):
        out += [os.path.join(base, n) for n in names]
    return out


r = ours('bst1', 'big1', 120, 'add', W + '/pieces64.torrent', 'select', '010')
report(r, 5)
check('completed', r.returncode == 0)
want = W + '/src/' + list(files)[1]
check('only the chosen file, identical', len(saved('big1')) == 1 and filecmp.cmp(saved('big1')[0], want, shallow=False))
r = ours('bst2', 'big2', 120, 'add', W + '/pieces64.torrent')
report(r, 5)
check('all completed', r.returncode == 0)
got = sorted(saved('big2'), key=os.path.getsize)
source = sorted((W + '/src/' + f for f in files), key=os.path.getsize)
check('all three identical', len(got) == 3 and all(filecmp.cmp(a, b, shallow=False) for a, b in zip(got, source)))
r = ours('bst3', 'big2', 60, 'add', W + '/pieces64.torrent')
report(r, 3)
check('files already there are checked and found whole', r.returncode == 0)
ses.remove_torrent(h)

print('3. 400,000 pieces: our list of pieces had reaches other clients')
PIECE, SMALL, MANY = 16384, 16384 * 64, 400000
shutil.rmtree(W + '/src/Many', ignore_errors=True)
os.makedirs(W + '/src/Many')
small = random.randbytes(SMALL)
open(W + '/src/Many/small.bin', 'wb').write(small)
rest = (MANY - 64) * PIECE
with open(W + '/src/Many/rest.bin', 'wb') as f:
    f.truncate(rest)
hashes = b''.join(hashlib.sha1(small[i:i + PIECE]).digest() for i in range(0, SMALL, PIECE)) + bytes(20) * (MANY - 64)
t = lt.bencode({'announce': 'http://127.0.0.1:%d/announce' % HTTP_PORT, 'info': {'name': 'Many', 'piece length': PIECE, 'pieces': hashes,
                'files': [{'length': SMALL, 'path': ['small.bin']}, {'length': rest, 'path': ['rest.bin']}]}})
open(W + '/many.torrent', 'wb').write(t)
print('    torrent is %.1f MB' % (len(t) / 1e6))
peers.clear()
h = seed(ses, t)
time.sleep(3)
r = ours('mst', 'many', 90, 'add', W + '/many.torrent', 'select', '10')
report(r, 4)
check('the small file completed', r.returncode == 0 and open(W + '/many/Many/small.bin', 'rb').read() == small)
ses.remove_torrent(h)
time.sleep(1)
peers.clear()
seeder = subprocess.Popen([W + '/harness', W + '/mst', W + '/many', '60', 'port', str(OUR_PORT), 'stay'], stdout=subprocess.PIPE, text=True, cwd=W)
time.sleep(3)
other = session(18033)
atp = lt.add_torrent_params()
atp.ti = lt.torrent_info(lt.bdecode(t))
atp.save_path = W + '/leech2'
h = other.add_torrent(atp)
h.prioritize_files([4, 0])
ok = False
for i in range(80):
    time.sleep(0.5)
    p = W + '/leech2/Many/small.bin'
    ok = os.path.exists(p) and open(p, 'rb').read() == small
    if ok:
        break
    if i % 10 == 9:
        h.force_reannounce()
check('another client got it from us after our restart', ok)
seeder.terminate()
seeder.wait()

print('4. the web page')
build('web', r'''#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "tweb.h"
int main(void) {
	signal(SIGPIPE, SIG_IGN);
	if (!tweb_start(18080, "1234")) return 1;
	for (;;) { TwebItem i; if (tweb_take(&i)) { printf("took %s, %d files, %u bytes\n", i.look.name, i.look.files, (unsigned)i.len); fflush(stdout); free(i.data); } usleep(50000); }
}''', '-O1 -fsanitize=address,undefined')
open(W + '/huge.torrent', 'wb').write(os.urandom(20 << 20))
web = subprocess.Popen([W + '/web'], stdout=subprocess.PIPE, text=True, cwd=W)
time.sleep(1)
for label, pin, path, expect in (('the real torrent', '1234', REAL, 'Sent. Look at the TV.'),
                                 ('a wrong PIN with a big file', '9999', REAL, 'Wrong PIN.'),
                                 ('a file over the limit', '1234', W + '/huge.torrent', 'That file is over 16 MB, or empty.')):
    # slowed, so the body is still on its way when the answer is decided, as over a home network
    c = subprocess.run(['curl', '-s', '-S', '-m', '60', '--limit-rate', '15M', '-H', 'Expect:', '-H', 'X-Pin: ' + pin, '--data-binary', '@' + path,
                        'http://127.0.0.1:18080/torrent'], capture_output=True, text=True)
    check('%s: "%s" %s' % (label, c.stdout, c.stderr.strip()), c.returncode == 0 and c.stdout == expect)
time.sleep(0.5)
web.terminate()
out = web.communicate()[0]
print('   ', out.strip())
check('the dashboard got it', '4459 files' in out)
print('FAILURES:', failures)
