// PC test of the file jobs and the phone page: ops copy|move|delete <dest> <paths...>; ops web <port> <seconds>
#define _DEFAULT_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "fileops.h"
#include "tweb.h"

int main(int argc, char **argv)
{
	signal(SIGPIPE, SIG_IGN);
	if (!strcmp(argv[1], "web")) {
		if (!tweb_start(atoi(argv[2]), "4321"))
			return 2;
		for (int i = 0; i < atoi(argv[3]) * 10; i++) {
			usleep(100000);
			TwebItem item;
			while (tweb_take(&item)) {
				printf("took %s \"%s\" %llu\n", item.magnet ? "magnet" : "file", item.look.name, (unsigned long long)item.look.size);
				fflush(stdout);
				free(item.data);
			}
		}
		tweb_stop();
		return 0;
	}
	const FileOpKind kind = !strcmp(argv[1], "copy") ? FILEOP_COPY : !strcmp(argv[1], "move") ? FILEOP_MOVE : !strcmp(argv[1], "extract") ? FILEOP_EXTRACT : FILEOP_DELETE;
	fileop_start(kind, (const char *const *)argv + 3, argc - 3, argv[2]);
	FileOpStatus s;
	do {
		usleep(10000);
		fileop_status(&s);
	} while (s.state == FILEOP_RUNNING);
	fileop_stop();
	printf("%d %llu/%llu %s\n", s.state, (unsigned long long)s.done, (unsigned long long)s.total, s.message);
	return s.state != FILEOP_DONE;
}
