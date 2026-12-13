#pragma once
#include <dirent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "version.h"

static bool series_drawer_open = false;
static int series_drawer_sel = 0;
static float series_drawer_e = 0.0f;
static int series_home_row = 0;   /* 0 = fila de jogos, 1 = 4 atalhos inferiores */
static int series_card_sel = 0;   /* 0..3 */
static uint32_t series_hero_tid = 0;
static uint32_t series_pending_game = UINT32_MAX;
static uint32_t series_debounce = 0;
static float series_hero_alpha = 0.0f;

static bool series_copy_if_exists(const char *src, char *out, size_t out_sz)
{
        if (!file_exists(src))
                return false;
        const size_t len = strlen(src);
        if (len >= out_sz)
                return false;
        memcpy(out, src, len + 1);
        return true;
}

static void series_find_aurora_bg(uint32_t title_id, char *out, size_t out_sz)
{
        if (out_sz == 0)
                return;
        out[0] = '\0';
        if (rxea_find_asset(title_id, "BK", out, out_sz))
                return;
        char local_bg[64];
        cover_path(title_id, "bg", local_bg, sizeof local_bg);
        if (series_copy_if_exists(local_bg, out, out_sz))
                return;
        static const char *const roots[] = {
                "Hdd1:/Aurora/Data/GameData",
                "Usb0:/Aurora/Data/GameData",
                "Hdd1:/Applications/Aurora/Data/GameData",
                "Hdd1:/Apps/Aurora/Data/GameData"
        };
        char prefix[16];
        snprintf(prefix, sizeof prefix, "%08X", (unsigned)title_id);
        for (size_t r = 0; r < sizeof roots / sizeof roots[0]; r++) {
                char direct[512];
                snprintf(direct, sizeof direct, "%s/%s/background.jpg", roots[r], prefix);
                if (series_copy_if_exists(direct, out, out_sz))
                        return;
                DIR *d = opendir(roots[r]);
                if (!d)
                        continue;
                struct dirent *ent;
                while ((ent = readdir(d)) != NULL) {
                        if (strncasecmp(ent->d_name, prefix, 8) != 0)
                                continue;
                        snprintf(direct, sizeof direct, "%s/%s/background.jpg", roots[r], ent->d_name);
                        if (series_copy_if_exists(direct, out, out_sz)) {
                                closedir(d);
                                return;
                        }
                        snprintf(direct, sizeof direct, "%s/%s/bg.jpg", roots[r], ent->d_name);
                        if (series_copy_if_exists(direct, out, out_sz)) {
                                closedir(d);
                                return;
                        }
                }
                closedir(d);
        }
}

static void series_tick_hero(uint32_t focused_game, bool is_special)
{
        if (is_special || focused_game >= game_count) {
                if (series_hero_alpha > 0.0f) {
                        series_hero_alpha -= 0.08f;
                        if (series_hero_alpha < 0.0f)
                                series_hero_alpha = 0.0f;
                }
                return;
        }
        const uint32_t tid = games[focused_game].title_id;
        if (tid != series_hero_tid && series_pending_game != focused_game) {
                series_pending_game = focused_game;
                series_debounce = 8;
        }
        if (series_debounce > 0) {
                series_debounce--;
                if (series_debounce == 0 && series_pending_game != UINT32_MAX &&
                    __atomic_load_n(&bg_state, __ATOMIC_ACQUIRE) != BG_LOADING) {
                        series_hero_tid = games[series_pending_game].title_id;
                        series_hero_alpha = 0.0f;
                        bg_begin(series_pending_game);
                        series_pending_game = UINT32_MAX;
                }
        }
        const int st = __atomic_load_n(&bg_state, __ATOMIC_ACQUIRE);
        if (st == BG_SHOWN && bg_texture_made && series_hero_alpha < 1.0f) {
                series_hero_alpha += 0.08f;
                if (series_hero_alpha > 1.0f)
                        series_hero_alpha = 1.0f;
        }
}

static bool series_who_open = true;

