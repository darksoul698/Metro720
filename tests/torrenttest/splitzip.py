"""Extracting a zip that is in pieces, with the file explorer's own code."""
import os, random, shutil, subprocess, zipfile, filecmp

S = '/tmp/metrodash-work'
W = '/root/splitzip'
shutil.rmtree(W, ignore_errors=True)
os.makedirs(W + '/in')
os.makedirs(W + '/out')
os.chdir(W)
for f in ('fileops.c', 'fileops.h', 'fsx.c', 'fsx.h', 'zipiso.c', 'zipiso.h'):
    shutil.copy(S + '/dash/' + f, W)
shutil.copytree(S + '/dash/zlib', W + '/zlib')
open('main.c', 'w').write('''#include <stdio.h>
#include <unistd.h>
#include "fileops.h"
int main(int c, char **v) {
	(void)c;
	const char *paths[1] = { v[1] };
	fileop_start(FILEOP_EXTRACT, paths, 1, v[2]);
	FileOpStatus s;
	do { usleep(50000); fileop_status(&s); } while (s.state == FILEOP_RUNNING);
	printf("state %d %s\\n", s.state, s.message);
	fileop_stop();
	return s.state != FILEOP_DONE;
}''')
subprocess.run('cd zlib && gcc -O1 -w -c adler32.c crc32.c inflate.c inftrees.c inffast.c zutil.c', shell=True, check=True)
subprocess.run('gcc -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -DFSX_POSIX -w main.c fileops.c fsx.c zipiso.c '
               '-x none zlib/*.o -o t -lpthread', shell=True, check=True)
random.seed(9)
data = {'game.iso': random.randbytes(5 << 20), 'sub/notes.bin': random.randbytes(300000) + bytes(2 << 20)}
failures = 0
for method in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
    with zipfile.ZipFile('whole.zip', 'w', method) as z:
        for n, d in data.items():
            z.writestr(n, d)
    raw = open('whole.zip', 'rb').read()
    for size in (1900544, 700001, len(raw)):
        shutil.rmtree('in', ignore_errors=True)
        shutil.rmtree('out', ignore_errors=True)
        os.makedirs('in')
        os.makedirs('out')
        count = 0
        for i in range(0, len(raw), size):
            open('in/pack.zip.%d' % count, 'wb').write(raw[i:i + size])
            count += 1
        r = subprocess.run(['./t', 'in/pack.zip.0', 'out'], capture_output=True, text=True, timeout=60)
        ok = r.returncode == 0 and all(os.path.exists('out/pack/' + n) and open('out/pack/' + n, 'rb').read() == d for n, d in data.items())
        print('method %d, %d piece(s): %s %s' % (method, count, 'ok' if ok else 'FAILED', '' if ok else r.stdout + r.stderr[-2000:]))
        failures += not ok
print('FAILURES:', failures)
