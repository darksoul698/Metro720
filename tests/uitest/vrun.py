"""Builds and runs the video screen's PC test (vbody.c), then draws what each shot put on the screen."""
import os, re, shutil, subprocess, glob, sys
from PIL import Image, ImageDraw, ImageFont

S = '/tmp/metrodash-work'
W = '/root/vtest'
shutil.rmtree(W, ignore_errors=True)
os.makedirs(W)
for f in os.listdir(S + '/dash'):
    if f.endswith(('.c', '.h')):
        shutil.copy(S + '/dash/' + f, W)
shutil.copytree(S + '/dash/zlib', W + '/zlib')
# the player's header without FFmpeg's
player = open(S + '/player/player.h').read().replace('#include <libavutil/frame.h>', '').replace(
    'bool (*store)(void *context, int slot, const AVFrame *frame, char *why, size_t why_bytes);',
    'bool (*store)(void *context, int slot, const void *frame, char *why, size_t why_bytes);')
open(W + '/player.h', 'w').write(player)
main = open(S + '/dash/main.c', errors='replace').read().replace('\r\n', '\n')
a = main.index("// The flyout menu's title bar")
hints_from = main.index('// ---- the button hints')
open(W + '/hints.inc', 'w').write(main[hints_from:main.index('static bool install_busy(void);', hints_from)])
open(W + '/flyout.inc', 'w').write(main[a:main.index('// ---- what would end an install in progress', a)])
ui = open(S + '/uitest/ui.c').read()
cut = ui.index('#include "apps_ui.h"')
pre = ui[:cut]
pre = pre.replace('typedef struct { uint16_t buttons; } INPUT_GAMEPAD;', 'typedef struct { uint32_t buttons; int16_t thumb_lx; } INPUT_GAMEPAD;')
pre = pre.replace('INPUT_GAMEPAD_A = 0x1000,', 'INPUT_GAMEPAD_DPAD_UP = 1, INPUT_GAMEPAD_DPAD_DOWN = 2, INPUT_GAMEPAD_DPAD_LEFT = 4, INPUT_GAMEPAD_DPAD_RIGHT = 8, STICK_DEADZONE = 16000, INPUT_GAMEPAD_A = 0x1000,')
# the explorer's own stand-ins need the video's two
body = open(S + '/uitest/vbody.c').read()
src = pre + '#include "apps_ui.h"\n#include "video.h"\n' + body
open(W + '/vtest.c', 'w').write(src)
os.chdir(W)
subprocess.run('cd zlib && gcc -O1 -w -c adler32.c crc32.c inflate.c inftrees.c inffast.c zutil.c', shell=True, check=True)
r = subprocess.run('gcc -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -DFSX_POSIX -Wall -Wextra -Wno-unused-parameter '
                   '-Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable -Wno-sign-compare vtest.c fileops.c zipiso.c tweb.c torrent.c fsx.c qr.c '
                   '-x none zlib/*.o -o vtest -lpthread -lm', shell=True, capture_output=True, text=True)
print(r.stderr[-6000:])
if r.returncode:
    sys.exit(1)
os.makedirs('hdd:', exist_ok=True)
r = subprocess.run(['./vtest'], capture_output=True, text=True, timeout=300)
print(r.stdout[-6000:])
bad = [l for l in r.stderr.split('\n') if 'ERROR' in l or 'runtime error' in l or 'SUMMARY' in l]
if bad or r.returncode:
    print(r.stderr[-5000:])

# ---- pictures: the same drawing as run.py's
code = open(S + '/uitest/run.py').read()
start = code.index('# ---- pictures')
end = code.index('# a contact sheet')
exec(compile(code[start:end], 'run.py', 'exec'))
print('pictures done')
