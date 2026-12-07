#ifndef METRO_SUBS_H
#define METRO_SUBS_H

// Text subtitles: lines of UTF-8 with the time each shows from and to, from the packets of a track inside a video or
// from an .srt file beside it.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
	double from, to;
	char *text;
} Cue;

// In order of from.
typedef struct {
	Cue *cue;
	int count, room;
} CueList;

// How a track's packets hold their text.
typedef enum {
	// As .srt and WebVTT have it.
	CUE_PLAIN,
	// Advanced SubStation's line, fields before the text.
	CUE_ASS,
	// MP4's timed text: two bytes of length, then the text.
	CUE_MP4,
} CueKind;

// Adds a packet's text, unless it's there already or has nothing to show.
void cues_add_packet(CueList *list, CueKind kind, double from, double to, const uint8_t *data, size_t length);
// Adds every entry of an .srt file's bytes, in UTF-8, UTF-16 with its mark, or the Windows Latin or Cyrillic set.
void cues_load_srt(CueList *list, const uint8_t *data, size_t length);
// The text showing at time, entries below one another; false if none.
bool cues_at(const CueList *list, double time, char *out, size_t out_bytes);
void cues_free(CueList *list);

#endif
