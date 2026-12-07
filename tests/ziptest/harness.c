// PC test: harness iso <image> <out>   converts a plain image; harness zip <zip> <out> <work>   converts from a zip.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "iso2god.h"
#include "zipiso.h"

static int64_t file_read(void *context, uint64_t offset, void *buffer, size_t len)
{
	FILE *const f = context;
	if (fseeko(f, (off_t)offset, SEEK_SET) != 0)
		return -1;
	const size_t got = fread(buffer, 1, len, f);
	return ferror(f) ? -1 : (int64_t)got;
}

static int64_t pipe_read(void *context, void *buffer, size_t len, char *message, size_t message_bytes)
{
	ZipPipe *const pipe = context;
	const int64_t got = zip_pipe_read(pipe, buffer, len);
	if (got < 0)
		snprintf(message, message_bytes, "%s", pipe->message);
	return got;
}

static void *produce(void *argument)
{
	zip_pipe_produce(argument);
	return NULL;
}

int main(int argc, char **argv)
{
	static Iso2GodProgress progress;
	FILE *const f = fopen(argv[2], "rb");
	if (!f)
		return 2;
	fseeko(f, 0, SEEK_END);
	const uint64_t size = (uint64_t)ftello(f);
	mkdir(argv[3], 0777);
	if (!strcmp(argv[1], "iso")) {
		const Iso2GodSource source = { file_read, f, size };
		const int result = iso2god_convert(&source, argv[3], "Test Game", &progress);
		printf("plain: %d %s\n", result, progress.message);
		return result != 0;
	}
	static ZipEntry entries[8];
	const int count = zip_list_isos(file_read, f, size, entries, 8);
	if (count <= 0) {
		printf("zip: no image listed (%d)\n", count);
		return 1;
	}
	static ZipPipe pipe;
	if (!zip_pipe_open(&pipe, file_read, f, &entries[0]))
		return 2;
	pthread_t thread;
	pthread_create(&thread, NULL, produce, &pipe);
	if (argc > 5)
		progress.cancel = true;
	const Iso2GodStream stream = { pipe_read, &pipe, entries[0].bytes };
	const int result = iso2god_convert_stream(&stream, argv[4], argv[3], "Test Game", NULL, NULL, &progress);
	zip_pipe_stop(&pipe);
	pthread_join(thread, NULL);
	zip_pipe_close(&pipe);
	printf("zip [%s, %llu bytes, method %u, %d listed]: %d %s\n", entries[0].name, (unsigned long long)entries[0].bytes,
		entries[0].method, count, result, progress.message);
	return result != 0;
}