static void series_draw_hero_bg(void)
{
	if (!bg_texture_made || series_hero_alpha <= 0.01f)
		return;
	/* Movimento Ken Burns sutil na GPU (zoom 6% + deriva lenta sem borrao) */
	const float z = 0.985f;
	const float span = 1.0f - z;
	const float ux = 0.5f * span + 0.42f * span * sinf(glow_clock * 0.14f);
	const float vy = 0.5f * span + 0.38f * span * cosf(glow_clock * 0.11f);
	draw_quad(&bg_texture, 0, 0, (int32_t)screen_w, (int32_t)screen_h, ux, vy, ux + z, vy + z, series_hero_alpha * g_alpha);
	/* Degrade escuro suave a partir de y=320 para manter o topo do wallpaper limpo e nitido */
	enum { STEPS = 18 };
	const int32_t y0 = 360, h_total = (int32_t)screen_h - y0;
	for (int i = 0; i < STEPS; i++) {
		const int32_t ya = y0 + h_total * i / STEPS;
		const int32_t yb = y0 + h_total * (i + 1) / STEPS;
		const float t = (float)(i + 1) / (float)STEPS;
		const uint32_t a = (uint32_t)(t * t * 195.0f * series_hero_alpha);
		rect(0, ya, (int32_t)screen_w, yb - ya, (a << 24) | 0x000A0E16u);
	}
}

static void series_draw_who_playing(void)
{
	if (!series_who_open)
		return;
	rect(0, 0, (int32_t)screen_w, (int32_t)screen_h, 0xCC070B12u);
	const int32_t pw = 540, ph = 250;
	const int32_t px = ((int32_t)screen_w - pw) / 2;
	const int32_t py = ((int32_t)screen_h - ph) / 2;
	ct_rrect(px - 2, py - 2, pw + 4, ph + 4, 16, mix_color(accent_color, 0x44FFFFFFu, 0.3f));
	ct_rrect(px, py, pw, ph, 14, 0xF6131A26u);
	txt(px + 28, py + 24, 2, 0xFFFFFFFFu, "Quem esta jogando?");

	char gamer[32] = "Jogador";
	if (XamUserGetSigninState(0) != 0)
		(void)XamUserGetName(0, gamer, sizeof gamer);
	ct_rrect(px + 28, py + 76, pw - 56, 76, 10, accent_color);
	ct_rrect(px + 31, py + 79, pw - 62, 70, 8, 0xEE1A2538u);
	ct_circle(px + 68, py + 114, 22, accent_color);
	font_icon(ICON_CONTROLLER, px + 53, py + 99, 30, 30, 0xFFFFFFFFu);
	txt(px + 104, py + 92, 2, 0xFFFFFFFFu, gamer);
	txt(px + 104, py + 120, 1, accent_color, "Continuar com este perfil");

	txt(px + 28, py + ph - 40, 1, COLOR_MUTED, "A Continuar    X Trocar perfil");
}

static float series_scroll_y = 0.0f;

static void series_draw_top_bar(uint32_t active_tab, bool lib_open)
{
        if (active_tab == TAB_GAMES && !lib_open && series_scroll_y > 4.0f) {
                const uint32_t a = series_scroll_y > 80.0f ? 210u : (uint32_t)(series_scroll_y * 2.6f);
                rect(0, 0, (int32_t)screen_w, 96, (a << 24) | 0x000A0E16u);
        }
        char gamer[32] = "Jogador";
        if (XamUserGetSigninState(0) != 0)
                (void)XamUserGetName(0, gamer, sizeof gamer);

        /* Perfil no canto superior esquerdo */
        ct_circle(54, 52, 20, mix_color(accent_color, 0xFF1B2432, 0.45f));
        font_icon(ICON_CONTROLLER, 40, 38, 28, 28, 0xFFFFFFFF);
        txt(84, 38, 1, COLOR_TEXT, gamer);
        char ver_sub[64];
        snprintf(ver_sub, sizeof ver_sub, "Metro 720 %s · %s", METRO720_VERSION, (fb_w == 1920) ? "1080p" : "720p");
        txt(84, 57, 1, COLOR_MUTED, ver_sub);

        /* 3 icones Fluent UI centralizados no topo (Inicio, Biblioteca, Configuracoes) */
        const int active_hub = lib_open ? 1 : (active_tab == TAB_SETTINGS ? 2 : 0);
        static const int hub_icons[3] = { ICON_HOME, ICON_ALBUMS, ICON_PALETTE };
        const int32_t cx_mid = (int32_t)screen_w / 2;
        const int32_t gap = 74;
        for (int i = 0; i < 3; i++) {
                const int32_t ix = cx_mid + (i - 1) * gap - 15;
                const bool lit = (i == active_hub);
                font_icon(hub_icons[i], ix, 34, 30, 30, lit ? 0xFFFFFFFF : 0x88FFFFFF);
                if (lit)
                        ct_rrect(ix + 4, 70, 22, 4, 2, accent_color);
        }

        /* Modo de video discreto abaixo do relogio (sem chamadas SMC no render) */
        char hw_line[32];
        snprintf(hw_line, sizeof hw_line, "%s (%ux%u)", (fb_w == 1920) ? "1080p" : "720p", (unsigned)fb_w, (unsigned)fb_h);
        txt((int32_t)screen_w - MARGIN_X - text_width(FONT_SMALL, hw_line), 76, 1, COLOR_MUTED, hw_line);

        /* Toast de status OTA no topo se disparado com o menu lateral fechado */
        if (!series_drawer_open && ota_status_msg[0]) {
                const int32_t tw = text_width(FONT_SMALL, ota_status_msg) + 36;
                const int32_t tx = (int32_t)screen_w / 2 - tw / 2;
                ct_rrect(tx, 84, tw, 32, 8, 0xEE182232u);
                txt(tx + 18, 91, 1, 0xFFFFFFFFu, ota_status_msg);
        }
}

