"""Leaving files out of a download and deleting them, and how much of each file is had."""
import os, shutil, socket, struct, subprocess, threading, time, random
import libtorrent as lt
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import unquote_to_bytes

W = '/root/ttest'
HTTP_PORT, SEED_PORT, OUR_PORT = 18100, 18110, 18120
peers = {}


class Tracker(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        q = dict(kv.split('=', 1) for kv in self.path.split('?', 1)[1].split('&'))
        h, port = unquote_to_bytes(q['info_hash']), int(q['port'])
        others = [p for p in peers.get(h, ()) if p != port]
        peers.setdefault(h, set()).add(port)
        body = lt.bencode({'interval': 60, 'peers': b''.join(socket.inet_aton('127.0.0.1') + struct.pack('>H', p) for p in others)})
        self.send_response(200)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


threading.Thread(target=ThreadingHTTPServer(('127.0.0.1', HTTP_PORT), Tracker).serve_forever, daemon=True).start()
ses = lt.session({'listen_interfaces': '127.0.0.1:%d' % SEED_PORT, 'enable_dht': False, 'enable_lsd': False,
                  'enable_upnp': False, 'enable_natpmp': False, 'enable_outgoing_utp': False, 'enable_incoming_utp': False,
                  'allow_multiple_connections_per_ip': True})
failures = 0


def check(label, ok):
    global failures
    print('    ->', 'ok ' if ok else 'FAILED ', label)
    failures += not ok


# in the order the torrent lists them
files = {'Show/A/one.bin': 2 << 20, 'Show/A/sub/two.bin': 2 << 20, 'Show/B/three.bin': 1 << 20, 'Show/four.txt': 3000}
names = list(files)
random.seed(9)
shutil.rmtree(W + '/srcd', ignore_errors=True)
for rel, size in files.items():
    p = os.path.join(W + '/srcd', rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    open(p, 'wb').write(random.randbytes(size))
fs = lt.file_storage()
for rel, size in files.items():
    fs.add_file(rel, size)
ct = lt.create_torrent(fs, 64 * 1024, lt.create_torrent.v1_only)
ct.add_tracker('http://127.0.0.1:%d/announce' % HTTP_PORT, 0)
lt.set_piece_hashes(ct, W + '/srcd')
data = lt.bencode(ct.generate())
open(W + '/show.torrent', 'wb').write(data)
atp = lt.add_torrent_params()
atp.ti = lt.torrent_info(lt.bdecode(data))
atp.save_path = W + '/srcd'
atp.flags |= lt.torrent_flags.seed_mode
ses.add_torrent(atp)
time.sleep(1)


def run(label, *args):
    for d in ('dls', 'sts'):
        shutil.rmtree(W + '/' + d, ignore_errors=True)
        os.makedirs(W + '/' + d)
    r = subprocess.run([W + '/harness', W + '/sts', W + '/dls', '60', 'port', str(OUR_PORT), 'add', W + '/show.torrent'] + list(args),
                       capture_output=True, text=True, timeout=150)
    print(label)
    print('   ', '\n    '.join(r.stdout.strip().split('\n')[-5:]))
    if r.stderr.strip():
        print('    STDERR', r.stderr[:3000])
        check('no sanitizer report', False)
    return r


def there(rel):
    return os.path.exists(os.path.join(W + '/dls', rel))


print('1. progress of each file when all is downloaded')
r = run('progress', 'watch')
nums = [l for l in r.stdout.split('\n') if l.startswith('files ')]
check('every file reads as whole', bool(nums) and all(a == b for a, b in (p.split('/') for p in nums[0].split(':')[1].split())) if nums else False)

print('2. one file left out and deleted, another left out and kept')
r = run('drop', 'drop', '0111', '1000')
check('the file taken off is gone', not there('Show/A/one.bin'))
check('the others are there', there('Show/A/sub/two.bin') and there('Show/B/three.bin') and there('Show/four.txt'))
check('a folder with something in it stays', os.path.isdir(W + '/dls/Show/A'))

print('3. every file of a folder left out and deleted: the folder goes with them')
r = run('drop folder', 'drop', '0011', '1100')
check('both files of A are gone', not there('Show/A/one.bin') and not there('Show/A/sub/two.bin'))
check('A and its sub folder are gone', not os.path.exists(W + '/dls/Show/A'))
check('B and the text file are there', there('Show/B/three.bin') and there('Show/four.txt'))
check('the download goes on with what is left', 'after the new choice: ' in r.stdout and ('seeding' in r.stdout or 'finished' in r.stdout))

print('4. left out and kept: nothing is deleted')
r = run('drop keep', 'drop', '0011', '0000')
check('all the files are still there', all(there(n) for n in names))

print('FAILURES:', failures)
