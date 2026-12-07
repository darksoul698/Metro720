"""Pictures of the settings pages and the tab titles, from main.c's own drawing code with stand-ins for the rest."""
import glob, os, re, shutil, subprocess, sys

from PIL import Image, ImageDraw, ImageFont

S = '/tmp/metrodash-work'
W = '/root/uitest2'
shutil.rmtree(W, ignore_errors=True)
os.makedirs(W)
for f in os.listdir(S + '/dash'):
    if f.endswith(('.c', '.h')):
        shutil.copy(S + '/dash/' + f, W)
main = open(S + '/dash/main.c', errors='replace').read().replace('\r\n', '\n')
ui = open(S + '/uitest/ui.c', errors='replace').read().replace('\r\n', '\n')


def between(text, start, end):
    a = text.index(start)
    return text[a:text.index(end, a)]


# the stand-ins of the other test, up to the installer's queue
stubs = ui[:ui.index("// the installer's queue")]
# the real code
lines = between(main, '// The size the lines of text drawn with draw_line', '// Each settings page keeps its own scroll')
lines = lines.replace('static float text_zoom', 'static float text_zoom')
token = between(main, '// Text with {A}, {B}, {X} and {Y} in it stands', '// The size the lines of text drawn with draw_line')
titles = between(main, '// The section titles in one strip', 'static void draw_header(')
page = between(main, "// A settings tile's page: the list of its rows", 'static void settings_scroll_reset(void)')
hints = between(main, '// ---- the button hints', 'static bool install_busy(void);')
flyitem = between(ui, 'typedef struct { char label[40]', 'enum { TORRENT_PAGE = 28 };')
clips = between(ui, 'static bool clip_on, clip_empty;', '// main.c')

page = page.replace('theme.desc_top', '0xFF7A8384u').replace('theme.desc_bottom', '0xFF626A6Bu')
# widths about those of the face the pictures are drawn in: 16, 28 and 46 pixels, 0.48 of the size a character
stubs = stubs.replace('(float)strlen(t) * 8.0f * scale', '(float)strlen(t) * (font == FONT_TITLE ? 22.0f : font == FONT_MEDIUM ? 13.4f : 7.7f) * scale')
stubs = stubs.replace('(font == FONT_SMALL ? 9 : font == FONT_TITLE ? 26 : 16)', '(font == FONT_SMALL ? 7.7 : font == FONT_TITLE ? 22 : 13.4)')
program = stubs + flyitem + clips + r'''
#include "hints.inc"
enum { FLY_MAX = 72, SETTING_ROWS = 6, PAGES = 32, TAB_COUNT = 6 };
enum { BUTTONS_PAGE = 24, VOLUME_PAGE = 25, HIDE_PAGE = 26, PAD_PAGE = 27, TORRENT_PAGE = 28, LIGHT_COLOUR_PAGE = 29, LIGHT_LEVEL_PAGE = 30, WARN_PAGE = 31 };
static const char *const setting_labels[SETTING_ROWS] = { "Controller", "Connections", "Sound", "Customization", "Library", "Dashboard" };
static float scroll_rows_of[PAGES], scroll_target_of[PAGES];
static int flyout = 0;
static uint32_t fly_sel, guard_back_sel;
static bool ui_pad_connected, ui_confirming, fly_drawing_page;
#define COLOR_ROW_BG (theme.row_bg)
static int fly_items(int page, FlyItem *out, bool pad, bool confirming);
''' + token + lines + titles + page + r'''
static int fly_items(int page, FlyItem *out, bool pad, bool confirming)
{
	(void)pad; (void)confirming;
	if (page == 0) {
		fly_set(&out[0], "USB controller driver", "On", "Lets the console use a DualShock 4 or DualSense on a USB cable.", 0, ICON_CONTROLLER);
		fly_set(&out[1], "Controller 1", "Connected", "The controller that is connected.", 0, ICON_CONTROLLER);
		fly_set(&out[2], "Button style", "Xbox", "Which symbols the hints show: Xbox's A, B, X and Y, or a DualShock's.", 0, ICON_CONTROLLER);
		fly_set(&out[3], "Controller test", "", "Press every button to see it light on a drawing of the controller, and move the sticks.", 0, ICON_CONTROLLER);
		fly_set(&out[4], "DualSense (Wireless)", "\x01", "A controller's own settings: its light, its speaker.", 0, ICON_CONTROLLER);
	} else if (page == 3) {
		fly_set(&out[0], "Presets", "Custom", "Colours for the whole dashboard in one go.", 0, ICON_PALETTE);
		fly_set(&out[1], "Tile colour", "Green", "The colour of the selection and the bars.", 0, ICON_PALETTE);
		fly_set(&out[2], "Background", "Soft glow", "What is behind the tiles.", 0, ICON_IMAGE);
	} else {
		for (int i = 0; i < 13; i++) {
			char label[40], value[32];
			snprintf(label, sizeof label, "A setting number %d", i + 1);
			snprintf(value, sizeof value, i % 2 ? "On" : "Off");
			fly_set(&out[i], label, value, "What this setting does, written out in a sentence or two so that the grey panel on the right has something to wrap: {A} changes it.", 0, ICON_SERVER);
		}
		return 13;
	}
	return page == 0 ? 5 : 3;
}
static void shot(const char *name, void (*draw)(void))
{
	char path[64];
	snprintf(path, sizeof path, "%s.draw", name);
	out = fopen(path, "w");
	rect(0, 0, 1280, 720, theme.bg | 0xFF000000u);
	draw();
	fclose(out);
	out = NULL;
}
static int current_page;
static uint32_t from_tab, to_tab;
static float eased;
static void draw_page_shot(void)
{
	g_alpha = 1.0f;
	g_dx = g_dy = 0;
	draw_titles(setting_labels, SETTING_ROWS, from_tab, to_tab, eased);
	txt(1160, 54, 1, theme.text, "23:10");
	draw_settings_page_for(current_page, 0xFFFFFFFFu);
	static const Hint tabs[] = { { ICON_A, false, "Select" }, { ICON_B, false, "Back" }, { ICON_LB, true, "Tabs" } };
	hints_show(tabs, 3);
	hints_draw();
}
int main(void)
{
	theme = (Theme){ 0xFF181D26, 0xFFF2F4F7, 0xFFA9B2BE, 0xFF808A98, 0xFF242C38, 0xFFE9EDF1, 0xFF303A48 };
	accent_color = 0xFF7AC143;
	for (int page = 0; page < 6; page += 3) {
		current_page = page;
		fly_sel = page == 0 ? 2 : 0;
		from_tab = to_tab = (uint32_t)page;
		eased = 1.0f;
		char name[32];
		snprintf(name, sizeof name, "dark_s%d", page);
		shot(name, draw_page_shot);
	}
	current_page = 4;
	fly_sel = 9;
	scroll_rows_of[4] = scroll_target_of[4] = 4.0f;
	from_tab = to_tab = 4;
	shot("dark_s4scrolled", draw_page_shot);
	current_page = 1;
	from_tab = 0; to_tab = 1; eased = 0.5f;
	shot("dark_s1half", draw_page_shot);
	return 0;
}
'''
open(W + '/settings_ui.c', 'w').write(program)
open(W + '/hints.inc', 'w').write(hints)
r = subprocess.run('gcc -O1 -g -w settings_ui.c -o settings_ui -lm', shell=True, cwd=W, capture_output=True, text=True)
print(r.stdout, r.stderr[:3000])
if r.returncode:
    sys.exit(1)