static void series_draw_bottom_cards(void)
{
	if (series_scroll_y >= 100.0f)
		return;
	const float keep_cards_alpha = g_alpha;
	if (series_scroll_y > 0.0f)
		g_alpha *= 1.0f - (series_scroll_y / 100.0f);

	static const char *const titles[4] = { "Aparencia", "Arquivos", "Console", "Todos os jogos" };
	static const int icons[4] = { ICON_PALETTE, ICON_FOLDER, ICON_SERVER, ICON_ALBUMS };
	char sub3[40];
	snprintf(sub3, sizeof sub3, "%u jogos", (unsigned)game_count);
	const char *subs[4] = { "cor, fundo e fileiras", "HD, pendrives e DVD", "temperatura, rede, energia", sub3 };

	const int32_t total_w = (int32_t)screen_w - 2 * MARGIN_X;
	const int32_t gap = 16;
	const int32_t card_w = (total_w - 3 * gap) / 4;
	const int32_t card_y = 542, card_h = 116;

	for (int i = 0; i < 4; i++) {
		const int32_t x = MARGIN_X + i * (card_w + gap);
		const bool focused = (series_home_row == 1 && series_card_sel == i && !series_drawer_open);
		if (focused) {
			ct_rrect(x - 3, card_y - 3, card_w + 6, card_h + 6, 12, accent_color);
			ct_rrect(x, card_y, card_w, card_h, 10, 0xE6161D29u);
		} else {
			ct_rrect(x, card_y, card_w, card_h, 10, 0xC4121722u);
		}
		icon_draw(icons[i], x + card_w / 2 - 16, card_y + 16, 32, 32, focused ? accent_color : 0xDDF0F4FAu);
		txt(x + 18, card_y + 62, 1, COLOR_TEXT, titles[i]);
		txt(x + 18, card_y + 84, 1, COLOR_MUTED, subs[i]);
	}
	g_alpha = keep_cards_alpha;
}

static void series_eject_tray(void)
{
        HANDLE kernel = 0;
        void *addr = NULL;
        if (NT_SUCCESS(XexGetModuleHandle("xboxkrnl.exe", &kernel)) && kernel && NT_SUCCESS(XexGetProcedureAddress(kernel, 0x29, &addr)) && addr) {
                typedef void (*SmcFn)(uint8_t *, uint8_t *);
                uint8_t msg[16] = { 0x8B, 0x00 };
                ((SmcFn)addr)(msg, NULL);
        }
}

static void series_show_signin(void)
{
        HANDLE xam = 0;
        void *addr = NULL;
        if (NT_SUCCESS(XexGetModuleHandle("xam.xex", &xam)) && xam && NT_SUCCESS(XexGetProcedureAddress(xam, 0x02BC, &addr)) && addr) {
                typedef uint32_t (*SigninFn)(uint32_t, uint32_t);
                ((SigninFn)addr)(1, 0);
        }
}

enum { DRAWER_ITEMS = 9 };

