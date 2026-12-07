// PC test: harness <state dir> <save dir> <seconds> [add <file> | magnet <uri>] [peer ip port] [port n] [seed ratio] [down limit]
#define _DEFAULT_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "torrent.h"

static void log_line(const char *line)
{
	puts(line);
	fflush(stdout);
}

int main(int argc, char **argv)
{
	signal(SIGPIPE, SIG_IGN);
	const char *add = NULL, *magnet = NULL;
	TorrentLimits limits = { 0, 0, 3, 0, false };
	int delete_after = 0;
	// The torrent watched, by the start of its hash; the first one without.
	const char *target = NULL;
	int seconds = atoi(argv[3]), stay = 0, ask = 0;
	const char *select = NULL, *pick = NULL, *reselect = NULL, *drop_select = NULL, *drop_remove = NULL;
	int watch = 0;
	for (int i = 4; i < argc; i++) {
		if (!strcmp(argv[i], "add"))
			add = argv[++i];
		else if (!strcmp(argv[i], "magnet"))
			magnet = argv[++i];
		else if (!strcmp(argv[i], "peer")) {
			torrent_test_peer(argv[i + 1], atoi(argv[i + 2]));
			i += 2;
		} else if (!strcmp(argv[i], "dht")) {
			torrent_test_dht(argv[i + 1], atoi(argv[i + 2]));
			i += 2;
		} else if (!strcmp(argv[i], "port"))
			torrent_test_port(atoi(argv[++i]));
		else if (!strcmp(argv[i], "limit"))
			limits.down_limit = (uint32_t)atoi(argv[++i]);
		else if (!strcmp(argv[i], "split"))
			limits.split = true;
		else if (!strcmp(argv[i], "delete"))
			delete_after = 1;
		else if (!strcmp(argv[i], "remove"))
			delete_after = 2;
		else if (!strcmp(argv[i], "target"))
			target = argv[++i];
		else if (!strcmp(argv[i], "stay"))
			stay = 1;
		else if (!strcmp(argv[i], "ask"))
			ask = 1;
		else if (!strcmp(argv[i], "select"))
			select = argv[++i];
		else if (!strcmp(argv[i], "pick"))
			pick = argv[++i];
		else if (!strcmp(argv[i], "reselect"))
			reselect = argv[++i];
		else if (!strcmp(argv[i], "drop")) {
			drop_select = argv[++i];
			drop_remove = argv[++i];
		} else if (!strcmp(argv[i], "watch"))
			watch = 1;
	}
	torrent_set_limits(&limits);
	if (!torrent_start(argv[1], log_line, NULL))
		return 2;
	char message[96] = "";
	usleep(300000);
	if (add) {
		static uint8_t data[TORRENT_FILE_MAX];
		FILE *f = fopen(add, "rb");
		const size_t n = f ? fread(data, 1, sizeof data, f) : 0;
		if (f)
			fclose(f);
		if (!torrent_add(data, n, argv[2], select, message, sizeof message))
			printf("add refused: %s\n", message);
	}
	if (magnet && !torrent_add_magnet(magnet, argv[2], ask, message, sizeof message))
		printf("magnet refused: %s\n", message);
	static const char *const states[] = { "checking", "metadata", "queued", "downloading", "paused", "seeding", "finished", "failed", "choosing" };
	int result = 1;
	for (int t = 0; t < seconds * 2; t++) {
		usleep(500000);
		TorrentInfo info[TORRENT_MAX];
		int n = torrent_snapshot(info, TORRENT_MAX);
		if (target) {
			int found = 0;
			for (int i = 0; i < n && !found; i++) {
				char hex[41];
				for (int k = 0; k < 20; k++)
					snprintf(hex + k * 2, 3, "%02x", info[i].hash[k]);
				if (!strncmp(hex, target, strlen(target))) {
					info[0] = info[i];
					found = 1;
				}
			}
			n = found;
		}
		if (reselect && n) {
			torrent_select(info[0].hash, reselect);
			reselect = NULL;
			usleep(600000);
			continue;
		}
		if (n && info[0].state == TORRENT_CHOOSING && pick) {
			TorrentFile *files;
			char *chosen;
			const int count = torrent_saved_files(argv[1], info[0].hash, &files, &chosen);
			printf("choosing: %d files known, %llu bytes had, first %s\n", count, (unsigned long long)info[0].done,
				count > 0 ? files[0].path : "-");
			if (count > 0) {
				free(files);
				free(chosen);
			}
			sleep(2);
			torrent_snapshot(info, TORRENT_MAX);
			printf("still choosing: %d, %llu bytes had\n", info[0].state == TORRENT_CHOOSING, (unsigned long long)info[0].done);
			torrent_select(info[0].hash, pick);
			pick = NULL;
			usleep(600000);
			continue;
		}
		if (n && t % 4 == 0)
			printf("  %s: %s %llu/%llu peers %d down %u up %llu %s\n", info[0].name, states[info[0].state],
				(unsigned long long)info[0].done, (unsigned long long)info[0].size, info[0].peers, info[0].down_rate,
				(unsigned long long)info[0].uploaded, info[0].message);
		if (n && info[0].left_out && t == 0)
			printf("left out: %d\n", info[0].left_out);
		if (n && info[0].size && info[0].done == info[0].size && (info[0].state == TORRENT_SEEDING || info[0].state == TORRENT_FINISHED)) {
			result = 0;
			if (watch || drop_select) {
				// How much of each file there is, then a new choice with some files taken off the drive, and how it stands.
				TorrentFile *files = NULL;
				char *chosen = NULL;
				uint64_t done[64];
				const int count = torrent_saved_files(argv[1], info[0].hash, &files, &chosen);
				torrent_watch(info[0].hash);
				for (int round = 0; round < (drop_select ? 2 : 1); round++) {
					int got = -1;
					for (int k = 0; k < 8 && got < 0; k++) {
						sleep(1);
						got = torrent_file_done(info[0].hash, done, 64);
					}
					printf("files %d, progress known for %d:", count, got);
					for (int f = 0; f < got && f < count; f++)
						printf(" %llu/%llu", (unsigned long long)done[f], (unsigned long long)files[f].size);
					printf("\n");
					if (round == 0 && drop_select) {
						torrent_select_delete(info[0].hash, drop_select, drop_remove);
						sleep(3);
						n = torrent_snapshot(info, TORRENT_MAX);
						printf("after the new choice: %s %llu/%llu\n", states[info[0].state], (unsigned long long)info[0].done,
							(unsigned long long)info[0].size);
					}
				}
				torrent_watch(NULL);
				free(files);
				free(chosen);
				break;
			}
			if (!stay) {
				printf("complete after %.1f s\n", t / 2.0);
				if (delete_after) {
					torrent_command(info[0].hash, delete_after == 1 ? TORRENT_DELETE : TORRENT_REMOVE);
					usleep(800000);
				}
				break;
			}
		}
		if (n && info[0].state == TORRENT_FAILED)
			break;
	}
	torrent_stop();
	return result;
}
