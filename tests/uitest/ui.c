// PC test of the two screens: apps_ui.h with stand-ins for what main.c gives it. Pad presses come from a script; what a
// frame draws is written to a file for render.py.
#define _DEFAULT_SOURCE
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "fileops.h"
#include "font.h"
#include "fsx.h"
#include "qr.h"
#include "sfx.h"
#include "torrent.h"
#include "tweb.h"
#include "zipiso.h"

enum { NAME_BYTES = 96, MARGIN_X = 72, COLOR_WARN = 0xFFFFB454, XSDK_XAM_GAMERTAG_BYTES = 16 };
enum { ERROR_SUCCESS = 0, ERROR_IO_PENDING = 997, ERROR_IO_INCOMPLETE = 996 };
enum { INPUT_GAMEPAD_START = 0x10, INPUT_GAMEPAD_BACK = 0x20, INPUT_GAMEPAD_LEFT_SHOULDER = 0x100, INPUT_GAMEPAD_RIGHT_SHOULDER = 0x200,
	INPUT_GAMEPAD_A = 0x1000, INPUT_GAMEPAD_B = 0x2000, INPUT_GAMEPAD_X = 0x4000, INPUT_GAMEPAD_Y = 0x8000 };
typedef struct { uint16_t buttons; } INPUT_GAMEPAD;
typedef struct { uint32_t extended_error; } XAM_OVERLAPPED;
typedef struct { uint32_t bg, text, muted, title_dim, row_bg, row_text, row_line, desc_top, desc_bottom; } Theme;
static Theme theme;
static float text_zoom = 1.0f;
static int32_t draw_wrapped(int32_t x, int32_t y, int32_t w, int n, uint32_t c, const char *t, int per);
static uint32_t accent_color;
#define COLOR_BG (theme.bg)
#define COLOR_TEXT (theme.text)
#define COLOR_MUTED (theme.muted)
#define COLOR_TITLE_DIM (theme.title_dim)
static uint32_t screen_w = 1280, screen_h = 720;
static float g_alpha = 1.0f, g_zs = 1.0f, g_zox, g_zoy;
static int32_t g_dx, g_dy;
static int press_tile = -1;
static float press_cx, press_cy;
static bool sound_on;
static FILE *out;

