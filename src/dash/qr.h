#ifndef DASH_QR_H
#define DASH_QR_H

// A QR code for a short text: version 3 (29 squares a side) at error correction level L, in bytes, 53 at the most.

#include <stdbool.h>
#include <stdint.h>

enum { QR_SIDE = 29, QR_TEXT_MAX = 53 };

// modules[row * QR_SIDE + column] is 1 for a dark square. False if the text is too long.
bool qr_make(const char *text, uint8_t modules[QR_SIDE * QR_SIDE]);

#endif
