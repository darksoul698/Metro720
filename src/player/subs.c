#include "subs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	// The most kept of one entry, and the most entries of a track.
	TEXT_MAX = 600,
	CUES_MAX = 20000,
	// How many entries before a time are looked through for ones still showing.
	LOOK_BACK = 64,
};

// An entry with no end of its own shows this long.
static const double DEFAULT_SECONDS = 4.0;

// Takes the markup out of text, in place: <tags>, {\overrides}, and Advanced SubStation's \N, \n and \h. Lines are
// trimmed and empty ones dropped.
static void clean(char *text, bool ass)
{
	char *to = text;
	size_t line = 0;
	for (const char *from = text; *from;) {
		if (*from == '<' && (from[1] == '/' || ((from[1] | 32) >= 'a' && (from[1] | 32) <= 'z')) && strchr(from, '>')) {
			from = strchr(from, '>') + 1;
		} else if (*from == '{' && from[1] == '\\' && strchr(from, '}')) {
			from = strchr(from, '}') + 1;
		} else {
			char c = *from;
			if (ass && c == '\\' && (from[1] == 'N' || from[1] == 'n')) {
				c = '\n';
				from++;
			} else if (ass && c == '\\' && from[1] == 'h') {
				c = ' ';
				from++;
			}
			from++;
			if (c == '\r')
				continue;
			if (c == '\t')
				c = ' ';
			if (c == '\n') {
				while (line && to[-1] == ' ') {
					to--;
					line--;
				}
				if (line)
					*to++ = '\n';
				line = 0;
			} else if (c != ' ' || line) {
				*to++ = c;
				line++;
			}
		}
	}
	while (to > text && (to[-1] == ' ' || to[-1] == '\n'))
		to--;
	*to = 0;
}

// Adds an entry, taking text over, in order of from; one that's there already is left out.
static void add(CueList *list, double from, double to, char *text)
{
	if (!text[0] || list->count >= CUES_MAX) {
		free(text);
		return;
	}
	if (to <= from)
		to = from + DEFAULT_SECONDS;
	int at = list->count;
	while (at > 0 && list->cue[at - 1].from > from)
		at--;
	for (int i = at - 1; i >= 0 && list->cue[i].from > from - 0.002; i--)
		if (!strcmp(list->cue[i].text, text)) {
			free(text);
			return;
		}
	if (list->count == list->room) {
		const int room = list->room ? list->room * 2 : 256;
		Cue *const grown = realloc(list->cue, (size_t)room * sizeof *grown);
		if (!grown) {
			free(text);
			return;
		}
		list->cue = grown;
		list->room = room;
	}
	memmove(list->cue + at + 1, list->cue + at, (size_t)(list->count - at) * sizeof *list->cue);
	list->cue[at] = (Cue){ from, to, text };
	list->count++;
}

// A copy of the first length bytes, cut to TEXT_MAX at a character's start.
static char *copy_of(const uint8_t *data, size_t length)
{
	if (length > TEXT_MAX) {
		length = TEXT_MAX;
		while (length && (data[length] & 0xC0) == 0x80)
			length--;
	}
	char *const text = malloc(length + 1);
	if (text) {
		memcpy(text, data, length);
		text[length] = 0;
	}
	return text;
}

void cues_add_packet(CueList *list, CueKind kind, double from, double to, const uint8_t *data, size_t length)
{
	if (kind == CUE_MP4) {
		if (length < 2)
			return;
		const size_t said = (size_t)data[0] << 8 | data[1];
		data += 2;
		length = said < length - 2 ? said : length - 2;
	} else if (kind == CUE_ASS) {
		// ReadOrder, Layer, Style, Name, MarginL, MarginR, MarginV, Effect, then the text.
		for (int commas = 0; commas < 8; commas++) {
			const uint8_t *const comma = memchr(data, ',', length);
			if (!comma)
				return;
			length -= (size_t)(comma + 1 - data);
			data = comma + 1;
		}
	}
	char *const text = copy_of(data, length);
	if (!text)
		return;
	// A drawing rather than words.
	if (kind == CUE_ASS && (strstr(text, "\\p1") || strstr(text, "\\p2") || strstr(text, "\\p4"))) {
		free(text);
		return;
	}
	clean(text, kind == CUE_ASS);
	add(list, from, to, text);
}