static uint32_t fade(uint32_t c) { return (uint32_t)((float)(c >> 24) * g_alpha) << 24 | (c & 0xFFFFFF); }
static int sx(int x) { return (int)((float)(x + g_dx) * g_zs + g_zox); }
static int sy(int y) { return (int)((float)(y + g_dy) * g_zs + g_zoy); }
static void rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t c)
{
	if (out && w > 0 && h > 0)
		fprintf(out, "R %d %d %d %d %u\n", sx(x), sy(y), (int)((float)w * g_zs), (int)((float)h * g_zs), fade(c));
}
static void emit_text(int x, int y, int font, uint32_t c, const char *t) { if (out) fprintf(out, "T %d %d %d %u %s\n", sx(x), sy(y), font, fade(c), t); }
static void txt(int32_t x, int32_t y, uint32_t scale, uint32_t c, const char *t) { emit_text(x, y, scale == 1 ? 0 : scale == 2 ? 1 : 3, c, t); }
static void txt_font(int32_t x, int32_t y, int font, uint32_t c, const char *t) { emit_text(x, y, font, c, t); }
static int32_t text_width(int font, const char *t) { return (int32_t)strlen(t) * (font == FONT_SMALL ? 9 : font == FONT_TITLE ? 26 : 16); }
static void fit_px(int font, const char *name, int32_t max, char *o, size_t n)
{
	snprintf(o, n, "%s", name);
	for (size_t len = strlen(o); len > 1 && text_width(font, o) > max; len--)
		snprintf(o, n, "%.*s...", (int)len - 1, name);
}
static void icon_draw(int icon, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t c)
{
	if (out)
		fprintf(out, "I %d %d %d %d %d %u\n", icon, sx(x), sy(y), (int)((float)w * g_zs), (int)((float)h * g_zs), fade(c));
}
static uint32_t mix_color(uint32_t a, uint32_t b, float t)
{
	uint32_t o = 0;
	for (int s = 0; s < 32; s += 8)
		o |= (uint32_t)((float)(a >> s & 255) + ((float)(b >> s & 255) - (float)(a >> s & 255)) * t) << s;
	return o;
}
static uint32_t accent_dark(void) { return mix_color(accent_color, 0xFF000000, theme.row_bg == 0xFFE6EBEA ? 0.14f : 0.42f); }
static int button_icon(int icon) { return icon; }
bool font_ready(void) { return true; }
int32_t font_width_scaled(int font, float scale, const char *t) { (void)font; return (int32_t)((float)strlen(t) * 8.0f * scale); }
static void txt_scaled(int32_t x, int32_t baseline, int font, float scale, uint32_t c, const char *t)
{
	if (out)
		fprintf(out, "S %d %d %d %f %u %s\n", sx(x), sy(baseline), font, scale, fade(c), t);
}
static void draw_hold_ring(int32_t x, int32_t y, float p) { if (out) fprintf(out, "G %d %d %f\n", sx(x), sy(y), p); }
static void draw_background(void)
{
	if (theme.row_bg == 0xFFE6EBEA)
		for (int i = 0; i < 24; i++)
			rect(0, i * 30, 1280, 30, mix_color(0xFF4B4D4E, 0xFFB7B8B8, (float)i / 23.0f));
}
void sfx_play(int id) { }
static void xsdk_log_write(const char *f, ...) { va_list a; va_start(a, f); vfprintf(stderr, f, a); fputc('\n', stderr); va_end(a); }
static int xsdk_thread_move(uint32_t t) { (void)t; return 0; }
static void KeQuerySystemTime(uint64_t *t) { *t = 12345678; }
static bool file_exists(const char *p) { return access(p, F_OK) == 0; }
static uint32_t xsdk_xam_signed_in_user(uint32_t *u, char *g) { *u = 0; g[0] = 0; return ERROR_SUCCESS; }
static const char *typed = "";
static uint16_t *typed_into;
static uint32_t xsdk_xam_keyboard(uint32_t u, const uint16_t *a, const uint16_t *b, const uint16_t *c, uint16_t *text, uint32_t n, XAM_OVERLAPPED *o)
{
	(void)u; (void)a; (void)b; (void)c; (void)n; (void)o;
	typed_into = text;
	return ERROR_IO_PENDING;
}
static uint32_t xsdk_xam_wait(XAM_OVERLAPPED *o, uint32_t t, uint32_t *l)
{
	(void)t; (void)l;
	o->extended_error = 0;
	for (int i = 0; i <= (int)strlen(typed); i++)
		typed_into[i] = (uint8_t)typed[i];
	return ERROR_SUCCESS;
}
static int xsdk_launch(const char *p, const void *d, size_t n) { (void)p; (void)d; (void)n; return -1; }
static int xsdk_net_address(struct in_addr *a) { a->s_addr = inet_addr("192.168.1.100"); return 0; }
static void sfx_close_stub(void) {}
#define sfx_close sfx_close_stub
#define sfx_init() 0

// the installer's queue
enum { ISO_PARTS_MAX = 16, ZIP_IMAGES_MAX = 8, QUEUE_MAX = 72 };
typedef struct { bool iso; char path[560]; char name[48]; uint32_t title_id; int parts; bool zip; int entry; uint64_t bytes; } QueueItem;
static QueueItem queue[QUEUE_MAX];
static int queue_count, queue_total;
static bool queue_running;
typedef struct { intptr_t handle[ISO_PARTS_MAX]; uint64_t start[ISO_PARTS_MAX + 1]; int count; } IsoFiles;
static bool file64_open(const char *p, intptr_t *h, uint64_t *s) { *h = fsx_open(p, FSX_READ); *s = *h == FSX_NONE ? 0 : (uint64_t)fsx_size(*h); return *h != FSX_NONE; }
static int64_t iso_files_read(void *c, uint64_t o, void *b, size_t n) { return fsx_read(((IsoFiles *)c)->handle[0], o, b, n); }
#define NtClose(h) fsx_close(h)
static int queue_index_of(const QueueItem *i) { (void)i; return -1; }
static void iso_display_name(const char *f, char *o, size_t n) { snprintf(o, n, "%s", f); }
static void god_probe(void) {}
static bool install_busy(void) { return false; }
static void queue_begin(void) {}
enum { GUARD_NONE, GUARD_XEX = 2 };
static char guard_path[600];
static bool guard_blocks(int what) { (void)what; return false; }
static int parts_count(const char *p) { (void)p; return 1; }
static uint64_t parts_open(const char *p, int parts, IsoFiles *f) { (void)parts; uint64_t n = 0; if (!file64_open(p, &f->handle[0], &n)) return 0; f->start[1] = n; f->count = 1; return n; }
static void parts_close(IsoFiles *f) { fsx_close(f->handle[0]); f->count = 0; }

