// Damaged and made-up torrent files and magnet links, under the address and undefined-behaviour checkers.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "torrent.h"

int main(int argc, char **argv)
{
	(void)argc;
	static uint8_t seed[1 << 20];
	FILE *f = fopen(argv[1], "rb");
	const size_t n = fread(seed, 1, sizeof seed, f);
	fclose(f);
	srand(1);
	static const char pieces[] = "dleil:0123456789-e";
	int good = 0;
	for (int round = 0; round < 300000; round++) {
		size_t len = rand() % 4 ? n : (size_t)rand() % (n + 1);
		uint8_t *const data = malloc(len ? len : 1);
		memcpy(data, seed, len);
		for (int k = rand() % 8; len && k > 0; k--) {
			const size_t at = (size_t)rand() % (round & 1 && len > 400 ? 400 : len);
			data[at] = rand() % 2 ? (uint8_t)pieces[rand() % (sizeof pieces - 1)] : (uint8_t)rand();
		}
		TorrentPreview look;
		char message[96];
		good += torrent_look(data, len, &look, message, sizeof message);
		free(data);
	}
	static const char *const parts[] = { "magnet:?", "xt=urn:btih:", "0123456789abcdef0123456789abcdef01234567", "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567",
		"&", "dn=", "tr=", "udp%3A%2F%2Fx%3A80", "http://", "%", "%4", "+", "=", "x" };
	for (int round = 0; round < 100000; round++) {
		char uri[3000] = "";
		for (int k = rand() % 20; k > 0 && strlen(uri) < 2800; k--)
			strcat(uri, parts[rand() % (sizeof parts / sizeof parts[0])]);
		TorrentPreview look;
		char message[96];
		good += torrent_look_magnet(uri, &look, message, sizeof message);
	}
	printf("fuzz done, %d accepted\n", good);
	return 0;
}
