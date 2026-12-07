#ifndef DASH_VIDEO_H
#define DASH_VIDEO_H

// The dashboard's side of playing a video: the memory the pictures wait in, the shader that turns them into colours, which picture
// is on screen, and closing the player without stopping the dashboard's drawing. What is drawn over the picture is main.c's.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "player.h"

// How a picture that isn't the screen's shape is shown.
enum { VIDEO_FIT, VIDEO_FILL, VIDEO_STRETCH, VIDEO_ORIGINAL, VIDEO_SIZES };

typedef struct {
	// How many pictures were on screen for 1, 2, 3, 4, and 5 or more refreshes, pauses and the start left out.
	uint32_t held[5];
	// Drawing a frame, from the screen's being ready for it: the longest, and how many took too long.
	uint32_t draw_most_us, draw_slow;
	// Keeping a picture: how many, how long they took in all and the longest, in microseconds.
	uint32_t kept, keep_total_us, keep_most_us;
} VideoPacing;

// Makes the pictures' memory and the shaders, once the display is open; false with a reason if the console can't. buffers is how
// many the display swaps among, and width and height its size. Safe to call again while it is made.
bool video_prepare(int buffers, uint32_t width, uint32_t height, char *why, size_t why_bytes);
// Gives the memory back, once no player is open and the graphics processor is done with it.
void video_unprepare(void);
bool video_prepared(void);

// Starts opening path; NULL if it can't start. The player's threads and FFmpeg's are spread over the console's hardware threads.
Player *video_start(const char *path, const char *language);
// Closes the player on a thread of its own, so that drawing goes on. video_closing is true until that is over (and the sound
// driver free again); then video_finish must be called once.
void video_stop(Player *player);
bool video_closing(void);
// True once, when a close has ended.
bool video_finished(void);

// Once a refresh, before drawing: gives back the pictures the screen has done with and takes the one due next. Gives the state.
PlayerState video_next(Player *player, uint32_t frame);
// Draws the picture due, in the whole screen, in the way size says.
void video_draw(int size);
// Whether there is a picture to draw.
bool video_has_picture(void);
// Forgets the picture on screen, as for another file.
void video_forget_picture(void);
// Notes how long drawing a frame took, for the pacing.
void video_drawn(uint32_t frame, uint32_t took_us);
void video_pacing(VideoPacing *out);
void video_pacing_reset(void);

// Adds a line to game:/logs/video.log.
void video_log(const char *format, ...) __attribute__((format(printf, 1, 2)));

#endif