// ---- .srt files

static char *put_utf8(char *to, uint32_t c)
{
	if (c < 0x80) {
		*to++ = (char)c;
	} else if (c < 0x800) {
		*to++ = (char)(0xC0 | c >> 6);
		*to++ = (char)(0x80 | (c & 63));
	} else if (c < 0x10000) {
		*to++ = (char)(0xE0 | c >> 12);
		*to++ = (char)(0x80 | (c >> 6 & 63));
		*to++ = (char)(0x80 | (c & 63));
	} else {
		*to++ = (char)(0xF0 | c >> 18);
		*to++ = (char)(0x80 | (c >> 12 & 63));
		*to++ = (char)(0x80 | (c >> 6 & 63));
		*to++ = (char)(0x80 | (c & 63));
	}
	return to;
}

static bool is_utf8(const uint8_t *data, size_t length)
{
	for (size_t i = 0; i < length;) {
		const uint8_t c = data[i];
		const int more = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
		if (more < 0 || i + (size_t)more >= length)
			return false;
		for (int k = 1; k <= more; k++)
			if ((data[i + (size_t)k] & 0xC0) != 0x80)
				return false;
		i += (size_t)more + 1;
	}
	return true;
}

// Windows-1251 from 0x80 to 0xBF; from 0xC0 on it's the alphabet from U+0410.
static const uint16_t cyrillic[64] = { 0x402, 0x403, 0x201A, 0x453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x409,
	0x2039, 0x40A, 0x40C, 0x40B, 0x40F, 0x452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0xFFFD, 0x2122, 0x459,
	0x203A, 0x45A, 0x45C, 0x45B, 0x45F, 0xA0, 0x40E, 0x45E, 0x408, 0xA4, 0x490, 0xA6, 0xA7, 0x401, 0xA9, 0x404, 0xAB, 0xAC,
	0xAD, 0xAE, 0x407, 0xB0, 0xB1, 0x406, 0x456, 0x491, 0xB5, 0xB6, 0xB7, 0x451, 0x2116, 0x454, 0xBB, 0x458, 0x405, 0x455,
	0x457 };
// Windows-1252 from 0x80 to 0x9F; the rest is Latin-1.
static const uint16_t latin[32] = { 0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160,
	0x2039, 0x152, 0x8D, 0x17D, 0x8F, 0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161,
	0x203A, 0x153, 0x9D, 0x17E, 0x178 };

// The bytes as UTF-8, to be freed.
static char *to_utf8(const uint8_t *data, size_t length)
{
	char *const out = malloc(length * 3 + 1);
	if (!out)
		return NULL;
	char *to = out;
	if (length >= 2 && ((data[0] == 0xFF && data[1] == 0xFE) || (data[0] == 0xFE && data[1] == 0xFF))) {
		const int low = data[0] == 0xFF ? 0 : 1;
		for (size_t i = 2; i + 1 < length; i += 2) {
			uint32_t c = (uint32_t)data[i + (size_t)low] | (uint32_t)data[i + (size_t)(1 - low)] << 8;
			if (c >= 0xD800 && c < 0xDC00 && i + 3 < length) {
				const uint32_t next = (uint32_t)data[i + 2 + (size_t)low] | (uint32_t)data[i + 2 + (size_t)(1 - low)] << 8;
				c = 0x10000 + ((c - 0xD800) << 10) + (next - 0xDC00);
				i += 2;
			}
			if (c)
				to = put_utf8(to, c);
		}
	} else {
		if (length >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
			data += 3;
			length -= 3;
		}
		if (is_utf8(data, length)) {
			memcpy(to, data, length);
			to += length;
		} else {
			// Cyrillic words are runs of high bytes; Latin ones have them singly, between plain letters.
			size_t high = 0, together = 0;
			for (size_t i = 0; i < length; i++)
				if (data[i] >= 0xC0) {
					high++;
					together += (i && data[i - 1] >= 0xC0) || (i + 1 < length && data[i + 1] >= 0xC0);
				}
			const bool russian = together * 2 > high;
			for (size_t i = 0; i < length; i++) {
				const uint8_t c = data[i];
				if (c)
					to = put_utf8(to, c < 0x80 ? c : russian ? (c < 0xC0 ? cyrillic[c - 0x80] : 0x410u + c - 0xC0) :
						c < 0xA0 ? latin[c - 0x80] : c);
			}
		}
	}
	*to = 0;
	return out;
}

