"""Brings the PC picture test up to the dashboard's new hint strip and the torrent files window."""
import re
import sys

S = sys.argv[1]
ui_path = S + '/uitest/ui.c'
run_path = S + '/uitest/run.py'
ui = open(ui_path, encoding='utf-8').read()
run = open(run_path, encoding='utf-8').read()


def swap(text, old, new, label):
    if text.count(old) != 1:
        sys.exit('%s: not found once' % label)
    return text.replace(old, new)


if 'hints.inc' not in ui:
    # the old stand-ins for the hints
    ui = swap(ui, 'typedef struct { int icon; bool bumpers; const char *label; } Hint;\n', '', 'Hint typedef')
    start = ui.index('static int32_t draw_button_icon')
    end = ui.index('static void draw_hold_ring')
    ui = ui[:start] + ui[end:]
    ui = swap(ui, 'static void draw_hold_ring', '''static int button_icon(int icon) { return icon; }
static bool font_ready(void) { return true; }
static int32_t font_width_scaled(int font, float scale, const char *t) { (void)font; return (int32_t)((float)strlen(t) * 8.0f * scale); }
static void txt_scaled(int32_t x, int32_t baseline, int font, float scale, uint32_t c, const char *t)
{
	if (out)
		fprintf(out, "S %d %d %d %f %u %s\\n", sx(x), sy(baseline), font, scale, fade(c), t);
}
static void draw_hold_ring''', 'hold ring')
    ui = swap(ui, 'enum { FLY_MAX = 72, POPUP_SLIDE = 150 };', '''#include "hints.inc"
enum { FLY_MAX = 72, POPUP_SLIDE = 150 };''', 'fly max')
    match = re.search(r'(\t+)apps_draw\(\);\n', ui)
    if not match:
        sys.exit('frame: no apps_draw')
    tabs = match.group(1)
    ui = ui[:match.start()] + tabs + 'hint_strip_count = 0;\n' + tabs + 'apps_draw();\n' + tabs + 'hints_draw();\n' + ui[match.end():]
    marker = 'frames(400, 0, SHOT("8downloads"));\n'
    if ui.count(marker) != 1:
        sys.exit('downloads shot: not found once')
    ui = ui.replace(marker, r'''	frames(400, 0, SHOT("8downloads"));
	// A on a download: its files, as a tree with how much of each is had; the options for a row
	press(INPUT_GAMEPAD_A);
	frames(60, 0, SHOT("8files1"));
	printf("files window: %d nodes, %d in view, window %d, progress known %d\n", pick.node_count, pick.view_count, pick.window,
		pick.done_known);
	for (int i = 0; i < pick.node_count; i++)
		pick.nodes[i].open = true;
	pick_rows();
	press(DOWN); press(DOWN);
	frames(20, 0, SHOT("8files2open"));
	press(INPUT_GAMEPAD_Y);
	frames(20, 0, SHOT("8files3menu"));
	printf("options:");
	for (int i = 0; i < pop.count; i++)
		printf(" %s,", apps_option_name(pop.options[i]));
	printf("\n");
	press(DOWN);
	press(INPUT_GAMEPAD_A);
	frames(20, 0, SHOT("8files4ask"));
	printf("asks first: %d\n", pop.kind == POP_ASK && pop.what == ASK_FILES_DELETE);
	press(INPUT_GAMEPAD_B);
	press(INPUT_GAMEPAD_B);
	frames(10, 0, NULL);
	printf("closed: %d\n", !pick.open && pop.kind == POP_NONE);
''')
    open(ui_path, 'w', encoding='utf-8').write(ui)

if "k == 'S'" not in run:
    run = swap(run, "        elif k == 'I':", """        elif k == 'S':
            x, y, font, scale, c, t = rest.split(' ', 5)
            base = sizes[int(font)][0]
            face = ImageFont.truetype(path, max(6, round(base.size * float(scale))))
            d.text((int(x), int(y)), t, font=face, fill=rgba(c), anchor='ls')
        elif k == 'I':""", 'renderer')
    # the files from main.c that are cut out and included
    run = swap(run, "open(W + '/flyout.inc', 'w')", """hints_from = main.index('// ---- the button hints')
open(W + '/hints.inc', 'w').write(main[hints_from:main.index('static bool install_busy(void);', hints_from)])
open(W + '/flyout.inc', 'w')""", 'extract')
    open(run_path, 'w', encoding='utf-8').write(run)
print('updated')
