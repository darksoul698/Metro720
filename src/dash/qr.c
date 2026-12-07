#include "qr.h"

#include <string.h>

enum { DATA = 55, CHECK = 15 };

// Multiplication in GF(256) with the polynomial QR codes use.
static uint8_t times(uint8_t a, uint8_t b)
{
	unsigned r = 0;
	for (int i = 7; i >= 0; i--) {
		r = (r << 1) ^ ((r >> 7) * 0x11D);
		r ^= ((b >> i) & 1u) * a;
	}
	return (uint8_t)r;
}

// The Reed-Solomon bytes that follow the data.
static void check_bytes(const uint8_t data[DATA], uint8_t out[CHECK])
{
	uint8_t divisor[CHECK] = { 0 };
	divisor[CHECK - 1] = 1;
	uint8_t root = 1;
	for (int i = 0; i < CHECK; i++) {
		for (int j = 0; j < CHECK; j++) {
			divisor[j] = times(divisor[j], root);
			if (j + 1 < CHECK)
				divisor[j] ^= divisor[j + 1];
		}
		root = times(root, 2);
	}
	memset(out, 0, CHECK);
	for (int i = 0; i < DATA; i++) {
		const uint8_t factor = data[i] ^ out[0];
		memmove(out, out + 1, CHECK - 1);
		out[CHECK - 1] = 0;
		for (int j = 0; j < CHECK; j++)
			out[j] ^= times(divisor[j], factor);
	}
}

typedef struct {
	uint8_t *modules;
	uint8_t fixed[QR_SIDE * QR_SIDE];
} Grid;

static void fix(Grid *g, int column, int row, int dark)
{
	if (column < 0 || row < 0 || column >= QR_SIDE || row >= QR_SIDE)
		return;
	g->modules[row * QR_SIDE + column] = (uint8_t)(dark != 0);
	g->fixed[row * QR_SIDE + column] = 1;
}

// A finder pattern with its white surround, centred on (x, y).
static void finder(Grid *g, int x, int y)
{
	for (int dy = -4; dy <= 4; dy++)
		for (int dx = -4; dx <= 4; dx++) {
			const int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy, ring = ax > ay ? ax : ay;
			fix(g, x + dx, y + dy, ring != 2 && ring != 4);
		}
}

bool qr_make(const char *text, uint8_t modules[QR_SIDE * QR_SIDE])
{
	const size_t length = strlen(text);
	if (length > QR_TEXT_MAX)
		return false;
	// The data: byte mode, the length, the text, an end mark, and filling.
	uint8_t data[DATA] = { 0 };
	size_t bits = 0;
#define PUT(value, count) \
	for (int b = (count) - 1; b >= 0; b--, bits++) \
	data[bits / 8] |= (uint8_t)((((value) >> b) & 1u) << (7 - bits % 8))
	PUT(4u, 4);
	PUT((unsigned)length, 8);
	for (size_t i = 0; i < length; i++)
		PUT((unsigned)(uint8_t)text[i], 8);
#undef PUT
	// The four bits of the end mark are zeros, which are there already.
	size_t used = (bits + 4 + 7) / 8;
	if (used > DATA)
		used = DATA;
	for (size_t i = used, n = 0; i < DATA; i++, n++)
		data[i] = n % 2 ? 0x11 : 0xEC;
	uint8_t all[DATA + CHECK];
	memcpy(all, data, DATA);
	check_bytes(data, all + DATA);

	Grid g;
	g.modules = modules;
	memset(modules, 0, QR_SIDE * QR_SIDE);
	memset(g.fixed, 0, sizeof g.fixed);
	for (int i = 0; i < QR_SIDE; i++) {
		fix(&g, 6, i, i % 2 == 0);
		fix(&g, i, 6, i % 2 == 0);
	}
	finder(&g, 3, 3);
	finder(&g, QR_SIDE - 4, 3);
	finder(&g, 3, QR_SIDE - 4);
	// The one alignment pattern.
	for (int dy = -2; dy <= 2; dy++)
		for (int dx = -2; dx <= 2; dx++) {
			const int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
			fix(&g, 22 + dx, 22 + dy, (ax > ay ? ax : ay) != 1);
		}
	// The format: level L, mask 0, twice.
	const unsigned format = 0x77C4;
#define F(i) ((format >> (i)) & 1u)
	for (int i = 0; i <= 5; i++)
		fix(&g, 8, i, F(i));
	fix(&g, 8, 7, F(6));
	fix(&g, 8, 8, F(7));
	fix(&g, 7, 8, F(8));
	for (int i = 9; i < 15; i++)
		fix(&g, 14 - i, 8, F(i));
	for (int i = 0; i < 8; i++)
		fix(&g, QR_SIDE - 1 - i, 8, F(i));
	for (int i = 8; i < 15; i++)
		fix(&g, 8, QR_SIDE - 15 + i, F(i));
#undef F
	fix(&g, 8, QR_SIDE - 8, 1);
	// The bytes, up and down in pairs of columns from the right, masked.
	size_t at = 0;
	for (int right = QR_SIDE - 1; right >= 1; right -= 2) {
		if (right == 6)
			right = 5;
		for (int step = 0; step < QR_SIDE; step++) {
			for (int j = 0; j < 2; j++) {
				const int column = right - j;
				const bool upward = ((right + 1) & 2) == 0;
				const int row = upward ? QR_SIDE - 1 - step : step;
				if (g.fixed[row * QR_SIDE + column])
					continue;
				int dark = 0;
				if (at < (size_t)(DATA + CHECK) * 8) {
					dark = (all[at / 8] >> (7 - at % 8)) & 1;
					at++;
				}
				modules[row * QR_SIDE + column] = (uint8_t)(dark ^ ((row + column) % 2 == 0));
			}
		}
	}
	return true;
}