static void series_draw_drawer(void)
{
	series_drawer_e += ((series_drawer_open ? 1.0f : 0.0f) - series_drawer_e) * 0.28f;
	if (series_drawer_e < 0.01f) {
		series_drawer_e = 0.0f;
		return;
	}
	const uint32_t dim_a = (uint32_t)(series_drawer_e * 165.0f);
	rect(0, 0, (int32_t)screen_w, (int32_t)screen_h, dim_a << 24);

	const int32_t w = 380, h = (int32_t)screen_h - 32;
	const int32_t x = 16 - (int32_t)((1.0f - series_drawer_e) * 410.0f);
	const int32_t y = 16;

	ct_rrect(x - 2, y - 2, w + 4, h + 4, 16, mix_color(accent_color, 0x33FFFFFFu, 0.25f));
	ct_rrect(x, y, w, h, 14, 0xF5131924u);

	char gamer[32] = "Jogador";
	if (XamUserGetSigninState(0) != 0)
		(void)XamUserGetName(0, gamer, sizeof gamer);
	ct_circle(x + 44, y + 42, 20, mix_color(accent_color, 0xFF202A3Au, 0.35f));
	font_icon(ICON_CONTROLLER, x + 30, y + 28, 28, 28, 0xFFFFFFFFu);
	txt(x + 76, y + 24, 2, 0xFFFFFFFFu, gamer);
	char dr_sub[64];
	snprintf(dr_sub, sizeof dr_sub, "Metro 720 %s · %s", METRO720_VERSION, (fb_w == 1920) ? "1080p" : "720p");
	txt(x + 76, y + 50, 1, accent_color, dr_sub);

	static const char *const labels[DRAWER_ITEMS] = {
		"Inicio",
		"Biblioteca",
		"Arquivos",
		"Configuracoes",
		"Atualizar Metro 720 (OTA)",
		"Trocar de perfil",
		"Abrir a bandeja",
		"Reiniciar",
		"Desligar"
	};
	static const int dicons[DRAWER_ITEMS] = {
		ICON_HOME,
		ICON_ALBUMS,
		ICON_FOLDER,
		ICON_PALETTE,
		ICON_INSTALL,
		ICON_CONTROLLER,
		ICON_DISC,
		ICON_PLAY,
		ICON_POWER
	};

	for (int i = 0; i < DRAWER_ITEMS; i++) {
		const int32_t iy = y + 86 + i * 54 + (i >= 5 ? 14 : 0);
		if (i == 5)
			rect(x + 22, iy - 8, w - 44, 1, 0x28FFFFFFu);
		const bool sel = (i == series_drawer_sel);
		if (sel) {
			ct_rrect(x + 14, iy, w - 28, 44, 9, accent_color);
			ct_rrect(x + 17, iy + 3, w - 34, 38, 7, 0xEC1A2434u);
		}
		font_icon(dicons[i], x + 28, iy + 9, 25, 25, sel ? accent_color : 0xDDF0F4FAu);
		txt(x + 64, iy + 12, 1, 0xFFFFFFFFu, labels[i]);
	}

	if (ota_status_msg[0])
		txt(x + 22, y + h - 54, 1, accent_color, ota_status_msg);
	txt(x + 22, y + h - 28, 1, COLOR_MUTED, "A Selecionar    Back / B Fechar");
}


/* ---- Fase 2.2: Prateleiras verticais por categoria na Home ---- */
enum {
        SERIES_MAX_SHELVES = 4,
        SERIES_SHELF_Y0 = 696,
        SERIES_SHELF_STEP = 266,
        SERIES_TILE_W = 134,
	SERIES_TILE_H = 183,
	SERIES_TILE_GAP = 14
};

typedef struct {
        const char *title;
        uint32_t items[MAX_GAMES];
        uint32_t count;
} SeriesShelf;

static SeriesShelf series_shelves[SERIES_MAX_SHELVES];
static int series_shelf_count = 0;
static int series_shelf_sel[SERIES_MAX_SHELVES];
static float series_shelf_scroll_x[SERIES_MAX_SHELVES];

static void series_add_shelf(const char *title, const uint32_t *items, uint32_t count)
{
        if (count == 0 || series_shelf_count >= SERIES_MAX_SHELVES)
                return;
        SeriesShelf *sh = &series_shelves[series_shelf_count];
        sh->title = title;
        sh->count = count > MAX_GAMES ? MAX_GAMES : count;
        memcpy(sh->items, items, sh->count * sizeof(uint32_t));
        if (series_shelf_sel[series_shelf_count] >= (int)sh->count)
                series_shelf_sel[series_shelf_count] = (int)sh->count - 1;
        if (series_shelf_sel[series_shelf_count] < 0)
                series_shelf_sel[series_shelf_count] = 0;
        series_shelf_count++;
}

static void series_rebuild_shelves(void)
{
        static uint32_t last_all = UINT32_MAX;
        static uint32_t last_gc = UINT32_MAX;
        if (last_all == all_count && last_gc == game_count)
                return;
        last_all = all_count;
        last_gc = game_count;

        uint32_t retail[MAX_GAMES], xbla[MAX_GAMES], folder[MAX_GAMES];
        uint32_t n_retail = 0, n_xbla = 0, n_folder = 0;
        for (uint32_t i = 0; i < all_count; i++) {
                const uint32_t g = all_list[i];
                if (g >= game_count || is_hidden(g))
                        continue;
                const bool is_xbla = (games[g].content_type == 0x000D0000u) ||
                                     (!games[g].folder && (games[g].title_id >> 16) == 0x5841u);
                if (is_xbla)
                        xbla[n_xbla++] = g;
                else if (games[g].folder)
                        folder[n_folder++] = g;
                else
                        retail[n_retail++] = g;
        }
        series_shelf_count = 0;
        series_add_shelf("Xbox 360", retail, n_retail);
        series_add_shelf("Arcade / XBLA", xbla, n_xbla);
        series_add_shelf("Pastas e Homebrew", folder, n_folder);
        if (series_home_row >= 2 && series_home_row - 2 >= series_shelf_count)
                series_home_row = series_shelf_count > 0 ? (1 + series_shelf_count) : 1;
}

