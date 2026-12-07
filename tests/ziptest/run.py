import os, shutil, struct, subprocess, sys, zipfile, filecmp

W = '/root/ziptest'
S = '/tmp/metrodash-work'
PART = 0xA1C4 * 0x1000
SUB = 0xCC * 0x1000
SECTOR = 0x800
shutil.rmtree(W, ignore_errors=True)
os.makedirs(W + '/src/zlib')
for f in ('iso2god.c', 'iso2god.h', 'god_template.h', 'zipiso.c', 'zipiso.h'):
    shutil.copy(S + '/dash/' + f, W + '/src/')
z = '/root/xsdk-gcc-work/src/binutils-2.47/zlib/'
names = ['adler32.c', 'crc32.c', 'crc32.h', 'inflate.c', 'inflate.h', 'inftrees.c', 'inftrees.h', 'inffast.c', 'inffast.h',
         'inffixed.h', 'gzguts.h', 'zutil.c','zutil.h', 'zlib.h', 'zconf.h']
for f in names:
    shutil.copy(z + f, W + '/src/zlib/')
shutil.copy(S + '/ziptest/harness.c', W + '/src/')
subprocess.run('cd %s/src && gcc -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -c iso2god.c zipiso.c harness.c && '
               'gcc -O2 -w -c zlib/*.c && gcc -fsanitize=address,undefined *.o -o ../harness -lpthread' % W, shell=True, check=True)


def image(path, root, data_end, total, xex_late=False):
    """A disc image: the volume at root, files up to data_end (from root), filling up to total (from root)."""
    with open(path, 'wb') as f:
        f.truncate(root + total)

        def put(at, data):
            f.seek(root + at)
            f.write(data)

        # filling and data that differ from block to block
        seed = os.urandom(1 << 20)
        at = 0x40000
        n = 0
        while at < total:
            put(at, (struct.pack('>Q', n) + seed)[:min(len(seed), total - at)])
            at += 7 << 20
            n += 1
        xex_sector = (data_end - 0x10000) // SECTOR if xex_late else 0x30
        big_sector, big_size = 0x80, data_end - 0x80 * SECTOR - (0x20000 if xex_late else 0)

        def entry(sector, size, attr, name):
            e = struct.pack('<HHIIBB', 0, 0, sector, size, attr, len(name)) + name
            return e + b'\xff' * (-len(e) % 4)

        root_sector = (data_end - 0x18000) // SECTOR if xex_late else 0x22
        table = entry(xex_sector, 0x6000, 0x80, b'default.xex') + entry(big_sector, big_size, 0x80, b'big.bin')
        put(0x20 * SECTOR, b'MICROSOFT*XBOX*MEDIA' + struct.pack('<II', root_sector, SECTOR))
        put(root_sector * SECTOR, table + b'\xff' * (SECTOR - len(table)))
        xex = bytearray(os.urandom(0x6000))
        xex[:4] = b'XEX2'
        struct.pack_into('>I', xex, 0x14, 1)
        struct.pack_into('>II', xex, 0x18, 0x00040006, 0x100)
        struct.pack_into('>IIIIBBBB', xex, 0x100, 0x1234ABCD, 1, 1, 0x4B4E1234, 2, 0, 1, 1)
        put(xex_sector * SECTOR, bytes(xex))


def tree(path):
    out = {}
    for d, _, files in os.walk(path):
        for f in files:
            p = os.path.join(d, f)
            out[os.path.relpath(p, path)] = p
    return out


def same(a, b):
    ta, tb = tree(a), tree(b)
    if sorted(ta) != sorted(tb):
        return 'file lists differ: %s / %s' % (sorted(ta), sorted(tb))
    bad = [k for k in ta if not filecmp.cmp(ta[k], tb[k], shallow=False)]
    return 'differ: %s' % bad if bad else 'identical (%d files)' % len(ta)


