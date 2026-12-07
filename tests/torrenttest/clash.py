"""No two downloads write to the same names: cut names, short names alike, removed downloads, and older downloads."""
import re

S = '/tmp/metrodash-work'
# the tracker and the helpers of the other tests
exec(open(S + '/torrenttest/run.py').read().split('\nfor d in (')[0])

shutil.rmtree(W + '/old', ignore_errors=True)
os.makedirs(W + '/old')
for n in ('torrent.c', 'torrent.h', 'fsx.c', 'fsx.h'):
    shutil.copy(S + '/before_marks/' + n, W + '/old')
shutil.copy(S + '/torrenttest/harness.c', W + '/old')
# the client as it was before names carried marks
subprocess.run('gcc -O1 -w -DFSX_POSIX -DTORRENT_PART=0x1F0000ULL -DTORRENT_BIG=0x200000ULL torrent.c fsx.c harness.c -o ../harness_old -lpthread',
               shell=True, check=True, cwd=W + '/old')
shutil.rmtree(W + '/src', ignore_errors=True)
os.makedirs(W + '/src')
random.seed(11)
failures = 0
PART = 0x1F0000
ses = session(SEED_PORT)
ses.apply_settings({'alert_mask': lt.alert.category_t.all_categories, 'alert_queue_size': 20000})
STEM = 'A Game With A Really Long Name (USA, Europe) '


def check(label, ok):
    global failures
    print('    ->', 'ok ' if ok else 'FAILED ', label)
    failures += not ok


def clean():
    for d in ('hdd:', 'ca', 'cb', 'cc'):
        shutil.rmtree(W + '/' + d, ignore_errors=True)
        os.makedirs(W + '/' + d)
    for h in ses.get_torrents():
        ses.remove_torrent(h)
    time.sleep(1)
    peers.clear()


def torrent(tag, files):
    """files {path: size}; each torrent gets its own copy of the source, so that two can say the same names."""
    src = W + '/src'
    data = {}
    t = make(tag, files, 256 * 1024, ['http://127.0.0.1:%d/announce' % HTTP_PORT])
    keep = W + '/keep/' + tag
    shutil.rmtree(keep, ignore_errors=True)
    for rel in files:
        os.makedirs(os.path.dirname(os.path.join(keep, rel)), exist_ok=True)
        shutil.move(os.path.join(src, rel), os.path.join(keep, rel))
        data[rel] = open(os.path.join(keep, rel), 'rb').read()
    path = W + '/%s.torrent' % tag
    open(path, 'wb').write(t)
    info = lt.torrent_info(lt.bdecode(t))
    return {'tag': tag, 'path': path, 'data': data, 'bytes': t, 'hash': str(info.info_hash()), 'keep': keep}


def start_seed(t):
    atp = lt.add_torrent_params()
    atp.ti = lt.torrent_info(lt.bdecode(t['bytes']))
    atp.save_path = t['keep']
    atp.flags |= lt.torrent_flags.seed_mode
    h = ses.add_torrent(atp)
    # until the tracker knows of the seeder: a client that asks before is told to wait a minute
    key = bytes.fromhex(t['hash'])
    for i in range(300):
        if SEED_PORT in peers.get(key, ()):
            return
        if i % 20 == 19:
            h.force_reannounce()
        time.sleep(0.1)
    print('    the seeder never announced')


runs = [0]


def run(harness, state, *args, split=True, seconds=40):
    runs[0] += 1
    r = subprocess.run([W + '/' + harness, W + '/' + state, 'hdd:/dl', str(seconds), 'port', str(OUR_PORT + runs[0] % 40)]
                       + (['split'] if split else []) + list(args), capture_output=True, text=True, timeout=seconds + 60, cwd=W)
    if r.stderr.strip():
        print('    STDERR', r.stderr[:4000])
    if os.environ.get('SHOW'):
        print('      ' + '\n      '.join(r.stdout.strip().split('\n')[:14 if r.returncode else -8]))
        if r.returncode:
            print('      port', OUR_PORT + runs[0] % 40, {k.hex()[:8]: v for k, v in peers.items()})
            said = [a.message() for a in ses.pop_alerts() if 'peer' in a.what() or 'torrent' in a.what() or 'listen' in a.what()]
            print('      seeder said:\n        ' + '\n        '.join(said[-25:]))
        else:
            ses.pop_alerts()
    return r


def drive():
    out = {}
    for base, _, names in os.walk(W + '/hdd:/dl'):
        for n in names:
            p = os.path.join(base, n)
            out[os.path.relpath(p, W + '/hdd:/dl')] = open(p, 'rb').read()
    return out


def holds(files, content):
    """Whether some file, or some run of pieces name.0 name.1 ..., is exactly content."""
    if content in files.values():
        return True
    stems = {n[:-2] for n in files if n.endswith('.0')}
    for s in stems:
        parts, i = [], 0
        while '%s.%d' % (s, i) in files:
            parts.append(files['%s.%d' % (s, i)])
            i += 1
        if b''.join(parts) == content:
            return True
    return False


def all_whole(*ts):
    files = drive()
    return all(holds(files, c) for t in ts for c in t['data'].values())