static uint32_t series_shelf_focused_game(void)
{
        if (series_home_row < 2)
                return UINT32_MAX;
        const int s = series_home_row - 2;
        if (s < 0 || s >= series_shelf_count || series_shelves[s].count == 0)
                return UINT32_MAX;
        int idx = series_shelf_sel[s];
        if (idx < 0) idx = 0;
        if (idx >= (int)series_shelves[s].count) idx = (int)series_shelves[s].count - 1;
        return series_shelves[s].items[idx];
}

static void series_tick_scroll(void)
{
        float target = 0.0f;
        if (series_home_row >= 2 && series_shelf_count > 0) {
                const int s = series_home_row - 2;
                target = (float)(SERIES_SHELF_Y0 + s * SERIES_SHELF_STEP - 118);
        }
        series_scroll_y += (target - series_scroll_y) * 0.22f;
        if (target == 0.0f && series_scroll_y < 0.5f)
                series_scroll_y = 0.0f;
}

static int32_t series_scroll_offset(void)
{
        return (int32_t)(series_scroll_y + 0.5f);
}

static void series_draw_shelves(void)
{
        const int32_t stride = SERIES_TILE_W + SERIES_TILE_GAP;
        const int32_t view_w = (int32_t)screen_w - 2 * MARGIN_X;
        for (int s = 0; s < series_shelf_count; s++) {
                const SeriesShelf *sh = &series_shelves[s];
                const int32_t sy = SERIES_SHELF_Y0 + s * SERIES_SHELF_STEP;
                const int32_t screen_y = sy + g_dy;
                if (screen_y + SERIES_SHELF_STEP < 60 || screen_y > (int32_t)screen_h + 20)
                        continue;

                const bool row_active = (series_home_row == s + 2);
                const int sel = series_shelf_sel[s];
                const int32_t total_w = (int32_t)sh->count * stride - SERIES_TILE_GAP;
                float max_sx = (float)(total_w - view_w);
                if (max_sx < 0.0f) max_sx = 0.0f;
                float target_sx = (float)(sel * stride - view_w / 3);
                if (target_sx < 0.0f) target_sx = 0.0f;
                if (target_sx > max_sx) target_sx = max_sx;
                series_shelf_scroll_x[s] += (target_sx - series_shelf_scroll_x[s]) * 0.22f;
                const int32_t sx = (int32_t)(series_shelf_scroll_x[s] + 0.5f);

                /* Cabecalho da prateleira + contador */
                txt(MARGIN_X, sy, 1, row_active ? 0xFFFFFFFFu : 0xCCFFFFFFu, sh->title);
                char cnt_buf[16];
                snprintf(cnt_buf, sizeof cnt_buf, "%u", (unsigned)sh->count);
                const int32_t badge_x = MARGIN_X + text_width(FONT_SMALL, sh->title) + 12;
                const int32_t badge_w = text_width(FONT_SMALL, cnt_buf) + 16;
                ct_rrect(badge_x, sy + 2, badge_w, 20, 6, row_active ? accent_color : 0x55FFFFFFu);
                txt(badge_x + 8, sy, 1, row_active ? 0xFFFFFFFFu : 0xDDE0E8F0u, cnt_buf);

                const int32_t ty = sy + 32;
                for (uint32_t i = 0; i < sh->count; i++) {
                        if (row_active && (int)i == sel)
                                continue;
                        const int32_t tx = MARGIN_X + (int32_t)i * stride - sx;
                        if (tx + SERIES_TILE_W < -20 || tx > (int32_t)screen_w + 20)
                                continue;
                        const uint32_t g = sh->items[i];
                        draw_tile(g, tx, ty, SERIES_TILE_W, SERIES_TILE_H, 0.0f, false, false);
                }
                if (row_active && sel >= 0 && sel < (int)sh->count) {
                        const int32_t tx = MARGIN_X + sel * stride - sx;
                        const uint32_t g = sh->items[sel];
                        draw_tile(g, tx, ty, SERIES_TILE_W, SERIES_TILE_H, 1.0f, true, false);
                }
        }
}
