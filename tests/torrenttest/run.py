import os, re, shutil, socket, struct, subprocess, threading, time, random, filecmp
import libtorrent as lt
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import unquote_to_bytes

W = '/root/ttest'
HTTP_PORT, UDP_PORT, SEED_PORT, OUR_PORT = 18000, 18001, 18010, 18020
peers = {}          # hash -> set of ports
announces = []


def compact(ports):
    return b''.join(socket.inet_aton('127.0.0.1') + struct.pack('>H', p) for p in ports)


class Tracker(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        q = dict(kv.split('=', 1) for kv in self.path.split('?', 1)[1].split('&'))
        h, port = unquote_to_bytes(q['info_hash']), int(q['port'])
        announces.append(('http', port, q.get('event')))
        others = [p for p in peers.get(h, ()) if p != port]
        peers.setdefault(h, set()).add(port)
        body = lt.bencode({'interval': 60, 'peers': compact(others)})
        self.send_response(200)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def udp_tracker():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(('127.0.0.1', UDP_PORT))
    while True:
        d, a = s.recvfrom(2048)
        if len(d) == 16:
            _, action, tx = struct.unpack('>QII', d)
            s.sendto(struct.pack('>IIQ', 0, tx, 0x1122334455667788), a)
        elif len(d) >= 98:
            cid, action, tx = struct.unpack('>QII', d[:16])
            h, port = d[16:36], struct.unpack('>H', d[96:98])[0]
            assert cid == 0x1122334455667788 and action == 1
            announces.append(('udp', port, None))
            others = [p for p in peers.get(h, ()) if p != port]
            peers.setdefault(h, set()).add(port)
            s.sendto(struct.pack('>IIIII', 1, tx, 60, 0, len(others)) + compact(others), a)


threading.Thread(target=ThreadingHTTPServer(('127.0.0.1', HTTP_PORT), Tracker).serve_forever, daemon=True).start()
threading.Thread(target=udp_tracker, daemon=True).start()


def session(port):
    return lt.session({'listen_interfaces': '127.0.0.1:%d' % port, 'enable_dht': False, 'enable_lsd': False,
                       'enable_upnp': False, 'enable_natpmp': False, 'enable_outgoing_utp': False, 'enable_incoming_utp': False,
                       'allow_multiple_connections_per_ip': True, 'unchoke_slots_limit': 20})


def make(name, files, piece, trackers):
    """Files {relative path: size} under W/src/name; returns the .torrent bytes."""
    src = W + '/src'
    for rel, size in files.items():
        p = os.path.join(src, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'wb') as f:
            f.write(random.randbytes(size))
    fs = lt.file_storage()
    for rel, size in files.items():
        fs.add_file(rel, size)
    ct = lt.create_torrent(fs, piece, lt.create_torrent.v1_only)
    for i, t in enumerate(trackers):
        ct.add_tracker(t, i)
    lt.set_piece_hashes(ct, src)
    return lt.bencode(ct.generate())


def seed(ses, data):
    atp = lt.add_torrent_params()
    atp.ti = lt.torrent_info(lt.bdecode(data))
    atp.save_path = W + '/src'
    atp.flags |= lt.torrent_flags.seed_mode
    h = ses.add_torrent(atp)
    return h


def ours(state, save, seconds, *args, port=OUR_PORT):
    r = subprocess.run([W + '/harness', W + '/' + state, W + '/' + save, str(seconds), 'port', str(port)] + list(args),
                       capture_output=True, text=True, timeout=seconds + 90)
    return r


def report(r, lines=6):
    out = r.stdout.strip().split('\n')
    print('   ', '\n    '.join(out[-lines:]))
    if r.stderr.strip():
        print('    STDERR', r.stderr[:4000])


def compare(save, files):
    bad = []
    for rel in files:
        # the client's names are the drive-safe ones; a cut file name carries "~" and six hex digits before its ending
        parts = rel.split('/')
        here = W + '/' + save
        for k, part in enumerate(parts):
            part = ''.join('_' if c in '\\/:*?"<>|+,;=' or ord(c) < 32 or ord(c) > 126 else c for c in part)
            if len(part) > 42:
                dot = part.rfind('.')
                tail = part[dot:] if dot >= 0 and len(part) - dot <= 8 else ''
                if k < len(parts) - 1:
                    part = part[:42 - len(tail)] + tail
                else:
                    head = part[:35 - len(tail)]
                    found = [n for n in (os.listdir(here) if os.path.isdir(here) else [])
                             if re.fullmatch(re.escape(head) + '~[0-9A-F]{6}' + re.escape(tail), n)]
                    part = found[0] if len(found) == 1 else 'no marked name'
            here = os.path.join(here, part)
        if not os.path.exists(here) or not filecmp.cmp(here, W + '/src/' + rel, shallow=False):
            bad.append(rel)
    return 'all %d files identical' % len(files) if not bad else 'WRONG: %s' % bad


for d in ('src', 'dl', 'st', 'dl2', 'st2', 'dl3', 'st3', 'dl4', 'st4', 'leech'):
    shutil.rmtree(W + '/' + d, ignore_errors=True)
    os.makedirs(W + '/' + d)
random.seed(5)
ses = session(SEED_PORT)
failures = 0


def check(label, ok):
    global failures
    print('    ->', 'ok ' if ok else 'FAILED ', label)
    failures += not ok


print('1. many files, long and odd names, HTTP tracker')
files = {'Pack/readme.txt': 1234, 'Pack/Sub Folder/data.bin': 9 << 20, 'Pack/Sub Folder/empty.dat': 0,
         'Pack/A very long file name that goes well past forty two characters (Europe).iso': 30 << 20,
         'Pack/odd, name+x;y=z.txt': 5000, 'Pack/deep/a/b/c.bin': 70000}
t1 = make('Pack', files, 256 * 1024, ['http://127.0.0.1:%d/announce' % HTTP_PORT])
open(W + '/pack.torrent', 'wb').write(t1)
h1 = seed(ses, t1)
time.sleep(2)
r = ours('st', 'dl', 90, 'add', W + '/pack.torrent')
report(r)
check('completed', r.returncode == 0)
v = compare('dl', files)
check(v, v.startswith('all'))

print('2. magnet link with only a UDP tracker (details fetched from the peer)')
files2 = {'Movie.mp4': 40 << 20}
t2 = make('Movie.mp4', files2, 1 << 20, ['udp://127.0.0.1:%d' % UDP_PORT])
h2 = seed(ses, t2)
time.sleep(3)
ih = str(lt.torrent_info(lt.bdecode(t2)).info_hash())
magnet = 'magnet:?xt=urn:btih:%s&dn=Movie+from+a+link&tr=udp%%3A%%2F%%2F127.0.0.1%%3A%d' % (ih, UDP_PORT)
r = ours('st2', 'dl2', 90, 'magnet', magnet)
report(r)
check('completed', r.returncode == 0)
v = compare('dl2', files2)
check(v, v.startswith('all'))

print('3. stopped part way and started again')
r = ours('st3', 'dl3', 6, 'add', W + '/pack.torrent', 'limit', str(3 << 20))
report(r, 3)
check('not complete yet', r.returncode != 0)
check('a state was saved', any(n.endswith('.st') for n in os.listdir(W + '/st3')))
check('names fit 42 characters', all(len(n) <= 42 for n in os.listdir(W + '/st3')))
r = ours('st3', 'dl3', 90)
report(r)
first = [l for l in r.stdout.split('\n') if l.startswith('  ')]
check('completed after the restart', r.returncode == 0)
check('went on from what was there', bool(first) and int(first[0].split()[-8].split('/')[0] if False else first[0].split('/')[0].split()[-1]) > 0)
v = compare('dl3', files)
check(v, v.startswith('all'))

print('4. data already there but damaged: looked at, the damage fetched again')
shutil.copytree(W + '/dl', W + '/dl4', dirs_exist_ok=True)
victim = W + '/dl4/Pack/Sub Folder/data.bin'
with open(victim, 'r+b') as f:
    f.seek(3 << 20)
    f.write(b'\0' * 100000)
r = ours('st4', 'dl4', 90, 'add', W + '/pack.torrent')
report(r)
check('completed', r.returncode == 0)
v = compare('dl4', files)
check(v, v.startswith('all'))

print('5. seeding to another client')
ses.remove_torrent(h1)
time.sleep(1)
peers.clear()
seeder = subprocess.Popen([W + '/harness', W + '/st', W + '/dl', '60', 'port', str(OUR_PORT), 'stay'], stdout=subprocess.PIPE, text=True)
time.sleep(3)
leech = session(18030)
atp = lt.add_torrent_params()
atp.ti = lt.torrent_info(lt.bdecode(t1))
atp.save_path = W + '/leech'
h = leech.add_torrent(atp)
for i in range(100):
    time.sleep(0.5)
    if h.status().is_seeding:
        break
    if i % 10 == 9:
        h.force_reannounce()
st = h.status()
check('the other client got it all from this one (%d of %d bytes)' % (st.total_done, st.total_wanted), st.is_seeding)
same = st.is_seeding and all(filecmp.cmp(W + '/leech/' + f, W + '/src/' + f, shallow=False) for f, n in files.items() if n)
check('its files are identical', same)
seeder.terminate()
seeder.wait()
print('6. no tracker that works (HTTPS only): the peer found through the DHT, by way of two nodes')
DHT_A, DHT_B = 18040, 18041
asked = []


def dht_node(port, answer):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(('127.0.0.1', port))
    while True:
        d, a = s.recvfrom(2048)
        m = lt.bdecode(d)
        asked.append((port, m[b'q'], m[b'a']))
        r = {b'id': bytes([port % 256]) * 20}
        if m[b'q'] == b'get_peers':
            r.update(answer(m[b'a'][b'info_hash']))
        s.sendto(lt.bencode({b't': m[b't'], b'y': b'r', b'r': r}), a)


# the first knows only the second, which knows the peer
threading.Thread(target=dht_node, args=(DHT_A, lambda h: {
    b'token': b'aa', b'nodes': h + socket.inet_aton('127.0.0.1') + struct.pack('>H', DHT_B)}), daemon=True).start()
threading.Thread(target=dht_node, args=(DHT_B, lambda h: {b'token': b'bb', b'values': [compact([SEED_PORT])]}), daemon=True).start()
shutil.rmtree(W + '/dl5', ignore_errors=True)
shutil.rmtree(W + '/st5', ignore_errors=True)
os.makedirs(W + '/dl5')
os.makedirs(W + '/st5')
files3 = {'Only.bin': 12 << 20}
t3 = make('Only.bin', files3, 256 * 1024, ['https://tracker.invalid/announce'])
open(W + '/only.torrent', 'wb').write(t3)
seed(ses, t3)
time.sleep(2)
r = ours('st5', 'dl5', 60, 'add', W + '/only.torrent', 'dht', '127.0.0.1', str(DHT_A))
report(r)
check('completed', r.returncode == 0)
v = compare('dl5', files3)
check(v, v.startswith('all'))
check('both nodes were asked', {a[0] for a in asked if a[1] == b'get_peers'} == {DHT_A, DHT_B})
check('we announced ourselves with the token', any(a[1] == b'announce_peer' and a[2][b'token'] in (b'aa', b'bb') and a[2][b'port'] == OUR_PORT for a in asked))

def have(save, rel):
    p = W + '/' + save + '/' + rel
    return os.path.exists(p)


def fresh(*names):
    for d in names:
        shutil.rmtree(W + '/' + d, ignore_errors=True)
        os.makedirs(W + '/' + d)


peers.clear()
print('7. only some files chosen, then the rest added')
files4 = {'Set/a.bin': 5 << 20, 'Set/b.bin': (7 << 20) + 333, 'Set/c.bin': 3 << 20, 'Set/sub/d.txt': 900, 'Set/sub/e.bin': 4 << 20, 'Set/zero': 0}
t4 = make('Set', files4, 256 * 1024, ['http://127.0.0.1:%d/announce' % HTTP_PORT])
open(W + '/set.torrent', 'wb').write(t4)
seed(ses, t4)
time.sleep(2)
fresh('dl7', 'st7')
order = list(files4)
pick = ''.join('1' if f in ('Set/b.bin', 'Set/sub/d.txt') else '0' for f in order)
r = ours('st7', 'dl7', 60, 'add', W + '/set.torrent', 'select', pick)
report(r)
check('completed', r.returncode == 0)
v = compare('dl7', {f: 0 for f in ('Set/b.bin', 'Set/sub/d.txt')})
check(v, v.startswith('all'))
others = [f for f in order if f not in ('Set/b.bin', 'Set/sub/d.txt') and have('dl7', f)]
check('no other file was made: %s' % others, not others)
check('its size is the chosen files', '%d/%d' % (files4['Set/b.bin'] + 900, files4['Set/b.bin'] + 900) in r.stdout)
r = ours('st7', 'dl7', 60, 'reselect', '1' * len(order))
report(r)
check('completed with all', r.returncode == 0)
v = compare('dl7', files4)
check(v, v.startswith('all'))

print('8. a magnet link: nothing fetched until the files are chosen')
fresh('dl8', 'st8')
ih4 = str(lt.torrent_info(lt.bdecode(t4)).info_hash())
magnet = 'magnet:?xt=urn:btih:%s&tr=http%%3A%%2F%%2F127.0.0.1%%3A%d%%2Fannounce' % (ih4, HTTP_PORT)
pick = ''.join('1' if f == 'Set/c.bin' else '0' for f in order)
r = ours('st8', 'dl8', 60, 'magnet', magnet, 'ask', 'pick', pick)
report(r, 8)
check('the files were listed, nothing had', 'choosing: 6 files known, 0 bytes had, first Set/a.bin' in r.stdout and 'still choosing: 1, 0 bytes had' in r.stdout)
check('completed', r.returncode == 0)
v = compare('dl8', {'Set/c.bin': 0})
check(v, v.startswith('all'))
check('only that file', not any(have('dl8', f) for f in order if f != 'Set/c.bin'))

print('9. the drive gone and back: the progress is kept')
fresh('dl9', 'st9')
r = ours('st9', 'dl9', 5, 'add', W + '/pack.torrent', 'limit', str(3 << 20))
seed(ses, t1)
r = ours('st9', 'dl9', 5, 'limit', str(3 << 20))
report(r, 2)
state = [W + '/st9/' + n for n in os.listdir(W + '/st9') if n.endswith('.st')][0]
whole = open(state, 'rb').read()
open(state, 'wb').write(whole.replace((W + '/dl9').encode(), b'gone:/dl9'))
r = ours('st9', 'dl9', 4)
report(r, 2)
check('it says the drive is missing', "isn't there" in r.stdout)
kept = open(state, 'rb').read()
bits = lambda d: d.split(b'\n', 7)[7]
check('the pieces had are still saved (%d bytes of bits set)' % sum(1 for b in bits(kept) if b), bits(kept) == bits(whole) and any(bits(kept)))
open(state, 'wb').write(kept.replace(b'gone:/dl9', (W + '/dl9').encode()))
r = ours('st9', 'dl9', 60)
report(r)
first = [l for l in r.stdout.split('\n') if l.startswith('  ')]
check('went on and completed', r.returncode == 0)
v = compare('dl9', files)
check(v, v.startswith('all'))

print('10. a file of over 4 GB on the console drive is left out, the rest fetched')
os.makedirs(W + '/src/Big', exist_ok=True)
with open(W + '/src/Big/huge.iso', 'wb') as f:
    f.truncate((4 << 30) + 12345)
with open(W + '/src/Big/small.bin', 'wb') as f:
    f.write(random.randbytes(6 << 20))
fs = lt.file_storage()
fs.add_file('Big/huge.iso', (4 << 30) + 12345)
fs.add_file('Big/small.bin', 6 << 20)
ct = lt.create_torrent(fs, 4 << 20, lt.create_torrent.v1_only)
ct.add_tracker('http://127.0.0.1:%d/announce' % HTTP_PORT, 0)
lt.set_piece_hashes(ct, W + '/src')
t5 = lt.bencode(ct.generate())
open(W + '/big.torrent', 'wb').write(t5)
seed(ses, t5)
time.sleep(2)
shutil.rmtree(W + '/hdd:', ignore_errors=True)
os.makedirs(W + '/hdd:')
fresh('st10')
r = subprocess.run([W + '/harness', W + '/st10', 'hdd:/dl', '60', 'port', str(OUR_PORT), 'add', W + '/big.torrent'], capture_output=True, text=True, timeout=120, cwd=W)
report(r)
check('completed', r.returncode == 0)
check('it says one was left out', 'left out: 1' in r.stdout)
check('the small file is identical', os.path.exists(W + '/hdd:/dl/Big/small.bin') and filecmp.cmp(W + '/hdd:/dl/Big/small.bin', W + '/src/Big/small.bin', shallow=False))
check('the big one was never made', not os.path.exists(W + '/hdd:/dl/Big/huge.iso'))
shutil.rmtree(W + '/hdd:', ignore_errors=True)
shutil.rmtree(W + '/src/Big')

print('11. big ISO and zip files saved in pieces')
PART = 0x1F0000
files6 = {'Game/game.iso': (9 << 20) + 123, 'Game/other.bin': 3 << 20, 'Game/pack.zip': 5 << 20,
          'Game/A very long disc image name that must be cut (Europe).iso': 4 << 20, 'Game/note.txt': 777}
t6 = make('Game', files6, 256 * 1024, ['http://127.0.0.1:%d/announce' % HTTP_PORT])
open(W + '/game.torrent', 'wb').write(t6)
peers.clear()
h6 = seed(ses, t6)
time.sleep(2)
shutil.rmtree(W + '/hdd:', ignore_errors=True)
os.makedirs(W + '/hdd:')
fresh('st11')


def split_run(*args, state='st11'):
    return subprocess.run([W + '/harness_split', W + '/' + state, 'hdd:/dl', '60', 'port', str(OUR_PORT)] + list(args),
                          capture_output=True, text=True, timeout=120, cwd=W)


def pieces_of(folder, rel):
    stem = rel.split('/')[-1]
    return sorted((n for n in os.listdir(folder) if n.startswith(stem[:20]) and n.split('.')[-1].isdigit()),
                  key=lambda n: int(n.split('.')[-1]))


def joined_ok(folder, rel):
    names = pieces_of(folder, rel)
    data = b''.join(open(folder + '/' + n, 'rb').read() for n in names)
    sizes = [os.path.getsize(folder + '/' + n) for n in names]
    want = open(W + '/src/' + rel, 'rb').read()
    return data == want and all(x == PART for x in sizes[:-1]) and len(names) == -(-len(want) // PART)


folder = W + '/hdd:/dl/Game'
r = split_run('split', 'add', W + '/game.torrent')
report(r)
check('completed', r.returncode == 0)
check('the file that is neither is left out', 'left out: 1' in r.stdout and not any(n.startswith('other') for n in os.listdir(folder)))
print('    on the drive:', sorted(os.listdir(folder)))
check('names fit 42 characters', all(len(n) <= 42 for n in os.listdir(folder)))
for rel in ('Game/game.iso', 'Game/pack.zip', 'Game/A very long disc image name that must be cut (Europe).iso'):
    parts = rel.split('/')[-1]
    if len(parts) > 42:
        rel_disk = parts[:38] + '.iso'
    names = pieces_of(folder, rel)
    long = len(parts) > 42
    if long:
        names = sorted((n for n in os.listdir(folder) if n.startswith('A very long')), key=lambda n: int(n.split('.')[-1]))
        data = b''.join(open(folder + '/' + n, 'rb').read() for n in names)
        check('long name in %d pieces is identical: %s' % (len(names), names[0]), data == open(W + '/src/' + rel, 'rb').read() and names[0].endswith('.iso.0'))
    else:
        check('%s joined is identical, %d pieces' % (rel, len(names)), joined_ok(folder, rel))
check('the small file is whole', filecmp.cmp(folder + '/note.txt', W + '/src/Game/note.txt', shallow=False))
check('no whole big file was made', not os.path.exists(folder + '/game.iso') and not os.path.exists(folder + '/pack.zip'))

# again, from the saved state alone, with the setting off: it stays split and nothing is fetched anew
ses.pause()
r = split_run()
report(r, 3)
check('after a restart it is complete without a peer', r.returncode == 0)
# a piece cut short is seen and fetched again
victim = folder + '/game.iso.1'
os.truncate(victim, 100000)
ses.resume()
peers.clear()
r = split_run()
report(r, 3)
check('a cut piece is fetched again', r.returncode == 0 and joined_ok(folder, 'Game/game.iso'))

# seeding out of the pieces
ses.remove_torrent(h6)
time.sleep(1)
peers.clear()
seeder = subprocess.Popen([W + '/harness_split', W + '/st11', 'hdd:/dl', '60', 'port', str(OUR_PORT), 'stay'], stdout=subprocess.PIPE, text=True, cwd=W)
time.sleep(3)
leech2 = session(18031)
atp = lt.add_torrent_params()
atp.ti = lt.torrent_info(lt.bdecode(t6))
shutil.rmtree(W + '/leech2', ignore_errors=True)
atp.save_path = W + '/leech2'
h = leech2.add_torrent(atp)
names6 = [atp.ti.files().file_path(i) for i in range(atp.ti.num_files())]
h.prioritize_files([0 if n.endswith(('other.bin', 'note.txt')) else 4 for n in names6])
ok = False
# (The piece the image shares with the file that was left out isn't passed on, as for any left-out file: all before it is.)
whole = len(open(W + '/src/Game/game.iso', 'rb').read()) // (256 * 1024) * 256 * 1024
for i in range(100):
    time.sleep(0.5)
    got = W + '/leech2/Game/game.iso'
    ok = os.path.exists(got) and open(got, 'rb').read(whole) == open(W + '/src/Game/game.iso', 'rb').read(whole)
    if ok:
        break
    if i % 10 == 9:
        h.force_reannounce()
check('another client got the disc image from the pieces', ok)
seeder.terminate()
seeder.wait()
r = split_run('delete')
report(r, 3)
check('removing with its files takes every piece', not os.path.exists(folder) or not os.listdir(folder))

print('12. the same torrent with splitting off')
peers.clear()
seed(ses, t6)
time.sleep(2)
shutil.rmtree(W + '/hdd:', ignore_errors=True)
os.makedirs(W + '/hdd:')
fresh('st12')
r = split_run('add', W + '/game.torrent', state='st12')
report(r, 3)
check('the big ones are left out', r.returncode == 0 and 'left out: 4' in r.stdout and sorted(os.listdir(W + '/hdd:/dl/Game')) == ['note.txt'])
r = split_run('split', 'reselect', '11111', state='st12')
report(r, 3)
check('chosen again with splitting on, they come in pieces', r.returncode == 0 and joined_ok(W + '/hdd:/dl/Game', 'Game/game.iso'))
shutil.rmtree(W + '/hdd:', ignore_errors=True)

print('announces:', sorted({(a[0], a[2]) for a in announces}, key=str))
print('FAILURES:', failures)
