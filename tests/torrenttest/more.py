import os, shutil, subprocess, zipfile, random, filecmp

W = '/root/ttest'
S = '/tmp/metrodash-work'
for f in ('fileops.c', 'fileops.h', 'tweb.c', 'tweb.h', 'torrent.c', 'torrent.h', 'fsx.c', 'fsx.h', 'zipiso.c', 'zipiso.h', 'qr.c', 'qr.h'):
    shutil.copy(S + '/dash/' + f, W)
shutil.copy(S + '/torrenttest/ops.c', W)
shutil.rmtree(W + '/zlib', ignore_errors=True)
shutil.copytree(S + '/dash/zlib', W + '/zlib')
os.chdir(W)
F = '-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -DFSX_POSIX'
subprocess.run('rm -f zlib/*.o && (cd zlib && gcc -O1 -w -c adler32.c crc32.c inflate.c inftrees.c inffast.c zutil.c)', shell=True, check=True)
subprocess.run('gcc %s -Wall -Wextra -Werror fileops.c zipiso.c tweb.c torrent.c fsx.c ops.c -x none zlib/*.o -o ops -lpthread' % F.replace('-O1 -g ', '-O1 -g '), shell=True, check=True)
failures = 0


def check(label, ok):
    global failures
    print('ok  ' if ok else 'FAIL', label)
    failures += not ok


def ops(*args):
    r = subprocess.run([W + '/ops'] + list(args), capture_output=True, text=True, timeout=120)
    if r.stderr.strip():
        print(r.stderr[:3000])
    return r


# ---- extracting
shutil.rmtree('x', ignore_errors=True)
os.makedirs('x/dst')
random.seed(2)
content = {'readme.txt': b'hello', 'dir/sub/big.bin': random.randbytes(5 << 20), 'dir/empty': b'', 'dir/text.txt': b'abc' * 100000}
with zipfile.ZipFile('x/pack.zip', 'w', zipfile.ZIP_DEFLATED) as z:
    for n, d in content.items():
        z.writestr(n, d)
    z.writestr('onlyfolder/', b'')
    z.writestr('stored.bin', content['dir/sub/big.bin'], compress_type=zipfile.ZIP_STORED)
r = ops('extract', 'x/dst', 'x/pack.zip')
check('extracts (%s)' % r.stdout.strip(), r.returncode == 0)
check('every file identical', all(os.path.exists('x/dst/pack/' + n) and open('x/dst/pack/' + n, 'rb').read() == d for n, d in content.items()))
check('stored entry and empty folder', filecmp.cmp('x/dst/pack/stored.bin', 'x/dst/pack/dir/sub/big.bin', shallow=False) and os.path.isdir('x/dst/pack/onlyfolder'))
r = ops('extract', 'x/dst', 'x/pack.zip')
check('again goes to a new folder', r.returncode == 0 and os.path.isdir('x/dst/pack (2)'))
with zipfile.ZipFile('x/evil.zip', 'w') as z:
    for n in ('../escaped.txt', '../../escaped2.txt', '/abs.txt', 'a/../../escaped3.txt', 'c:\\windows\\x.txt', 'good.txt'):
        z.writestr(n, b'x')
r = ops('extract', 'x/dst', 'x/evil.zip')
outside = [os.path.join(d, f) for d, _, fs in os.walk('x') for f in fs if ('escaped' in f or f in ('abs.txt', 'x.txt')) and not d.startswith('x/dst/evil')]
check('nothing gets out of its folder: %s' % outside, r.returncode == 0 and not outside and not os.path.exists('/abs.txt') and not os.path.exists('escaped2.txt'))
data = bytearray(open('x/pack.zip', 'rb').read())
data[len(data) // 3] ^= 0x41
open('x/bad.zip', 'wb').write(data)
r = ops('extract', 'x/dst', 'x/bad.zip')
check('a damaged one fails and leaves nothing (%s)' % r.stdout.strip(), r.returncode != 0 and not os.path.exists('x/dst/bad'))
with open('x/notzip.zip', 'wb') as f:
    f.write(os.urandom(5000))
check('not a zip fails', ops('extract', 'x/dst', 'x/notzip.zip').returncode != 0)
random.seed(9)
for i in range(200):
    d = bytearray(open('x/evil.zip', 'rb').read())
    for k in range(random.randrange(1, 12)):
        d[random.randrange(len(d))] = random.randrange(256)
    open('x/fuzz.zip', 'wb').write(d)
    r = ops('extract', 'x/dst', 'x/fuzz.zip')
    if 'runtime error' in r.stderr or 'AddressSanitizer' in r.stderr:
        check('fuzzed zip %d' % i, False)
        break
else:
    check('200 damaged zips handled', True)
outside = [os.path.join(d, f) for d, _, fs in os.walk('x') for f in fs if not d.startswith('x/dst/') and not f.endswith('.zip')]
check('still nothing outside: %s' % outside[:5], not outside)

# ---- the QR code, read back by zbar
open('qrmain.c', 'w').write(r'''#include <stdio.h>
#include "qr.h"
int main(int argc, char **argv)
{
	(void)argc;
	static uint8_t m[QR_SIDE * QR_SIDE];
	if (!qr_make(argv[1], m))
		return 1;
	const int k = 6, q = 4, w = (QR_SIDE + 2 * q) * k;
	printf("P5\n%d %d\n255\n", w, w);
	for (int y = 0; y < w; y++)
		for (int x = 0; x < w; x++) {
			const int c = x / k - q, r = y / k - q;
			putchar(c >= 0 && r >= 0 && c < QR_SIDE && r < QR_SIDE && m[r * QR_SIDE + c] ? 0 : 255);
		}
	return 0;
}
''')
subprocess.run('gcc %s -Wall -Wextra -Werror qr.c qrmain.c -o qrtool' % F, shell=True, check=True)
texts = ['http://192.168.1.100:8080/#4827', 'http://255.255.255.255:8080/#0000', 'http://10.0.0.2:8080/#0001', 'A', 'x' * 53, 'y' * 33]
texts += ['http://%d.%d.%d.%d:8080/#%04d' % (random.randrange(256), random.randrange(256), random.randrange(256), random.randrange(256), random.randrange(10000)) for _ in range(40)]
bad = []
for t in texts:
    img = subprocess.run(['./qrtool', t], capture_output=True).stdout
    open('q.pgm', 'wb').write(img)
    got = subprocess.run(['zbarimg', '-q', '--raw', 'q.pgm'], capture_output=True, text=True).stdout.strip()
    if got != t:
        bad.append((t, got))
check('%d QR codes read back as written %s' % (len(texts), bad[:3]), not bad)
check('too long is refused', subprocess.run(['./qrtool', 'z' * 54], capture_output=True).returncode == 1)
print('FAILURES:', failures)