// stand-ins for the dashboard's titles, footer and settings pages
typedef struct { float value, from, to, t; } Slide;
static void slide_step(Slide *s, float target)
{
	if (s->to != target) { s->from = s->value; s->to = target; s->t = 0.0f; }
	s->t = s->t + 1.0f / 26.0f > 1.0f ? 1.0f : s->t + 1.0f / 26.0f;
	s->value = s->from + (s->to - s->from) * (1.0f - powf(1.0f - s->t, 3.0f));
}
static float bezier_ease(float t, float a, float b, float c, float d) { (void)a; (void)b; (void)c; (void)d; return 1.0f - powf(1.0f - t, 4.0f); }
static void draw_titles(const char *const *names, uint32_t count, uint32_t from, uint32_t to, float e)
{
	int x = 72;
	for (uint32_t i = 0; i < count; i++) {
		const float lit = (i == to ? e : 0.0f) + (i == from && from != to ? 1.0f - e : 0.0f);
		txt_font(x, lit > 0.5f ? 40 : 54, lit > 0.5f ? FONT_TITLE : FONT_MEDIUM, mix_color(theme.title_dim, theme.text, lit), names[i]);
		x += (int)strlen(names[i]) * (lit > 0.5f ? 24 : 17) + 36;
	}
}
typedef struct { char label[40], value[200], desc[240]; uint32_t swatch; int icon; const char *full; } FlyItem;
static void fly_set(FlyItem *i, const char *label, const char *value, const char *desc, uint32_t swatch, int icon)
{
	snprintf(i->label, sizeof i->label, "%.39s", label); i->full = NULL; snprintf(i->value, sizeof i->value, "%s", value);
	snprintf(i->desc, sizeof i->desc, "%s", desc); i->swatch = swatch; i->icon = icon;
}
enum { TORRENT_PAGE = 28 };
static int tr_setting_items(FlyItem *out);
static void draw_settings_page_for(int page, uint32_t sel)
{
	(void)page;
	static FlyItem items[16];
	const int n = tr_setting_items(items);
	rect(150, 112, 490, 520, theme.row_bg);
	rect(150, 112, 490, 46, accent_dark());
	txt(170, 125, 1, 0xFFFFFFFF, "Torrents");
	for (int i = 0; i < n; i++) {
		const int y = 158 + i * 56;
		const bool on = (uint32_t)i == sel;
		if (on) rect(150, y, 490, 55, accent_dark());
		rect(150, y + 55, 490, 1, theme.row_line);
		icon_draw(items[i].icon, 170, y + 13, 30, 30, on ? 0xFFFFFFFF : theme.row_text);
		txt(216, y + 4, 2, on ? 0xFFFFFFFF : theme.row_text, items[i].label);
		if (text_width(FONT_SMALL, items[i].value) < 190)
			txt(620 - text_width(FONT_SMALL, items[i].value), y + 16, 1, on ? 0xFFFFFFFF : theme.row_text, items[i].value);
	}
	rect(640, 112, 490, 520, 0xFF6E7778);
	txt(668, 134, 1, 0xFFFFFFFF, items[sel].desc);
	txt(668, 190, 1, 0xFFFFFFFF, items[sel].value);
}

#include "hints.inc"
enum { FLY_MAX = 72, POPUP_SLIDE = 150 };
#define COLOR_ROW_BG (theme.row_bg)
static float popup_slide;
static float scroll_zoom = 1.0f;
static bool clip_on, clip_empty;
static int32_t clip_x, clip_y, clip_w, clip_h;
static void clip_begin(int32_t x, int32_t y, int32_t w, int32_t h)
{
	clip_on = true; clip_x = x; clip_y = y; clip_w = w; clip_h = h;
	if (out) fprintf(out, "C %d %d %d %d\n", x, y, w, h);
}
static void clip_end(void) { clip_on = false; if (out) fprintf(out, "E\n"); }
// main.c's own title, rows and scrolling text
#include "flyout.inc"
#include "apps_ui.h"
static bool vid_is_on(void) { return false; }
static void media_open(void) {}
static void media_leave(void) {}
static void media_draw(void) {}
static bool vid_is_video(const char *n) { (void)n; return false; }
static void vid_open(const char *f, const char *n) { (void)f; (void)n; }