r = subprocess.run('./settings_ui', shell=True, cwd=W, capture_output=True, text=True)
print(r.stdout, r.stderr[:2000])

# ---- pictures
text = open(S + '/dash/icons_data.c').read()
body = re.sub(r'/\*.*?\*/', '', text[text.index('= {') + 3:])
nums = [int(v) for v in re.findall(r'\d+', body)]
cell = 88 * 88 * 4
icons = [Image.frombytes('RGBA', (88, 88), bytes(nums[i * cell:(i + 1) * cell])) for i in range(len(nums) // cell)]
path = '/mnt/c/Windows/Fonts/segoeui.ttf'
sizes = {0: (ImageFont.truetype(path, 16), 0), 1: (ImageFont.truetype(path, 28), 2), 2: (ImageFont.truetype(path, 34), 0), 3: (ImageFont.truetype(path, 46), 0)}


def rgba(c):
    c = int(c)
    return (c >> 16 & 255, c >> 8 & 255, c & 255, c >> 24 & 255)


os.makedirs(S + '/uitest/shots', exist_ok=True)
for f in glob.glob(W + '/*.draw'):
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
            face = ImageFont.truetype(path, max(6, round(sizes[int(font)][0].size * float(scale))))
            d.text((int(x), int(y)), t, font=face, fill=rgba(c), anchor='ls')
        elif k == 'I':
            i, x, y, w, h, c = map(int, rest.split())
            tint = rgba(c)
            pic = icons[i].resize((max(1, w * 88 // 64), max(1, h * 88 // 64)))
            bands = [b.point(lambda v, m=m: v * m // 255) for b, m in zip(pic.split(), tint)]
            layer.paste(Image.merge('RGBA', bands), (x - 12 * w // 64, y - 12 * h // 64))
        if clip:
            cut = Image.new('RGBA', img.size, (0, 0, 0, 0))
            cut.paste(layer.crop(clip), clip[:2])
            layer = cut
        img = Image.alpha_composite(img, layer)
    img.convert('RGB').save(S + '/uitest/shots/' + os.path.basename(f)[:-5] + '.png')
    print('wrote', os.path.basename(f)[:-5])
