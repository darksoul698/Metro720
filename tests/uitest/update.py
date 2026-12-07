P = '/tmp/metrodash-work/uitest/ui.c'
s = open(P, encoding='utf-8').read().replace('\r\n', '\n')


def rep(old, new):
    global s
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)


rep('INPUT_GAMEPAD_BACK = 0x20,', 'INPUT_GAMEPAD_START = 0x10, INPUT_GAMEPAD_BACK = 0x20,')
rep('#include "apps_ui.h"\n', r'''// stand-ins for the dashboard's titles, footer and settings pages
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
typedef struct { char label[48], value[200], desc[240]; uint32_t swatch; int icon; } FlyItem;
static void fly_set(FlyItem *i, const char *label, const char *value, const char *desc, uint32_t swatch, int icon)
{
	snprintf(i->label, sizeof i->label, "%s", label); snprintf(i->value, sizeof i->value, "%s", value);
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

#include "apps_ui.h"
''')
# the dashboard's own parts that stay: the clock and the footer's icons
rep('		apps_draw();\n		if (out) {', '''		apps_step();
		rect(0, 0, 1280, 720, theme.bg | 0xFF000000u);
		draw_background();
		txt(1160, 54, 1, theme.text, "23:10");
		for (int k = 0; k < 3; k++)
			icon_draw(k == 0 ? ICON_CONTROLLER : k == 1 ? ICON_SERVER : ICON_ETHERNET, 72 + k * 50, 667, 34, 34, accent_color);
		apps_draw();
		if (out) {''')
# Start leaves
rep('''	// hold B, with its ring, then out
	frames(60, INPUT_GAMEPAD_B, SHOT("7ring"));
	frames(500, INPUT_GAMEPAD_B, NULL);
	frames(40, 0, NULL);''', '''	frames(60, INPUT_GAMEPAD_B, NULL);
	frames(10, 0, NULL);
	printf("B held keeps it open: %d\\n", app_screen == APP_FILES);
	frames(8, INPUT_GAMEPAD_START, SHOT("7leaving"));
	frames(40, 0, NULL);''')
open(P, 'w', encoding='utf-8', newline='\n').write(s)
print('ok')