static char message[64];
static void frames(int n, uint16_t buttons, const char *shot)
{
	for (int i = 0; i < n; i++) {
		const INPUT_GAMEPAD pad = { buttons };
		static uint16_t before;
		apps_tick(message, sizeof message);
		const uint16_t pressed = buttons & ~before;
		before = buttons;
		if (app_screen != APP_NONE)
			(void)apps_input(&pad, pressed & 1, pressed & 2, pressed & 4, pressed & 8);
		char path[64];
		if (shot && i == n - 1) {
			snprintf(path, sizeof path, "%s.draw", shot);
			out = fopen(path, "w");
		}
		apps_step();
		rect(0, 0, 1280, 720, theme.bg | 0xFF000000u);
		draw_background();
		txt(1160, 54, 1, theme.text, "23:10");
		for (int k = 0; k < 3; k++)
			icon_draw(k == 0 ? ICON_CONTROLLER : k == 1 ? ICON_SERVER : ICON_ETHERNET, 72 + k * 50, 667, 34, 34, accent_color);
		hint_strip_count = 0;
		apps_draw();
		hints_draw();
		if (out) {
			fclose(out);
			out = NULL;
		}
		usleep(4000);
	}
}
enum { UP = 1, DOWN = 2, LEFT = 4, RIGHT = 8 };
static void press(uint16_t b) { frames(1, b, NULL); frames(2, 0, NULL); }

