# An icon of its own for every action in the menus, and the file list's slide kept inside its panel.
import re, shutil
from pathlib import Path
from PIL import Image, ImageDraw

S = Path('/tmp/metrodash-work')
D = S / 'dash'
CELL, K = 88, 8
W = 5          # line width, in the 64 units an icon is drawn in


def canvas():
    img = Image.new('L', (64 * K, 64 * K), 0)
    return img, ImageDraw.Draw(img)


def p(*v):
    return [c * K for c in v]


def line(d, pts, w=W, fill=255):
    pts = [(x * K, y * K) for x, y in pts]
    d.line(pts, fill=fill, width=int(w * K), joint='curve')
    r = w * K / 2
    for x, y in pts:
        d.ellipse((x - r, y - r, x + r, y + r), fill=fill)


def box(d, x0, y0, x1, y1, w=W, radius=5, fill=None):
    d.rounded_rectangle(p(x0, y0, x1, y1), radius=radius * K, outline=255, width=int(w * K), fill=fill)


def ring(d, cx, cy, r, w=W):
    d.ellipse(p(cx - r, cy - r, cx + r, cy + r), outline=255, width=int(w * K))


def folder(d):
    # a folder's outline: the tab, then the body
    line(d, [(8, 50), (8, 14), (24, 14), (30, 21), (56, 21), (56, 50), (8, 50)])


def copy(d):
    box(d, 8, 8, 40, 42)
    d.rounded_rectangle(p(21, 20, 59, 61), radius=7 * K, fill=0)
    box(d, 24, 23, 56, 57)


def cut(d):
    ring(d, 16, 48, 9)
    ring(d, 48, 48, 9)
    line(d, [(21, 41), (47, 8)])
    line(d, [(43, 41), (17, 8)])


def paste(d):
    box(d, 12, 12, 52, 59)
    d.rounded_rectangle(p(22, 5, 42, 20), radius=4 * K, fill=255)
    line(d, [(22, 33), (42, 33)], 4)
    line(d, [(22, 45), (36, 45)], 4)


def newtab(d):
    box(d, 8, 11, 56, 53)
    line(d, [(8, 23), (56, 23)])
    line(d, [(32, 30), (32, 46)])
    line(d, [(24, 38), (40, 38)])


def rename(d):
    # a pencil
    line(d, [(13, 51), (17, 38), (43, 12), (52, 21), (26, 47), (13, 51)])
    line(d, [(37, 18), (46, 27)])
    line(d, [(34, 56), (55, 56)], 4)


def newfolder(d):
    folder(d)
    line(d, [(32, 28), (32, 43)])
    line(d, [(24.5, 35.5), (39.5, 35.5)])


def extract(d):
    # an open box, an arrow coming up out of it
    line(d, [(10, 33), (10, 55), (54, 55), (54, 33)])
    line(d, [(32, 42), (32, 10)])
    line(d, [(21, 20), (32, 9), (43, 20)])


def saveto(d):
    folder(d)
    line(d, [(32, 26), (32, 43)])
    line(d, [(25, 37), (32, 44), (39, 37)])


def info(d):
    ring(d, 32, 32, 25)
    d.ellipse(p(28, 15, 36, 23), fill=255)
    line(d, [(32, 30), (32, 46)], 7)


def closetab(d):
    box(d, 8, 11, 56, 53)
    line(d, [(8, 23), (56, 23)])
    line(d, [(24, 30), (40, 46)])
    line(d, [(40, 30), (24, 46)])


def pause(d):
    d.rounded_rectangle(p(16, 11, 27, 53), radius=3 * K, fill=255)
    d.rounded_rectangle(p(37, 11, 48, 53), radius=3 * K, fill=255)


def play(d):
    d.polygon([(18 * K, 10 * K), (54 * K, 32 * K), (18 * K, 54 * K)], fill=255)


def remove(d):
    ring(d, 32, 32, 25)
    line(d, [(20, 32), (44, 32)], 6)


def checklist(d):
    for y in (14, 32, 50):
        line(d, [(8, y), (13, y + 4), (22, y - 6)], 4.5)
        line(d, [(31, y), (56, y)])


ICONS = [('COPY', copy), ('CUT', cut), ('PASTE', paste), ('NEWTAB', newtab), ('RENAME', rename), ('NEWFOLDER', newfolder),
         ('EXTRACT', extract), ('SAVETO', saveto), ('INFO', info), ('CLOSETAB', closetab), ('PAUSE', pause), ('PLAY', play),
         ('REMOVE', remove), ('CHECKLIST', checklist)]

