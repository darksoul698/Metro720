#ifndef DASH_FONT_H
#define DASH_FONT_H

#include <stdbool.h>
#include <stdint.h>

// Smooth text from TrueType files (Selawik, in game:\fonts), baked into one texture at start and drawn as batches of
// textured quads. The y of a draw is the top of a line box 20, 40, 40 or 60 pixels tall, as the bitmap font's cells were.

enum {
	FONT_SMALL,
	FONT_MEDIUM,
	FONT_TAB,
	FONT_TITLE,
	FONT_COUNT,
};

// Loads game:/fonts/selawk.ttf and selawkl.ttf and bakes the glyphs and icons into memory: files and the processor only, so
// a thread may do it ahead of font_init, which otherwise does it itself. False if there's no atlas to be had.
bool font_prepare(void);
// Puts the atlas in a texture and makes the shaders and buffers; the GPU must be open. False if a file is missing or something
// failed, in which case nothing here but font_prepare may be used.
bool font_init(void);
void font_close(void);
// Whether font_init worked.
bool font_ready(void);
// Starts a frame's text on a screen of width by height pixels.
void font_begin_frame(uint32_t width, uint32_t height);
// Queues utf8 with its line box's top-left at (x, y), in colour argb (0xAARRGGBB).
void font_draw(int32_t x, int32_t y, int font, uint32_t argb, const char *utf8);
// The pixels utf8 is wide.
int32_t font_width(int font, const char *utf8);
// The same at a size scale times the face's, drawn on a baseline, for text that grows and shrinks.
int32_t font_width_scaled(int font, float scale, const char *utf8);
void font_draw_scaled(int32_t x, int32_t baseline, int font, float scale, uint32_t argb, const char *utf8);
// The icons font_icon draws, in the order of make_icons.py: a controller and a server, which take the colour they're
// drawn in, and the A and Y buttons and the LB and RB bumpers, which keep their own: draw those in 0xFFFFFFFF.
enum {
	ICON_CONTROLLER,
	ICON_SERVER,
	ICON_A,
	ICON_Y,
	ICON_LB,
	ICON_RB,
	ICON_ETHERNET,
	ICON_B,
	ICON_X,
	ICON_ALBUMS,
	ICON_IMAGE,
	ICON_PALETTE,
	ICON_HOME,
	ICON_SPEAKER,
	ICON_PS_CROSS,
	ICON_PS_CIRCLE,
	ICON_PS_SQUARE,
	ICON_PS_TRIANGLE,
	ICON_FOLDER,
	ICON_INSTALL,
	ICON_DISC,
	ICON_TRASH,
	ICON_CHECK,
	ICON_BLUETOOTH,
	ICON_POWER,
	ICON_WIFI,
	ICON_BACK,
	ICON_START,
	ICON_COPY,
	ICON_CUT,
	ICON_PASTE,
	ICON_NEWTAB,
	ICON_RENAME,
	ICON_NEWFOLDER,
	ICON_EXTRACT,
	ICON_SAVETO,
	ICON_INFO,
	ICON_CLOSETAB,
	ICON_PAUSE,
	ICON_PLAY,
	ICON_REMOVE,
	ICON_CHECKLIST,
	ICON_GRID,
	ICON_MAGNET,
	ICON_XMARK,
	ICON_HIDE,
	ICON_TICK,
	ICON_CHEVRON,
	ICON_EXPANDED,
	ICON_COUNT,
};

// Queues an icon in the width by height rectangle whose top-left is (x, y), times colour argb.
void font_icon(int icon, int32_t x, int32_t y, int32_t width, int32_t height, uint32_t argb);
// Queues a soft glow around the rectangle (x, y, w, h), radius pixels thick, fading outward from the full colour argb at the rectangle's edge to nothing.
void font_glow(int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius, uint32_t argb);
// Draws what's queued; called before anything else is drawn, so what's drawn later lies over it.
void font_flush(void);

#endif
void font_set_overscan(float sx, float sy);