int main(int argc, char **argv)
{
	signal(SIGPIPE, SIG_IGN);
	const bool light = argc > 1;
	theme = light ? (Theme){ 0xFF7F8182, 0xFFFFFFFF, 0xFFE4E8E8, 0xFFD2D6D6, 0xFFE6EBEA, 0xFF2B3134, 0xFFC3CACA, 0xFF5A6D70, 0xFF3C4C50 }
				  : (Theme){ 0xFF181D26, 0xFFF2F4F7, 0xFFA9B2BE, 0xFF808A98, 0xFF242C38, 0xFFE9EDF1, 0xFF303A48, 0xFF3B4A5C, 0xFF2A3544 };
	accent_color = light ? 0xFF0DAA0D : 0xFF7AC143;
	torrent_test_dht("127.0.0.1", 9);
	torrent_test_port(18777);
	char name[64];
#define SHOT(n) (snprintf(name, sizeof name, "%s_" n, light ? "light" : "dark"), name)
	apps_startup();
	apps_open(APP_FILES);
	frames(30, 0, SHOT("1files"));
	// into Downloads, tabs, marks, menus
	press(DOWN); press(DOWN); press(DOWN);
	press(INPUT_GAMEPAD_A);
	frames(1, 0, SHOT("2sliding"));
	frames(30, 0, SHOT("2folder"));
	press(INPUT_GAMEPAD_X); press(INPUT_GAMEPAD_Y);
	frames(30, 0, SHOT("3menu"));
	press(INPUT_GAMEPAD_B);
	for (int i = 0; i < 8; i++)
		press(INPUT_GAMEPAD_RIGHT_SHOULDER);
	frames(20, 0, SHOT("3sixtabs"));
	press(INPUT_GAMEPAD_B);
	press(INPUT_GAMEPAD_LEFT_SHOULDER);
	frames(2, 0, SHOT("3tabsliding"));
	printf("window sliding: %d, list still: %d\n", anim.fm_window != 0.0f, anim.fm_slide == 0.0f);
	frames(30, 0, NULL);
	press(INPUT_GAMEPAD_RIGHT_SHOULDER);
	frames(20, 0, NULL);
	for (int i = 0; i < 7; i++)
		press(INPUT_GAMEPAD_BACK);
	press(LEFT); press(DOWN); press(UP); press(RIGHT);
	// properties, new folder, rename, copy and paste, extract, delete
	// back into Downloads
	frames(5, 0, NULL);
	fm_go("hdd:/Downloads", "");
	typed = "made here";
	press(INPUT_GAMEPAD_Y);
	for (int i = 0; i < 12 && !(pop.kind == POP_MENU && pop.options[pop.sel] == DO_NEW_FOLDER); i++)
		press(DOWN);
	press(INPUT_GAMEPAD_A);
	frames(10, 0, NULL);
	// the zip: extract
	for (int i = 0; i < fm_count; i++)
		if (apps_ends(fm_list[i].name, ".zip"))
			fm_tabs[fm_tab].sel = i;
	press(INPUT_GAMEPAD_Y);
	for (int i = 0; i < 12 && !(pop.kind == POP_MENU && pop.options[pop.sel] == DO_EXTRACT); i++)
		press(DOWN);
	press(INPUT_GAMEPAD_A);
	frames(100, 0, NULL);
	// open the torrent file that has a file too big for the drive
	for (int i = 0; i < fm_count; i++)
		if (!strcmp(fm_list[i].name, "big.torrent"))
			fm_tabs[fm_tab].sel = i;
	press(INPUT_GAMEPAD_A);
	frames(30, 0, SHOT("4saveto"));
	// the hard drive is the one offered
	press(INPUT_GAMEPAD_A);
	frames(30, 0, SHOT("4toobig"));
	press(INPUT_GAMEPAD_A);
	frames(30, 0, SHOT("5pick"));
	press(INPUT_GAMEPAD_A);
	frames(3, 0, NULL);
	press(INPUT_GAMEPAD_B);
	press(INPUT_GAMEPAD_B);
	// the many-file one: search, none, all, tick, download
	for (int i = 0; i < fm_count; i++)
		if (!strcmp(fm_list[i].name, "pack.torrent"))
			fm_tabs[fm_tab].sel = i;
	press(INPUT_GAMEPAD_A);
	// by way of the folder menu: the hard drive, Downloads, save here
	for (int i = 0; i < 8; i++)
		press(DOWN);
	press(INPUT_GAMEPAD_A);
	press(INPUT_GAMEPAD_A);
	for (int i = 0; i < pop.count; i++)
		if (!strcmp(places[i].label, "Downloads"))
			pop.sel = i;
	press(INPUT_GAMEPAD_A);
	frames(30, 0, SHOT("5folder"));
	printf("in the folder menu: %d, %s\n", pop.kind == POP_FOLDER, browse);
	press(INPUT_GAMEPAD_A);
	frames(5, 0, NULL);
	printf("picking into: %s\n", pick.dir);
	frames(30, 0, SHOT("5tree1closed"));
	printf("tree: %d files, %d rows, %d in view\n", pick.count, pick.node_count, pick.view_count);
	for (int i = 0; i < pick.node_count; i++)
		printf("  %*s%.*s%s\n", pick.nodes[i].depth * 2, "", pick.nodes[i].len,
			pick.files[pick.nodes[i].path_of].path + pick.skip + pick.nodes[i].at, pick.nodes[i].file < 0 ? "/" : "");
	{
		// right opens the first folder, left closes it; then every folder open
		pick.sel = 0;
		const int closed = pick.view_count;
		(void)apps_input(&(INPUT_GAMEPAD){ 0 }, false, false, false, true);
		const int opened = pick.view_count;
		(void)apps_input(&(INPUT_GAMEPAD){ 0 }, false, false, true, false);
		printf("right opens, left closes: %d %d %d\n", closed, opened, pick.view_count);
		for (int i = 0; i < pick.node_count; i++)
			pick.nodes[i].open = true;
		pick_rows();
		printf("all open: %d in view\n", pick.view_count);
		pick.sel = 0;
		frames(20, 0, SHOT("5tree2open"));
		// the first folder unticked as a whole, then one file in it ticked: partly
		char before[64];
		snprintf(before, sizeof before, "%s", pick.ticked);
		press(INPUT_GAMEPAD_A);
		printf("folder tick: %s -> %s\n", before, pick.ticked);
		press(DOWN);
		while (pick.nodes[pick.view[pick.sel]].file < 0)
			press(DOWN);
		press(INPUT_GAMEPAD_A);
		frames(20, 0, SHOT("5tree3partial"));
		(void)apps_input(&(INPUT_GAMEPAD){ 0 }, false, false, true, false);
		printf("left goes to the folder: %d\n", pick.nodes[pick.view[pick.sel]].file < 0);
		const int shown = pick.view_count;
		(void)apps_input(&(INPUT_GAMEPAD){ 0 }, false, false, true, false);
		const int shut = pick.view_count;
		press(INPUT_GAMEPAD_A);
		printf("left closes it: %d -> %d, A leaves it shut: %d\n", shown, shut, pick.view_count);
		frames(20, 0, SHOT("5tree4closedone"));
	}
	frames(1, 0, NULL);
	press(INPUT_GAMEPAD_BACK);
	typed = "bin";
	press(INPUT_GAMEPAD_Y);
	frames(30, 0, NULL);
	press(INPUT_GAMEPAD_A);
	frames(30, 0, SHOT("6search"));
	typed = "";
	press(INPUT_GAMEPAD_Y);
	frames(5, 0, NULL);
	press(INPUT_GAMEPAD_X);
	frames(10, 0, NULL);
	press(INPUT_GAMEPAD_A);
	frames(60, INPUT_GAMEPAD_B, NULL);
	frames(10, 0, NULL);
	printf("B held keeps it open: %d\n", app_screen == APP_FILES);
	frames(8, INPUT_GAMEPAD_START, SHOT("7leaving"));
	frames(40, 0, NULL);
	printf("left the explorer: %d\n", app_screen == APP_NONE);
	apps_open(APP_TORRENTS);
		frames(400, 0, SHOT("8downloads"));
	// A on a download: its files, as a tree with how much of each is had; the options for a row
	press(INPUT_GAMEPAD_A);
	frames(60, 0, SHOT("8files1"));
	printf("files window: %d nodes, %d in view, window %d, progress known %d\n", pick.node_count, pick.view_count, pick.window,
		pick.done_known);
	for (int i = 0; i < pick.node_count; i++)
		pick.nodes[i].open = true;
	pick_rows();
	// on a file that is being downloaded
	for (int i = 0; i < pick.view_count; i++)
		if (pick.nodes[pick.view[i]].file >= 0 && pick.ticked[pick.nodes[pick.view[i]].file] == '1') {
			pick.sel = i;
			break;
		}
	frames(20, 0, SHOT("8files2open"));
	{
		const int all = pick.view_count;
		press(INPUT_GAMEPAD_BACK);
		frames(20, 0, SHOT("8files2only"));
		printf("only checked: %d -> %d rows, flag %d\n", all, pick.view_count, pick.only);
		bool all_ticked_only = true;
		for (int r = 0; r < pick.view_count; r++)
			if (pick.nodes[pick.view[r]].file >= 0 && pick.ticked[pick.nodes[pick.view[r]].file] != '1')
				all_ticked_only = false;
			printf("every file shown is ticked: %d\n", all_ticked_only);
		press(INPUT_GAMEPAD_BACK);
		printf("all again: %d rows\n", pick.view_count);
		for (int r = 0; r < pick.view_count; r++)
			if (pick.nodes[pick.view[r]].file >= 0 && pick.ticked[pick.nodes[pick.view[r]].file] == '1') { pick.sel = r; break; }
	}
	press(INPUT_GAMEPAD_X);
	press(INPUT_GAMEPAD_X);
	frames(10, 0, NULL);
	printf("marked: %d\n", tfw_marked_count());
	press(INPUT_GAMEPAD_A);
	frames(20, 0, SHOT("8files3menu"));
	printf("menu for: %s\n", pop.title);
	printf("options:");
	for (int i = 0; i < pop.count; i++)
		printf(" %s,", apps_option_name(pop.options[i]));
	printf("\n");
	
	press(INPUT_GAMEPAD_A);
	frames(20, 0, SHOT("8files4ask"));
	printf("asks first: %d\n", pop.kind == POP_ASK && pop.what == ASK_FILES_DELETE);
	press(INPUT_GAMEPAD_B);
	press(INPUT_GAMEPAD_B);
	frames(10, 0, NULL);
	printf("closed: %d\n", !pick.open && pop.kind == POP_NONE);
	press(INPUT_GAMEPAD_Y);
	frames(20, 0, SHOT("9options"));
	for (int i = 0; i < 6 && !(pop.options[pop.sel] == DO_CHOOSE_FILES); i++)
		press(DOWN);
	press(INPUT_GAMEPAD_A);
	frames(20, 0, NULL);
	press(INPUT_GAMEPAD_X);
	frames(20, 0, NULL);
	press(INPUT_GAMEPAD_RIGHT_SHOULDER);
	frames(9, 0, SHOT("10panning"));
	frames(400, 0, SHOT("10add"));
	// the file picker: the drives, a folder, a long name that scrolls, and back up
	press(INPUT_GAMEPAD_A);
	frames(30, 0, SHOT("10pick1drives"));
	printf("picker open: %d, %d rows, on the torrents: %d\n", pop.kind == POP_FILE, place_count, app_screen == APP_TORRENTS);
	for (int i = 0; i < pop.count; i++)
		if (!strcmp(places[i].path, "hdd:/"))
			pop.sel = i;
	press(INPUT_GAMEPAD_A);
	for (int i = 0; i < pop.count; i++)
		if (!strcmp(places[i].label, "Downloads"))
			pop.sel = i;
	press(INPUT_GAMEPAD_A);
	for (int i = 0; i < pop.count; i++)
		if (strstr(places[i].label, "A very long"))
			pop.sel = i;
	frames(30, 0, SHOT("10pick2start"));
	frames(600, 0, SHOT("10pick3scrolled"));
	printf("in %s, %d rows\n", from_folder, place_count);
	press(INPUT_GAMEPAD_B);
	printf("B goes up: %s\n", from_folder);
	press(INPUT_GAMEPAD_B);
	press(INPUT_GAMEPAD_B);
	printf("B from the drives closes: %d, still on torrents: %d\n", pop.kind == POP_NONE, app_screen == APP_TORRENTS);
	press(INPUT_GAMEPAD_A);
	for (int i = 0; i < pop.count; i++)
		if (!strcmp(places[i].path, "hdd:/"))
			pop.sel = i;
	press(INPUT_GAMEPAD_A);
	for (int i = 0; i < pop.count; i++)
		if (!strcmp(places[i].label, "Downloads"))
			pop.sel = i;
	press(INPUT_GAMEPAD_A);
	for (int i = 0; i < pop.count; i++)
		if (strstr(places[i].label, "A very long"))
			pop.sel = i;
	press(INPUT_GAMEPAD_A);
	frames(30, 0, SHOT("10pick4saveto"));
	printf("a file picked asks where to save: %d\n", pop.kind == POP_SAVE);
	press(INPUT_GAMEPAD_B);
	frames(5, 0, NULL);
	printf("B drops it: %d\n", pop.kind == POP_NONE && !tr_have_sent);
	press(INPUT_GAMEPAD_RIGHT_SHOULDER);
	frames(40, 0, NULL);
	press(DOWN);
	press(INPUT_GAMEPAD_A);
	press(DOWN);
	press(INPUT_GAMEPAD_A);
	frames(40, 0, SHOT("11settings"));
	printf("upload choice: %d, menu open: %d\n", tr_set.up, pop.kind == POP_CHOICE);
	press(INPUT_GAMEPAD_B);
	frames(5, 0, NULL);
	printf("B closed the menu only: %d\n", pop.kind == POP_NONE && app_screen == APP_TORRENTS);
	for (int i = 0; i < 6; i++)
		press(DOWN);
	press(INPUT_GAMEPAD_A);
	frames(30, 0, SHOT("11split1warn"));
	printf("split asks first: %d, on row %d, still off: %d\n", pop.kind == POP_ASK && pop.what == ASK_SPLIT, tr_sel, !tr_set.split);
	press(UP);
	press(INPUT_GAMEPAD_A);
	frames(30, 0, SHOT("11split2on"));
	printf("split on: %d\n", tr_set.split);
	// a torrent with a file over 4 GB, to the hard drive: it can be ticked now
	{
		FILE *const f = fopen("/root/ttest/big.torrent", "rb");
		uint8_t *const data = malloc(TORRENT_FILE_MAX);
		const size_t n = fread(data, 1, TORRENT_FILE_MAX, f);
		fclose(f);
		char why[96];
		TorrentPreview look;
		torrent_look(data, n, &look, why, sizeof why);
		tr_sent_drop();
		tr_sent = (TwebItem){ false, data, n, look };
		tr_have_sent = true;
		pick_new("hdd:/Downloads");
		frames(30, 0, SHOT("11split3pick"));
		printf("with split on, too big: %d, ticked %s\n", pick.too_big, pick.ticked);
		pick_close();
		frames(5, 0, NULL);
	}
	press(INPUT_GAMEPAD_A);
	printf("off again without asking: %d\n", !tr_set.split && pop.kind == POP_NONE);
	press(INPUT_GAMEPAD_LEFT_SHOULDER);
	frames(40, 0, NULL);
	press(INPUT_GAMEPAD_LEFT_SHOULDER);
	frames(40, 0, NULL);
	press(INPUT_GAMEPAD_Y);
	for (int i = 0; i < 6 && !(pop.options[pop.sel] == DO_REMOVE_FILES); i++)
		press(DOWN);
	press(INPUT_GAMEPAD_A);
	frames(20, 0, SHOT("12ask"));
	press(UP);
	press(INPUT_GAMEPAD_A);
	frames(300, 0, NULL);
	press(INPUT_GAMEPAD_START);
	printf("Start doesn't leave the torrents: %d\n", app_screen == APP_TORRENTS);
	press(INPUT_GAMEPAD_B);
	printf("B leaves the torrents: %d\n", app_screen == APP_NONE);
	printf("downloads left: %d, made folder: %d, extracted: %d\n", tr_count, file_exists("hdd:/Downloads/made here"),
		file_exists("hdd:/Downloads/stuff/inside.txt"));
	apps_open(APP_FILES);
	fm_go("hdd:/Downloads", "");
	fm_in_files = true;
	{
		FILE *const f = fopen("hdd:/Downloads/stuff.zip.0", "wb");
		fputs("x", f);
		fclose(f);
		fm_load();
	}
	for (int i = 0; i < fm_count; i++)
		if (!strcmp(fm_list[i].name, "stuff.zip.0"))
			fm_tabs[fm_tab].sel = i;
	frames(5, 0, NULL);
	press(INPUT_GAMEPAD_Y);
	frames(30, 0, SHOT("13filemenu"));
	printf("a split zip's actions:");
	for (int i = 0; i < pop.count; i++)
		printf(" %s,", apps_option_name(pop.options[i]));
	printf("\n");
	press(INPUT_GAMEPAD_B);
	for (int i = 0; i < fm_count; i++)
		if (fm_list[i].folder)
			fm_tabs[fm_tab].sel = i;
	press(INPUT_GAMEPAD_Y);
	printf("a folder's actions:");
	for (int i = 0; i < pop.count; i++)
		printf(" %s,", apps_option_name(pop.options[i]));
	printf("\n");
	press(INPUT_GAMEPAD_B);
	// a very large torrent: thousands of files, shown by their full names
	{
		FILE *const f = fopen("/path/to/metrodash/tests/torrenttest/XBOX 360 Test torrent.torrent", "rb");
		if (f) {
			uint8_t *const data = malloc(TORRENT_FILE_MAX);
			const size_t n = fread(data, 1, TORRENT_FILE_MAX, f);
			fclose(f);
			char why[96] = "";
			TorrentPreview look;
			const bool good = torrent_look(data, n, &look, why, sizeof why);
			printf("the large torrent: %d %s\n", good, why);
			apps_open(APP_TORRENTS);
			frames(30, 0, NULL);
			tr_set.split = 1;
			tr_sent_drop();
			tr_sent = (TwebItem){ false, data, n, look };
			tr_have_sent = true;
			pick_new("hdd:/Downloads");
			frames(30, 0, NULL);
			for (int i = 0; i < pick.node_count; i++)
				pick.nodes[i].open = true;
			pick_rows();
			for (int i = 0; i < 6; i++)
				press(DOWN);
			frames(30, 0, SHOT("14large1"));
			printf("large: %d files, %d in view, too big %d\n", pick.count, pick.view_count, pick.too_big);
			press(INPUT_GAMEPAD_BACK);
			typed = "(Disc 2)";
			press(INPUT_GAMEPAD_Y);
			frames(30, 0, NULL);
			press(INPUT_GAMEPAD_A);
			frames(40, 0, SHOT("14large2search"));
			printf("large search by the full name: %d in view\n", pick.view_count);
			pick_close();
			frames(5, 0, NULL);
			tr_set.split = 0;
		}
	}
	apps_shutdown();
	return 0;
}