// "00:01:02,500" at *at, in seconds.
static bool time_of(const char *at, double *seconds)
{
	unsigned h = 0, m = 0, s = 0, part = 0;
	char mark = 0;
	int digits = 0, end = 0;
	// Only the time is handed to sscanf: it measures the whole string it is given first, here the rest of the file.
	char line[48];
	size_t length = 0;
	while (length < sizeof line - 1 && at[length] && at[length] != '\n') {
		line[length] = at[length];
		length++;
	}
	line[length] = 0;
	if (sscanf(line, " %u:%u:%u%c%n%u%n", &h, &m, &s, &mark, &digits, &part, &end) < 5 || (mark != ',' && mark != '.'))
		return false;
	double fraction = part;
	for (int i = digits; i < end; i++)
		fraction /= 10;
	*seconds = h * 3600.0 + m * 60.0 + s + fraction;
	return true;
}

void cues_load_srt(CueList *list, const uint8_t *data, size_t length)
{
	char *const text = to_utf8(data, length);
	if (!text)
		return;
	for (char *line = text; line && *line;) {
		char *const arrow = strstr(line, "-->");
		if (!arrow)
			break;
		// The line the arrow is on, from its start.
		char *start = arrow;
		while (start > line && start[-1] != '\n')
			start--;
		double from = 0, to = 0;
		const bool timed = time_of(start, &from) && time_of(arrow + 3, &to);
		char *body = strchr(arrow, '\n');
		if (!body)
			break;
		body++;
		// The entry's lines go on to an empty one.
		char *end = body;
		while (*end) {
			char *const next = strchr(end, '\n');
			const size_t size = next ? (size_t)(next - end) : strlen(end);
			if (!size || (size == 1 && *end == '\r'))
				break;
			end = next ? next + 1 : end + size;
		}
		if (timed) {
			char *const words = copy_of((const uint8_t *)body, (size_t)(end - body));
			if (words) {
				clean(words, false);
				add(list, from, to, words);
			}
		}
		line = end;
	}
	free(text);
}

bool cues_at(const CueList *list, double time, char *out, size_t out_bytes)
{
	// The first entry that starts after the time.
	int low = 0, high = list->count;
	while (low < high) {
		const int middle = (low + high) / 2;
		if (list->cue[middle].from <= time)
			low = middle + 1;
		else
			high = middle;
	}
	size_t used = 0;
	out[0] = 0;
	for (int i = low > LOOK_BACK ? low - LOOK_BACK : 0; i < low; i++) {
		if (list->cue[i].to <= time)
			continue;
		const size_t size = strlen(list->cue[i].text);
		if (used + size + 2 > out_bytes)
			break;
		if (used)
			out[used++] = '\n';
		memcpy(out + used, list->cue[i].text, size + 1);
		used += size;
	}
	return used > 0;
}

void cues_free(CueList *list)
{
	for (int i = 0; i < list->count; i++)
		free(list->cue[i].text);
	free(list->cue);
	*list = (CueList){ 0 };
}