for label, split, sizes in (('cut names, in pieces', True, (7 << 20, 5 << 20)), ('cut names, whole files', False, (3 << 20, 3 << 20))):
    print(label)
    clean()
    a, b = [torrent('long%d%d' % (n, split), {STEM + '(Disc %d).iso' % n: sizes[n - 1]}) for n in (1, 2)]
    if not split:
        a, b = a, b
    harness = 'harness_split' if split else 'harness'
    for t, state in ((a, 'ca'), (b, 'cb')):
        start_seed(t)
        r = run(harness, state, 'add', t['path'], split=split)
        check('%s completed' % t['tag'], r.returncode == 0)
    names = sorted(drive())
    print('    on the drive:', names)
    check('both are whole', all_whole(a, b))
    check('every name has a mark and fits 42 characters', all(re.search(r'~[0-9A-F]{6}\.iso(\.\d+)?$', n) and len(n) <= 42 for n in names))
    check('restarted, the first is still complete without a peer', [s.pause() for s in [ses]] and run(harness, 'ca', split=split, seconds=8).returncode == 0)
    ses.resume()

print('short names alike, one after the other in one list')
clean()
a = torrent('same1', {'Pack/game.iso': 5 << 20, 'Pack/note.txt': 900})
b = torrent('same2', {'Pack/game.iso': 3 << 20, 'Pack/note.txt': 700})
start_seed(a)
check('first completed', run('harness_split', 'ca', 'add', a['path'], 'target', a['hash']).returncode == 0)
before = drive()
check('first has plain names', sorted(before) == ['Pack/game.iso.0', 'Pack/game.iso.1', 'Pack/game.iso.2', 'Pack/note.txt'])
start_seed(b)
check('second completed', run('harness_split', 'ca', 'add', b['path'], 'target', b['hash']).returncode == 0)
names = sorted(drive())
print('    on the drive:', names)
check('both are whole', all_whole(a, b))
check('the first is untouched', all(drive()[n] == v for n, v in before.items()))
marked = [n for n in names if '~' in n]
check('the second has marked names', len(marked) == 3 and any(n.endswith('.txt') for n in marked))
ses.pause()
check('both still complete after a restart', run('harness_split', 'ca', 'target', b['hash'], seconds=8).returncode == 0
      and run('harness_split', 'ca', 'target', a['hash'], seconds=8).returncode == 0)
check('removing the second with its files', run('harness_split', 'ca', 'target', b['hash'], 'delete', seconds=8).returncode == 0)
check('leaves exactly the first', drive() == before)
ses.resume()

print('removed with the files kept, then another with the same names')
clean()
a = torrent('kept1', {'Pack/game.iso': 5 << 20})
b = torrent('kept2', {'Pack/game.iso': 3 << 20})
start_seed(a)
check('first completed and removed, files kept', run('harness_split', 'ca', 'add', a['path'], 'remove').returncode == 0)
before = drive()
check('its name is remembered', a['hash'] in open(W + '/ca/kept.txt').read())
start_seed(b)
check('second completed', run('harness_split', 'ca', 'add', b['path'], 'target', b['hash']).returncode == 0)
check('both are whole', all_whole(a, b) and all(drive()[n] == v for n, v in before.items()))
ses.pause()
r = run('harness_split', 'ca', 'add', a['path'], 'target', a['hash'], seconds=8)
check('the first added again finds its own files, no peer needed', r.returncode == 0)
check('and nothing new was made', len(drive()) == len(before) + 2)
check('the second removed keeping files', run('harness_split', 'ca', 'target', b['hash'], 'remove', seconds=8).returncode == 0)
r = run('harness_split', 'ca', 'add', b['path'], 'target', b['hash'], seconds=8)
check('and added again finds its marked ones', r.returncode == 0 and len(drive()) == len(before) + 2 and all_whole(a, b))
ses.resume()

print('the same names within one torrent')
clean()
files = {'Set/' + STEM + '(En,Fr,De) (Disc %d).iso' % n: (3 << 20) + n for n in (1, 2, 3)}
a = torrent('within', files)
start_seed(a)
check('completed', run('harness_split', 'ca', 'add', a['path']).returncode == 0)
names = sorted(drive())
print('    on the drive:', names)
check('all whole, each marked, none with a leading number', all_whole(a) and len(names) == 6
      and all('~' in n and not re.match(r'Set/\d+_', n) for n in names))

print('a download begun by the earlier build goes on under its old names')
clean()
a = torrent('old', {'Old/' + STEM + '(Disc 1).iso': 9 << 20, 'Old/' + STEM + '(Disc 1) extra.bin': 1 << 20})
start_seed(a)
r = run('harness_old', 'ca', 'add', a['path'], 'limit', str(2 << 20), seconds=3)
before = sorted(drive())
check('part way with the old client', r.returncode != 0 and before)
r = run('harness_split', 'ca')
names = sorted(drive())
print('    on the drive:', names)
check('the new client finishes it', r.returncode == 0)
check('under the names it had', set(before) <= set(names) and not any(re.search(r'~[0-9A-F]{6}', n) for n in names))
check('whole', all_whole(a))
check('its state stays readable by the earlier build', open(W + '/ca/%s.st' % a['hash'][:32], 'rb').read(4) == b'MDT2')
b = torrent('new', {'Old/' + STEM + '(Disc 1).iso': 4 << 20})
start_seed(b)
check('a new one beside it completes', run('harness_split', 'ca', 'add', b['path'], 'target', b['hash']).returncode == 0)
check('both whole', all_whole(a, b))

print('a torrent with a 0 byte in its hash, over an HTTP tracker')
clean()
for n in range(2000):
    a = torrent('zero', {'zero.bin': 300000})
    if b'\0' in bytes.fromhex(a['hash']):
        break
start_seed(a)
r = run('harness_split', 'ca', 'add', a['path'], seconds=20)
check('hash %s completes' % a['hash'], r.returncode == 0 and all_whole(a))

print('FAILURES:', failures)
