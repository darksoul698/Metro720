#ifndef DASH_SFX_H
#define DASH_SFX_H

#include <stdbool.h>
#include <stdint.h>

// The dashboard's sound effects, made from sine tones and fed to the kernel's audio driver by a thread of their own.
enum {
	SFX_MOVE,
	SFX_TAB,
	SFX_SELECT,
	SFX_OPEN,
	SFX_BACK,
	SFX_LAUNCH,
	SFX_START,
	SFX_LIST,
	SFX_COUNT,
};

// Reads the sounds' files into memory ahead of sfx_init, which reads any that aren't; a thread may do it before then.
void sfx_preload(void);
// Opens the audio driver and starts the feeder; false if either failed, in which case sfx_play does nothing.
bool sfx_init(void);
// Starts a sound; safe to call from any thread, and cheap.
void sfx_play(int id);
// Sets how loud the sounds are, 0 to 100 percent; 100 plays them as recorded.
void sfx_set_volume(int percent);
// How many sounds have started, and how long after being asked for, on average and at most, in milliseconds.
void sfx_stats(uint32_t *count, float *avg_ms, float *max_ms);
// Stops the feeder and closes the driver, as before a game starts.
void sfx_close(void);

#endif
