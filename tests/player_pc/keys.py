"""How far apart a video's key pictures are, the places it can be jumped to."""
import subprocess
import sys

out = subprocess.run(['ffprobe', '-v', 'error', '-select_streams', 'v:0', '-show_entries', 'packet=pts_time,flags',
                      '-of', 'csv=p=0', sys.argv[1]], capture_output=True, text=True).stdout
keys = sorted(float(l.split(',')[0]) for l in out.splitlines() if 'K' in l.split(',')[-1] and l[0] != 'N')
gaps = [b - a for a, b in zip(keys, keys[1:])]
print('%d key pictures over %.0f s: gaps average %.1f s, longest %.1f; under 2 s: %d, 2 to 5 s: %d, over 5 s: %d' % (
    len(keys), keys[-1], sum(gaps) / len(gaps), max(gaps), sum(g < 2 for g in gaps), sum(2 <= g < 5 for g in gaps),
    sum(g >= 5 for g in gaps)))
