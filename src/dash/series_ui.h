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

static void series_draw_hero_bg(void)
{
        if (!bg_texture_made || series_hero_alpha <= 0.01f)
                return;
        draw_quad(&bg_texture, 0, 0, (int32_t)screen_w, (int32_t)screen_h, 0.0f, 0.0f, 1.0f, 1.0f, series_hero_alpha * g_alpha);
        /* Degrade escuro na metade inferior para manter leitura das capas e cards */
        enum { STEPS = 18 };
        const int32_t y0 = 210, h_total = (int32_t)screen_h - y0;
        for (int i = 0; i < STEPS; i++) {
                const int32_t ya = y0 + h_total * i / STEPS;
                const int32_t yb = y0 + h_total * (i + 1) / STEPS;
                const float t = (float)(i + 1) / (float)STEPS;
                const uint32_t a = (uint32_t)(t * t * 215.0f * series_hero_alpha);
                rect(0, ya, (int32_t)screen_w, yb - ya, (a << 24) | 0x000A0E16u);
        }
}

static int series_cpu_c = 0;
static int series_gpu_c = 0;
static uint32_t series_temp_tick = 0;

static void series_poll_temps(void)
{
        if (series_temp_tick++ % 120u != 0u)
                return;
        HANDLE kernel = 0;
        void *addr = NULL;
        if (NT_SUCCESS(XexGetModuleHandle("xboxkrnl.exe", &kernel)) && kernel &&
            NT_SUCCESS(XexGetProcedureAddress(kernel, 0x29, &addr)) && addr) {
                typedef void (*SmcFn)(uint8_t *, uint8_t *);
                uint8_t tx[16] = { 0x07 };
                uint8_t rx[16] = { 0 };
                ((SmcFn)addr)(tx, rx);
                const int cpu = (int)rx[2];
                const int gpu = (int)rx[4];
                if (cpu >= 15 && cpu <= 115)
                        series_cpu_c = cpu;
                if (gpu >= 15 && gpu <= 115)
                        series_gpu_c = gpu;
        }
}

static void series_draw_top_bar(uint32_t active_tab, bool lib_open)
{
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

        /* Telemetria discreta abaixo do relogio (SMC CPU/GPU + modo de video) */
        series_poll_temps();
        char hw_line[64];
        if (series_cpu_c > 0 && series_gpu_c > 0)
                snprintf(hw_line, sizeof hw_line, "CPU %d\xC2\xB0" "C  GPU %d\xC2\xB0" "C  %s",
                         series_cpu_c, series_gpu_c, (fb_w == 1920) ? "1080p" : "720p");
        else
                snprintf(hw_line, sizeof hw_line, "%ux%u", (unsigned)fb_w, (unsigned)fb_h);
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
                font_icon(icons[i], x + card_w / 2 - 16, card_y + 16, 32, 32, focused ? accent_color : 0xDDF0F4FAu);
                txt(x + 18, card_y + 62, 1, COLOR_TEXT, titles[i]);
                txt(x + 18, card_y + 84, 1, COLOR_MUTED, subs[i]);
        }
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
        const uint32_t dim_a = (uint32_t)(series_drawer_e * 145.0f);
        rect(0, 0, (int32_t)screen_w, (int32_t)screen_h, dim_a << 24);

        const int32_t w = 368, h = (int32_t)screen_h - 32;
        const int32_t x = 16 - (int32_t)((1.0f - series_drawer_e) * 400.0f);
        const int32_t y = 16;

        ct_rrect(x, y, w, h, 14, 0xF2151B26u);
        /* Brilho suave na cor de destaque na base do menu lateral */
        const uint32_t rgb = accent_color & 0x00FFFFFFu;
        for (int b = 0; b < 14; b++) {
                const int32_t by = y + h - 140 + b * 10;
                const uint32_t ba = (uint32_t)((b + 1) * 5);
                rect(x + 4, by, w - 8, 10, (ba << 24) | rgb);
        }

        char gamer[32] = "Jogador";
        if (XamUserGetSigninState(0) != 0)
                (void)XamUserGetName(0, gamer, sizeof gamer);
        ct_circle(x + 44, y + 46, 22, mix_color(accent_color, 0xFF202A3A, 0.35f));
        font_icon(ICON_CONTROLLER, x + 28, y + 30, 32, 32, 0xFFFFFFFF);
        txt(x + 78, y + 30, 2, COLOR_TEXT, gamer);
        char dr_sub[64];
        snprintf(dr_sub, sizeof dr_sub, "Metro 720 %s · %s", METRO720_VERSION, (fb_w == 1920) ? "1080p" : "720p");
        txt(x + 78, y + 56, 1, accent_color, dr_sub);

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
                const int32_t iy = y + 96 + i * 54 + (i >= 5 ? 16 : 0);
                if (i == 5)
                        rect(x + 22, iy - 10, w - 44, 1, 0x28FFFFFFu);
                const bool sel = (i == series_drawer_sel);
                if (sel) {
                        ct_rrect(x + 14, iy, w - 28, 46, 10, accent_color);
                        ct_rrect(x + 17, iy + 3, w - 34, 40, 8, 0xE81C2636u);
                }
                font_icon(dicons[i], x + 28, iy + 10, 26, 26, sel ? accent_color : 0xDDF0F4FAu);
                txt(x + 66, iy + 13, 1, COLOR_TEXT, labels[i]);
        }

        if (ota_status_msg[0]) {
                ct_rrect(x + 14, y + h - 66, w - 28, 30, 8, 0xEE1F2B3Eu);
                txt(x + 24, y + h - 59, 1, 0xFFFFFFFFu, ota_status_msg);
        }
        txt(x + 22, y + h - 30, 1, COLOR_MUTED, "A Selecionar    Back / B Fechar");
}
