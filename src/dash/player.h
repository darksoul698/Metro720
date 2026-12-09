#ifndef METRO_PLAYER_H
#define METRO_PLAYER_H

// Plays one video file: reads it, decodes picture and sound on threads of its own, feeds the sound to the console and
// says which picture and which subtitle are due. Drawing is the caller's, so the dashboard can put them where it likes.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct AVFrame AVFrame;

enum {
	// The most pictures the caller may keep ready, and the fewest the player works with.
	PLAYER_SLOTS_MAX = 24,
	PLAYER_SLOTS_MIN = 6,
	// The most sound or subtitle tracks offered.
	PLAYER_TRACKS_MAX = 12,
};

typedef struct {
	// Keeps a decoded picture in slot, from the player's picture thread; false if it can't be shown, which ends playing
	// with the reason in why.
	bool (*store)(void *context, int slot, const AVFrame *frame, char *why, size_t why_bytes);
	void *context;
	int slots;
} PlayerScreen;

typedef enum {
	// Reading the file's start and filling up.
	PLAYER_OPENING,
	// Going to another place, and filling up there; the picture from before stays.
	PLAYER_SEEKING,
	PLAYER_PLAYING,
	PLAYER_PAUSED,
	PLAYER_ENDED,
	PLAYER_FAILED,
} PlayerState;

typedef struct {
	// 0 until the file is open.
	int width, height;
	// Seconds; 0 where the file doesn't say.
	double duration;
	double frames_a_second;
	char video[48];
	// The sound track playing; empty without sound.
	char audio[96];
	// 2 or 6, as sent to the console; 0 without sound.
	int audio_channels;
} PlayerInfo;

typedef struct {
	char name[80];
} PlayerTrack;

typedef struct {
	uint32_t decoded;
	// Handed to the caller to show.
	uint32_t shown;
	// Decoded too late to show, or passed over because a newer one was due.
	uint32_t late;
	uint32_t passed;
	uint32_t errors;
	// Times the sound ran out while playing.
	uint32_t starved;
	// Places gone to, places that couldn't be gone to, and the time the last took from asking to playing, in ms.
	uint32_t seeks, seeks_failed, seek_ms;
	uint32_t ready;
	uint32_t audio_buffered_ms;
	uint32_t read_buffered_kb;
	// How far the last picture shown was from the sound's time when it was handed out, in ms, and the largest since the
	// start: positive is the picture behind.
	int32_t last_behind_ms, most_behind_ms;
	uint64_t bytes_read;
} PlayerStats;

typedef struct Player Player;

// Starts opening path ("hdd:/..."); NULL only without memory. language, "eng" say, picks the sound and subtitle tracks
// in that language where there are some. Subtitles start on if there are any: an .srt file beside the video with its
// name, or a text track inside it.
Player *player_open(const char *path, const char *language, const PlayerScreen *screen);
void player_close(Player *player);
PlayerState player_state(Player *player);
// Why it failed.
void player_error(Player *player, char *out, size_t out_bytes);
void player_info(Player *player, PlayerInfo *info);
void player_pause(Player *player, bool pause);
// Goes to seconds from the start. It lands on the nearest place the file can be taken up from, the way asked for:
// usually within a few seconds. Paused, it stays paused there.
void player_seek(Player *player, double seconds);
// For the drawing thread, once a refresh: the slot of the picture to draw, or -1 before there is one. ahead is the
// seconds until what's drawn now is on the screen, so the picture is the one due then. When it answers another slot
// than before, the one before stays the caller's until player_release, once nothing draws it any more.
int player_picture(Player *player, double ahead);
void player_release(Player *player, int slot);
// The subtitle to draw with that picture, lines split by '\n'; false if there's none.
bool player_subtitle(Player *player, double ahead, char *out, size_t out_bytes);
// Seconds from the start; while seeking, the place being gone to.
double player_position(Player *player);
void player_stats(Player *player, PlayerStats *stats);
// The sound tracks, how many, and which plays.
int player_audio_tracks(Player *player, PlayerTrack tracks[PLAYER_TRACKS_MAX], int *current);
// Changes the sound track, keeping the place.
void player_set_audio(Player *player, int track);
// The subtitle tracks, how many, and which shows, -1 for none.
int player_subtitle_tracks(Player *player, PlayerTrack tracks[PLAYER_TRACKS_MAX], int *current);
void player_set_subtitle(Player *player, int track);

#endif
