import os, re, shutil, subprocess, zipfile, glob
from PIL import Image, ImageDraw, ImageFont

S = '/tmp/metrodash-work'
W = '/root/uitest'
shutil.rmtree(W, ignore_errors=True)
os.makedirs(W)
for f in os.listdir(S + '/dash'):
    if f.endswith(('.c', '.h')):
        shutil.copy(S + '/dash/' + f, W)
shutil.copytree(S + '/dash/zlib', W + '/zlib')
shutil.copy(S + '/uitest/ui.c', W)
main = open(S + '/dash/main.c', errors='replace').read().replace('\r\n', '\n')
a = main.index("// The flyout menu's title bar")
hints_from = main.index('// ---- the button hints')
open(W + '/hints.inc', 'w').write(main[hints_from:main.index('static bool install_busy(void);', hints_from)])
open(W + '/flyout.inc', 'w').write(main[a:main.index('// ---- what would end an install in progress', a)])
os.chdir(W)
subprocess.run('cd zlib && gcc -O1 -w -c adler32.c crc32.c inflate.c inftrees.c inffast.c zutil.c', shell=True, check=True)
subprocess.run('gcc -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -DFSX_POSIX -w ui.c fileops.c zipiso.c tweb.c torrent.c fsx.c qr.c '
               '-x none zlib/*.o -o ui -lpthread -lm', shell=True, check=True)


def sample():
    shutil.rmtree('hdd:', ignore_errors=True)
    shutil.rmtree('game:', ignore_errors=True)
    os.makedirs('game:')
    for d in ('Backup_GTAV_DLC', 'Cache', 'Content', 'Downloads', 'PeerPressure', 'xsdk'):
        os.makedirs('hdd:/' + d)
    open('hdd:/launch.ini', 'w').write('[Paths]\n')
    with zipfile.ZipFile('hdd:/Downloads/stuff.zip', 'w') as z:
        z.writestr('inside.txt', 'hello')
    shutil.copy('/root/ttest/big.torrent', 'hdd:/Downloads/big.torrent')
    shutil.copy('/root/ttest/pack.torrent', 'hdd:/Downloads/pack.torrent')
    open('hdd:/Downloads/My game backup.iso', 'wb').truncate(7 << 20)
    open('hdd:/Downloads/notes.txt', 'w').write('line\n' * 40)
    shutil.copy('/root/ttest/big.torrent', 'hdd:/Downloads/A very long torrent name that goes on (Europe) v2 END.torrent')


failures = 0
for theme in ([], ['light']):
    sample()
    r = subprocess.run(['./ui'] + theme, capture_output=True, text=True, timeout=300)
    print(theme or 'dark', 'exit', r.returncode)
    print(r.stdout)
    bad = [l for l in r.stderr.split('\n') if 'ERROR' in l or 'runtime error' in l or 'SUMMARY' in l]
    if bad or r.returncode:
        print(r.stderr[-5000:])
        failures += 1

# ---- pictures
text = open(S + '/dash/icons_data.c').read()
body = re.sub(r'/\*.*?\*/', '', text[text.index('= {') + 3:])
nums = [int(v) for v in re.findall(r'\d+', body)]
cell = 88 * 88 * 4
icons = [Image.frombytes('RGBA', (88, 88), bytes(nums[i * cell:(i + 1) * cell])) for i in range(len(nums) // cell)]
fonts = glob.glob('/usr/share/fonts/**/DejaVuSans.ttf', recursive=True) + glob.glob('/mnt/c/Windows/Fonts/segoeui.ttf')
path = '/mnt/c/Windows/Fonts/segoeui.ttf' if os.path.exists('/mnt/c/Windows/Fonts/segoeui.ttf') else fonts[0]
sizes = {0: (ImageFont.truetype(path, 16), 0), 1: (ImageFont.truetype(path, 28), 2), 2: (ImageFont.truetype(path, 34), 0), 3: (ImageFont.truetype(path, 46), 0)}


def rgba(c):
    c = int(c)
    return (c >> 16 & 255, c >> 8 & 255, c & 255, c >> 24 & 255)


os.makedirs(S + '/uitest/shots', exist_ok=True)
for f in glob.glob('*.draw'):
    img = Image.new('RGBA', (1280, 720), (24, 29, 38, 255))
    clip = None
    for line in open(f, errors='replace'):
        k, rest = line[0], line[2:].rstrip('\n')
        if k == 'C':
            x, y, w, h = map(int, rest.split())
            clip = (x, y, x + w, y + h)
            continue
        if k == 'E':
            clip = None
            continue
        layer = Image.new('RGBA', img.size, (0, 0, 0, 0))
        d = ImageDraw.Draw(layer)
        if k == 'R':
            x, y, w, h, c = rest.split()
            x, y, w, h = map(int, (x, y, w, h))
            d.rectangle((x, y, x + w - 1, y + h - 1), fill=rgba(c))
        elif k == 'T':
            x, y, font, c, t = rest.split(' ', 4)
            face, dy = sizes[int(font)]
            d.text((int(x), int(y) + dy), t, font=face, fill=rgba(c))
        elif k == 'S':
            x, y, font, scale, c, t = rest.split(' ', 5)
            base = sizes[int(font)][0]
            face = ImageFont.truetype(path, max(6, round(base.size * float(scale))))
            d.text((int(x), int(y)), t, font=face, fill=rgba(c), anchor='ls')
        elif k == 'I':
            i, x, y, w, h, c = map(int, rest.split())
            tint = rgba(c)
            pic = icons[i].resize((max(1, w * 88 // 64), max(1, h * 88 // 64)))
            bands = [b.point(lambda v, m=m: v * m // 255) for b, m in zip(pic.split(), tint)]
            layer.paste(Image.merge('RGBA', bands), (x - 12 * w // 64, y - 12 * h // 64))
        else:
            x, y, p = rest.split()
            d.arc((int(x) - 19, int(y) - 19, int(x) + 19, int(y) + 19), -90, -90 + 360 * float(p), fill=(122, 193, 67, 255), width=4)
        if clip:
            cut = Image.new('RGBA', img.size, (0, 0, 0, 0))
            cut.paste(layer.crop(clip), clip[:2])
            layer = cut
        img = Image.alpha_composite(img, layer)
    img.convert('RGB').save(S + '/uitest/shots/' + f[:-5] + '.png')

# a contact sheet of each theme
for theme in ('dark', 'light'):
    files = sorted(glob.glob(S + '/uitest/shots/%s_*.png' % theme), key=lambda p: int(re.search(r'_(\d+)', os.path.basename(p)).group(1)))
    sheet = Image.new('RGB', (1280, 360 * ((len(files) + 1) // 2)), (255, 0, 255))
    for i, p in enumerate(files):
        sheet.paste(Image.open(p).resize((636, 358)), (i % 2 * 642, i // 2 * 360))
    sheet.save(S + '/uitest/shots/sheet_%s.png' % theme)
    print(theme, len(files), 'pictures')
print('FAILURES:', failures)
