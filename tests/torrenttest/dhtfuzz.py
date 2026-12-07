# A DHT node that answers with rubbish: the client has to live through it.
import random, socket, subprocess, threading, os, shutil, libtorrent as lt
W = '/root/ttest'
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(('127.0.0.1', 18050))
count = [0]
def serve():
    random.seed(3)
    while True:
        d, a = s.recvfrom(2048)
        t = d[d.find(b'1:t2:') + 5:][:2]
        good = lt.bencode({b't': t, b'y': b'r', b'r': {b'id': os.urandom(20), b'token': os.urandom(random.randrange(60)),
            b'nodes': (os.urandom(20) + socket.inet_aton('127.0.0.1') + (18050).to_bytes(2, 'big')) * random.randrange(8) + os.urandom(random.randrange(30)),
            b'values': [os.urandom(random.randrange(10)) for _ in range(random.randrange(5))]}})
        for _ in range(40):
            m = bytearray(good)
            for k in range(random.randrange(6)):
                m[random.randrange(len(m))] = random.randrange(256)
            s.sendto(bytes(m[:random.randrange(1, len(m) + 1)] if random.random() < 0.3 else m), a)
            count[0] += 1
        s.sendto(good, a)
threading.Thread(target=serve, daemon=True).start()
for d in ('dl6', 'st6'):
    shutil.rmtree(W + '/' + d, ignore_errors=True)
    os.makedirs(W + '/' + d)
r = subprocess.run([W + '/harness', W + '/st6', W + '/dl6', '40', 'port', '18060', 'magnet',
    'magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567', 'dht', '127.0.0.1', '18050'], capture_output=True, text=True, timeout=90)
print('sent', count[0], 'damaged answers; errors:', r.stderr[:3000] or 'none', '; exit', r.returncode)