c_path, h_path, f_path = D / 'icons_data.c', D / 'icons_data.h', D / 'font.h'
text, header, names = c_path.read_text(), h_path.read_text(), f_path.read_text()
assert 'ICON_DATA_COUNT = 28' in header and '\tICON_START,\n' in names
sheet = Image.new('RGBA', (CELL * 7, CELL * 2), (40, 48, 60, 255))
added = []
for n, (name, draw) in enumerate(ICONS):
    img, d = canvas()
    draw(d)
    out = Image.new('RGBA', (64, 64), (255, 255, 255, 0))
    out.putalpha(img.resize((64, 64), Image.LANCZOS))
    cell = Image.new('RGBA', (CELL, CELL), (255, 255, 255, 0))
    cell.paste(out, ((CELL - 64) // 2, (CELL - 64) // 2))
    data = cell.tobytes()
    lines = ['\t/* %s */ {' % name.lower()]
    for i in range(0, len(data), 24):
        lines.append('\t\t' + ','.join(str(b) for b in data[i:i + 24]) + ',')
    lines.append('\t},')
    added.append('\n'.join(lines))
    sheet.alpha_composite(cell, (CELL * (n % 7), CELL * (n // 7)))
end = text.rindex('};')
c_path.write_text(text[:end] + '\n'.join(added) + '\n' + text[end:])
h_path.write_text(header.replace('ICON_DATA_COUNT = 28', 'ICON_DATA_COUNT = %d' % (28 + len(ICONS))))
f_path.write_text(names.replace('\tICON_START,\n', '\tICON_START,\n' + ''.join('\tICON_%s,\n' % n for n, _ in ICONS), 1))
sheet.convert('RGB').resize((CELL * 14, CELL * 4)).save(S / 'action_icons_preview.png')

# ---- the menus use them; the list slides inside its panel
P = D / 'apps_ui.h'
raw = P.read_bytes().decode('utf-8', 'surrogateescape')
crlf = '\r\n' in raw
s = raw.replace('\r\n', '\n')


def rep(old, new):
    global s
    assert s.count(old) == 1, ('count %d: ' % s.count(old)) + old[:100]
    s = s.replace(old, new)


a = s.index('static int apps_option_icon(int what)\n{')
b = s.index('// The rows of a menu, as the dashboard\'s flyout takes them.', a)
s = s[:a] + '''static int apps_option_icon(int what)
{
	static const struct {
		int what, icon;
	} icons[] = { { DO_COPY, ICON_COPY }, { DO_CUT, ICON_CUT }, { DO_PASTE, ICON_PASTE }, { DO_NEW_TAB, ICON_NEWTAB },
		{ DO_RENAME, ICON_RENAME }, { DO_NEW_FOLDER, ICON_NEWFOLDER }, { DO_INSTALL, ICON_INSTALL }, { DO_EXTRACT, ICON_EXTRACT },
		{ DO_SAVE_HERE, ICON_SAVETO }, { DO_DELETE, ICON_TRASH }, { DO_PROPERTIES, ICON_INFO }, { DO_CLOSE_TAB, ICON_CLOSETAB },
		{ DO_PAUSE, ICON_PAUSE }, { DO_RESUME, ICON_PLAY }, { DO_REMOVE, ICON_REMOVE }, { DO_REMOVE_FILES, ICON_TRASH },
		{ DO_SHOW_FOLDER, ICON_FOLDER }, { DO_CHOOSE_FILES, ICON_CHECKLIST } };
	for (size_t i = 0; i < sizeof icons / sizeof icons[0]; i++)
		if (icons[i].what == what)
			return icons[i].icon;
	return ICON_ALBUMS;
}

''' + s[b:]
rep('		fly_set(&out[0], yes[p->what], "", "", 0, p->what == ASK_RUN ? ICON_CHECK : ICON_TRASH);',
    '''		fly_set(&out[0], yes[p->what], "", "", 0,
			p->what == ASK_RUN ? ICON_PLAY : p->what == ASK_REMOVE ? ICON_REMOVE : ICON_TRASH);''')
rep('	const SlideKeep keep = slide_begin(&anim.fm_slide, 70.0f);\n', '''	// Cut to the list's own panel, so that nothing sliding goes over the drives or past the edge.
	clip_begin(cx + g_dx, LIST_Y + g_dy, cw, FM_ROWS * ROW);
	const SlideKeep keep = slide_begin(&anim.fm_slide, 70.0f);
''')
rep('		txt(cx + 20, LIST_Y + 14, 1, k.dim, fm_unreadable ? "This folder can\'t be read." : "This folder is empty.");\n	slide_end(keep);\n',
    '		txt(cx + 20, LIST_Y + 14, 1, k.dim, fm_unreadable ? "This folder can\'t be read." : "This folder is empty.");\n	slide_end(keep);\n	clip_end();\n')
if crlf:
    s = s.replace('\n', '\r\n')
P.write_bytes(s.encode('utf-8', 'surrogateescape'))

# the PC test cuts too, so that its pictures show it
U = S / 'uitest/ui.c'
s = U.read_text(encoding='utf-8').replace('\r\n', '\n')
if 'static void clip_begin' not in s:
    rep('#include "apps_ui.h"\n', '''static void clip_begin(int32_t x, int32_t y, int32_t w, int32_t h) { if (out) fprintf(out, "C %d %d %d %d\\n", x, y, w, h); }
static void clip_end(void) { if (out) fprintf(out, "E\\n"); }
#include "apps_ui.h"
''')
    rep('	press(INPUT_GAMEPAD_A);\n	frames(30, 0, SHOT("2folder"));', '''	press(INPUT_GAMEPAD_A);
	frames(1, 0, SHOT("2sliding"));
	frames(30, 0, SHOT("2folder"));''')
    U.write_text(s, encoding='utf-8', newline='\n')
R = S / 'uitest/run.py'
s = R.read_text(encoding='utf-8').replace('\r\n', '\n')
if "k == 'C'" not in s:
    rep("    for line in open(f, errors='replace'):\n        k, rest = line[0], line[2:].rstrip('\\n')\n",
        """    clip = None
    for line in open(f, errors='replace'):
        k, rest = line[0], line[2:].rstrip('\\n')
        if k == 'C':
            x, y, w, h = map(int, rest.split())
            clip = (x, y, x + w, y + h)
            continue
        if k == 'E':
            clip = None
            continue
""")
    rep('        img = Image.alpha_composite(img, layer)\n', '''        if clip:
            cut = Image.new('RGBA', img.size, (0, 0, 0, 0))
            cut.paste(layer.crop(clip), clip[:2])
            layer = cut
        img = Image.alpha_composite(img, layer)
''')
    R.write_text(s, encoding='utf-8', newline='\n')
print('ok')
