#ifndef DASH_TWEB_H
#define DASH_TWEB_H

// The page a phone or a computer on the same network opens to send a .torrent file or a magnet link, and to see the
// downloads. A PIN shown on the TV is asked for; five wrong ones shut it for a minute.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "torrent.h"

typedef struct {
	bool magnet;
	// The file, or the link with its end mark; the taker frees it.
	uint8_t *data;
	size_t len;
	TorrentPreview look;
} TwebItem;

bool tweb_start(int port, const char *pin);
void tweb_stop(void);
bool tweb_running(void);
// The oldest thing sent that nobody has taken yet.
bool tweb_take(TwebItem *item);

#endif
