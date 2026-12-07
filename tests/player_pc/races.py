"""The thread checker's reports, sorted: those where both sides' innermost frame of ours is the player or the harness
are ours to answer for; those inside FFmpeg, built without the checker, which can't see its atomics, are listed apart."""
import re
import sys

reports = open(sys.argv[1], errors='replace').read().split('WARNING: ThreadSanitizer: ')[1:]
kinds = {}
for report in reports:
    body = report.split('SUMMARY:')[0]
    # the two accesses: the blocks that start "Write of", "Read of", "Previous write", "Previous read", "Atomic"
    blocks = re.split(r'\n  (?=\S)', '\n' + body)
    access = [b for b in blocks if re.match(r'\s*(Previous )?([Aa]tomic )?([Ww]rite|[Rr]ead) of', b)]
    sides = []
    for block in access:
        frames = re.findall(r'#\d+ (\S+) (\S+?):(\d+)', block)
        # the first frame that isn't the checker's own interception
        where = next(((f, p.split('/')[-1], n) for f, p, n in frames if 'sanitizer' not in p), ('?', '?', '0'))
        sides.append('%s %s:%s' % where)
    key = (report.split('(')[0].strip(), tuple(sides))
    kinds[key] = kinds.get(key, 0) + 1


def ours(sides):
    return any('player.c' in s or 'harness.c' in s or 'fsx.c' in s for s in sides)


mine = [(k, n) for k, n in kinds.items() if ours(k[1])]
theirs = [(k, n) for k, n in kinds.items() if not ours(k[1])]
print('%d reports: %d kinds touch our own accesses, %d are between FFmpeg\'s own' % (len(reports), len(mine), len(theirs)))
for (what, sides), n in sorted(mine, key=lambda x: -x[1]):
    print('OURS %3d  %s: %s' % (n, what, '  <>  '.join(sides)))
for (what, sides), n in sorted(theirs, key=lambda x: -x[1])[:14]:
    print('ffmpeg %3d  %s: %s' % (n, what, '  <>  '.join(sides)))
