S = '/tmp/metrodash-work'
# the helpers of clash.py
exec(open(S + '/torrenttest/clash.py').read().split('\nfor label, split, sizes in (')[0])

clean()
a = torrent('kept1', {'Pack/game.iso': 5 << 20})
b = torrent('kept2', {'Pack/game.iso': 3 << 20})
print(a['hash'], b['hash'])
start_seed(a)
run('harness_split', 'ca', 'add', a['path'], 'remove')
start_seed(b)


def show():
    for h in ses.get_torrents():
        st = h.status()
        print('  seeder', str(h.info_hash())[:8], st.state, st.paused, st.num_pieces, repr(st.errc.message()), st.num_peers)
    print('  tracker', {k.hex()[:8]: v for k, v in peers.items()})


show()
r = run('harness_split', 'ca', 'add', b['path'], 'target', b['hash'], seconds=12)
print(r.returncode)
show()
print(sorted(os.listdir(W + '/ca')))