def run(*args):
    r = subprocess.run([W + '/harness'] + list(args), capture_output=True, text=True)
    print('   ', r.stdout.strip(), r.stderr[-3000:])
    return r.returncode


def pack(iso, zpath, method, zip64=False, extra=True):
    with zipfile.ZipFile(zpath, 'w', method, compresslevel=1) as zf:
        if extra:
            zf.writestr('readme.txt', 'x')
            zf.writestr('__MACOSX/._game.iso', 'x')
        with open(iso, 'rb') as src, zf.open('Folder/Some Game (Europe).iso', 'w', force_zip64=zip64) as dst:
            shutil.copyfileobj(src, dst, 1 << 20)


failures = 0
cases = [
    # name, root, data end, volume length, method, zip64, xex late
    ('small-root0-stored', 0, 3 << 20, 4 << 20, zipfile.ZIP_STORED, False, False),
    ('two-parts-trim', 0x2080000, PART + (5 << 20) + 123 * SECTOR, 3 * PART + 99 * SECTOR, zipfile.ZIP_DEFLATED, False, True),
    ('xgd2-offset-zip64', 0xFD90000, (9 << 20), PART + (1 << 20), zipfile.ZIP_DEFLATED, True, False),
    ('ends-on-part', 0x2080000, PART - SECTOR, PART, zipfile.ZIP_DEFLATED, False, False),
    ('ends-on-subpart', 0, 2 * SUB - SECTOR, 5 * SUB, zipfile.ZIP_DEFLATED, False, True),
    ('offset-18300000', 0x18300000, 2 << 20, 3 << 20, zipfile.ZIP_DEFLATED, False, False),
    ('over-4GB', 0xFD90000, 600 << 20, (4400 << 20), zipfile.ZIP_DEFLATED, True, False),
]
for name, root, end, total, method, zip64, late in cases:
    print(name)
    d = '%s/%s' % (W, name)
    os.makedirs(d)
    iso, zp = d + '/game.iso', d + '/game.zip'
    image(iso, root, end, total, late)
    pack(iso, zp, method, zip64)
    a = run('iso', iso, d + '/plain')
    b = run('zip', zp, d + '/zipped', d + '/work')
    verdict = same(d + '/plain', d + '/zipped')
    print('    ->', verdict)
    failures += a != 0 or b != 0 or not verdict.startswith('identical')
    if name == 'two-parts-trim':
        print('    install again over it')
        shutil.rmtree(d + '/work')
        failures += run('zip', zp, d + '/zipped', d + '/work') != 0
        verdict = same(d + '/plain', d + '/zipped')
        print('    ->', verdict)
        failures += not verdict.startswith('identical')
        for label, change in (('damaged middle', len), ('cut short', None), ('cancelled', 0)):
            shutil.rmtree(d + '/work', ignore_errors=True)
            data = bytearray(open(zp, 'rb').read())
            bad = d + '/bad.zip'
            extra = []
            if label == 'damaged middle':
                data[len(data) // 2] ^= 0x55
            elif label == 'cut short':
                data = data[:len(data) // 2]
            else:
                extra = ['cancel']
            open(bad, 'wb').write(data)
            print('   ', label)
            r = run('zip', bad, d + '/zipped', d + '/work', *extra)
            verdict = same(d + '/plain', d + '/zipped')
            print('    -> refused' if r else '    -> NOT refused', '; the installed one:', verdict)
            failures += r == 0 or not verdict.startswith('identical')
        # a wrong checksum alone
        shutil.rmtree(d + '/work', ignore_errors=True)
        data = bytearray(open(zp, 'rb').read())
        i = data.rfind(b'PK\x01\x02')
        data[i + 16] ^= 1
        open(d + '/bad.zip', 'wb').write(data)
        print('    wrong checksum')
        failures += run('zip', d + '/bad.zip', d + '/zipped', d + '/work') == 0
    shutil.rmtree(d)
print('FAILURES:', failures)
