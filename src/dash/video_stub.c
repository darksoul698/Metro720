#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "player.h"
#include "video.h"

bool video_prepare(int buffers, uint32_t width, uint32_t height, char *why, size_t why_bytes) {
        (void)buffers;
        (void)width;
        (void)height;
        if (why && why_bytes > 0)
                snprintf(why, why_bytes, "Video player disabled");
        return false;
}

void video_unprepare(void) {}

bool video_prepared(void) {
        return false;
}

Player *video_start(const char *path, const char *language) {
        (void)path;
        (void)language;
        return NULL;
}

void video_stop(Player *player) {
        (void)player;
}

bool video_closing(void) {
        return false;
}

bool video_finished(void) {
        return false;
}

PlayerState video_next(Player *player, uint32_t frame) {
        (void)player;
        (void)frame;
        return PLAYER_FAILED;
}

void video_draw(int size) {
        (void)size;
}

bool video_has_picture(void) {
        return false;
}

void video_forget_picture(void) {}

void video_drawn(uint32_t frame, uint32_t took_us) {
        (void)frame;
        (void)took_us;
}

void video_pacing(VideoPacing *out) {
        if (out)
                memset(out, 0, sizeof *out);
}

void video_pacing_reset(void) {}

void video_log(const char *format, ...) {
        (void)format;
}

Player *player_open(const char *path, const char *language, const PlayerScreen *screen) {
        (void)path;
        (void)language;
        (void)screen;
        return NULL;
}

void player_close(Player *player) {
        (void)player;
}

PlayerState player_state(Player *player) {
        (void)player;
        return PLAYER_FAILED;
}

void player_error(Player *player, char *out, size_t out_bytes) {
        (void)player;
        if (out && out_bytes > 0)
                snprintf(out, out_bytes, "Video player disabled");
}

void player_info(Player *player, PlayerInfo *info) {
        (void)player;
        if (info)
                memset(info, 0, sizeof *info);
}

void player_pause(Player *player, bool pause) {
        (void)player;
        (void)pause;
}

void player_seek(Player *player, double seconds) {
        (void)player;
        (void)seconds;
}

int player_picture(Player *player, double ahead) {
        (void)player;
        (void)ahead;
        return -1;
}

void player_release(Player *player, int slot) {
        (void)player;
        (void)slot;
}

bool player_subtitle(Player *player, double ahead, char *out, size_t out_bytes) {
        (void)player;
        (void)ahead;
        if (out && out_bytes > 0)
                out[0] = '\0';
        return false;
}

double player_position(Player *player) {
        (void)player;
        return 0.0;
}

void player_stats(Player *player, PlayerStats *stats) {
        (void)player;
        if (stats)
                memset(stats, 0, sizeof *stats);
}

int player_audio_tracks(Player *player, PlayerTrack tracks[PLAYER_TRACKS_MAX], int *current) {
        (void)player;
        (void)tracks;
        if (current)
                *current = -1;
        return 0;
}

void player_set_audio(Player *player, int track) {
        (void)player;
        (void)track;
}

int player_subtitle_tracks(Player *player, PlayerTrack tracks[PLAYER_TRACKS_MAX], int *current) {
        (void)player;
        (void)tracks;
        if (current)
                *current = -1;
        return 0;
}

void player_set_subtitle(Player *player, int track) {
        (void)player;
        (void)track;
}
