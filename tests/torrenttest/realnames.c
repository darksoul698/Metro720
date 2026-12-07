// What the real torrent's files are saved as: all different, within the drive's limits.
#include "torrent.c"

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static int compare(const void *a, const void *b)
{
	return strcasecmp(*(char *const *)a, *(char *const *)b);
}

int main(int argc, char **argv)
{
	(void)argc;
	static uint8_t data[TORRENT_FILE_MAX];
	FILE *const f = fopen(argv[1], "rb");
	const size_t n = fread(data, 1, sizeof data, f);
	fclose(f);
	snprintf(E.state_dir, sizeof E.state_dir, ".");
	const Slice info = be_get(be_whole(data, n), "info");
	Torrent *const t = &E.torrents[0];
	t->used = t->marked = true;
	sha1(info.p, info.len, t->hash);
	snprintf(t->dir, sizeof t->dir, "hdd:/Downloads");
	const char *const problem = take_info(t, info);
	if (problem) {
		puts(problem);
		return 1;
	}
	double before = now();
	if (!name_files(t, NULL))
		return 1;
	printf("%d files named in %.3f s\n", t->file_count, now() - before);
	char **const all = calloc((size_t)t->file_count, sizeof *all);
	int marked = 0, longest_whole = 0, longest_piece = 0, numbered = 0, bad = 0;
	for (int i = 0; i < t->file_count; i++) {
		const char *const leaf = strrchr(t->files[i].path, '/') + 1;
		const bool pieces = name_room(t, i) < FSX_NAME_MAX;
		int *const longest = pieces ? &longest_piece : &longest_whole;
		if ((int)strlen(leaf) > *longest)
			*longest = (int)strlen(leaf);
		marked += t->files[i].mark;
		numbered += t->files[i].mark && !strncmp(leaf, "1_", 2);
		all[i] = t->files[i].path;
	}
	qsort(all, (size_t)t->file_count, sizeof *all, compare);
	for (int i = 1; i < t->file_count; i++)
		bad += !strcasecmp(all[i - 1], all[i]);
	printf("marked %d, longest in pieces %d, longest whole %d, alike %d, marked with a leading number %d\n", marked, longest_piece,
		longest_whole, bad, numbered);
	for (int i = 0; i < 4; i++)
		printf("  %s\n  = %s\n", t->files[i * 7 + 1].name, strrchr(t->files[i * 7 + 1].path, '/') + 1);
	// the same again from what would be saved
	char *const saved = calloc((size_t)t->file_count + 1, 1);
	char **const first = calloc((size_t)t->file_count, sizeof *first);
	for (int i = 0; i < t->file_count; i++) {
		saved[i] = t->files[i].mark ? '1' : '0';
		first[i] = strdup(t->files[i].path);
	}
	free_files(t);
	if (take_info(t, info) || !name_files(t, saved))
		return 1;
	int differ = 0;
	for (int i = 0; i < t->file_count; i++)
		differ += strcmp(first[i], t->files[i].path) != 0;
	printf("named again from the saved marks: %d differ\n", differ);
	return bad || differ || longest_piece > 38 || longest_whole > 42;
}
