#ifdef FSX_POSIX
#define _DEFAULT_SOURCE
#endif

#include "fileops.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "fsx.h"
#include "zipiso.h"

enum { DEPTH_MAX = 16, COPY_BYTES = 1024 * 1024 };

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static FileOpStatus status;
static volatile bool cancel;
static pthread_t thread;
static bool thread_made;
static char **paths_list;
static int paths_count;
static char dest_dir[FSX_PATH];
static uint8_t *buffer;

static void say(const char *message)
{
	pthread_mutex_lock(&lock);
	if (!status.message[0])
		snprintf(status.message, sizeof status.message, "%s", message);
	pthread_mutex_unlock(&lock);
}

static bool fail_on(const char *what, const char *path)
{
	char text[128];
	const char *const name = strrchr(path, '/');
	snprintf(text, sizeof text, "%s %.80s", what, name && name[1] ? name + 1 : path);
	say(text);
	return false;
}

static const char *base_name(const char *path)
{
	const char *const slash = strrchr(path, '/');
	return slash ? slash + 1 : path;
}

// The names in a folder, taken before anything in it changes.
typedef struct {
	char **names;
	int count;
} Names;

static void names_free(Names *n)
{
	for (int i = 0; i < n->count; i++)
		free(n->names[i]);
	free(n->names);
	n->names = NULL;
	n->count = 0;
}

static bool names_read(const char *path, Names *out)
{
	out->names = NULL;
	out->count = 0;
	FsxDir *const dir = fsx_dir_open(path);
	if (!dir)
		return false;
	char name[FSX_NAME];
	int room = 0;
	bool ok = true;
	while (ok && fsx_dir_next(dir, name)) {
		if (out->count == room) {
			char **const bigger = realloc(out->names, (size_t)(room = room ? room * 2 : 32) * sizeof *bigger);
			ok = bigger != NULL;
			if (ok)
				out->names = bigger;
		}
		if (ok)
			ok = (out->names[out->count] = strdup(name)) != NULL;
		if (ok)
			out->count++;
	}
	fsx_dir_close(dir);
	return ok;
}

static bool measure(const char *path, uint64_t *total, int depth)
{
	FsxInfo info;
	if (!fsx_stat(path, &info))
		return fail_on("Can't read", path);
	if (!info.folder) {
		*total += info.size;
		return true;
	}
	if (depth >= DEPTH_MAX)
		return fail_on("The folders are too deep at", path);
	Names names;
	if (!names_read(path, &names))
		return fail_on("Can't read", path);
	bool ok = true;
	for (int i = 0; ok && i < names.count && !cancel; i++) {
		char child[FSX_PATH];
		ok = fsx_join(child, sizeof child, path, names.names[i]) ? measure(child, total, depth + 1) : fail_on("A path is too long in", path);
	}
	names_free(&names);
	return ok;
}

static bool erase(const char *path, int depth)
{
	if (cancel)
		return false;
	FsxInfo info;
	if (!fsx_stat(path, &info))
		return fail_on("Can't read", path);
	if (info.folder) {
		if (depth >= DEPTH_MAX)
			return fail_on("The folders are too deep at", path);
		Names names;
		if (!names_read(path, &names))
			return fail_on("Can't read", path);
		bool ok = true;
		for (int i = 0; ok && i < names.count; i++) {
			char child[FSX_PATH];
			ok = fsx_join(child, sizeof child, path, names.names[i]) ? erase(child, depth + 1) : fail_on("A path is too long in", path);
		}
		names_free(&names);
		if (!ok)
			return false;
	}
	pthread_mutex_lock(&lock);
	snprintf(status.name, sizeof status.name, "%.60s", base_name(path));
	pthread_mutex_unlock(&lock);
	return fsx_remove(path) ? true : fail_on("Can't delete", path);
}

static bool copy_file(const char *from, const char *to)
{
	pthread_mutex_lock(&lock);
	snprintf(status.name, sizeof status.name, "%.60s", base_name(from));
	pthread_mutex_unlock(&lock);
	const FsxFile in = fsx_open(from, FSX_READ);
	if (in == FSX_NONE)
		return fail_on("Can't open", from);
	const FsxFile out = fsx_open(to, FSX_CREATE);
	if (out == FSX_NONE) {
		fsx_close(in);
		return fail_on("Can't make", to);
	}
	const int64_t size = fsx_size(in);
	bool ok = size >= 0;
	uint64_t at = 0;
	while (ok && at < (uint64_t)size && !cancel) {
		const size_t want = (uint64_t)size - at < COPY_BYTES ? (size_t)((uint64_t)size - at) : COPY_BYTES;
		if (fsx_read(in, at, buffer, want) != (int64_t)want) {
			ok = fail_on("Reading failed:", from);
		} else if (!fsx_write(out, at, buffer, want)) {
			ok = fail_on(at + want > 0xFFFFFFFFULL ? "This drive can't hold a file over 4 GB:" : "Writing failed (is the drive full?):", to);
		} else {
			at += want;
			pthread_mutex_lock(&lock);
			status.done += want;
			pthread_mutex_unlock(&lock);
		}
	}
	fsx_close(in);
	fsx_close(out);
	// Half a file is no use to anyone.
	if (!ok || cancel) {
		(void)fsx_remove(to);
		return false;
	}
	return true;
}

// A name for dest on the drive it is going to: the hard drive takes less than others do.
static void name_for(const char *dest, const char *name, char *out, size_t out_bytes)
{
	char safe[FSX_NAME_MAX + 1];
	if (!strncasecmp(dest, "hdd:", 4)) {
		fsx_safe_name(name, safe);
		snprintf(out, out_bytes, "%s", safe);
	} else {
		snprintf(out, out_bytes, "%s", name);
	}
}

// dest/name, or with " (2)" and so on before the ending if something is there.
static bool free_path(const char *dest, const char *name, char *out, size_t out_bytes)
{
	char fitted[FSX_NAME];
	name_for(dest, name, fitted, sizeof fitted);
	if (!fsx_join(out, out_bytes, dest, fitted))
		return false;
	FsxInfo info;
	for (int n = 2; fsx_stat(out, &info); n++) {
		if (n > 999)
			return false;
		const char *dot = strrchr(fitted, '.');
		if (!dot || dot == fitted || strlen(dot) > 8)
			dot = fitted + strlen(fitted);
		char numbered[FSX_NAME + 16];
		int stem = (int)(dot - fitted);
		const int extra = 6 + (int)strlen(dot);
		if (!strncasecmp(dest, "hdd:", 4) && stem + extra > FSX_NAME_MAX)
			stem = FSX_NAME_MAX - extra;
		snprintf(numbered, sizeof numbered, "%.*s (%d)%s", stem, fitted, n, dot);
		if (!fsx_join(out, out_bytes, dest, numbered))
			return false;
	}
	return true;
}

static bool copy_tree(const char *from, const char *to, int depth)
{
	if (cancel)
		return false;
	FsxInfo info;
	if (!fsx_stat(from, &info))
		return fail_on("Can't read", from);
	if (!info.folder)
		return copy_file(from, to);
	if (depth >= DEPTH_MAX)
		return fail_on("The folders are too deep at", from);
	if (!fsx_mkdir(to))
		return fail_on("Can't make the folder", to);
	Names names;
	if (!names_read(from, &names))
		return fail_on("Can't read", from);
	bool ok = true;
	for (int i = 0; ok && i < names.count; i++) {
		char source[FSX_PATH], target[FSX_PATH];
		if (!fsx_join(source, sizeof source, from, names.names[i]) || !free_path(to, names.names[i], target, sizeof target))
			ok = fail_on("A path is too long in", from);
		else
			ok = copy_tree(source, target, depth + 1);
	}
	names_free(&names);
	return ok;
}

// Whether inner is outer or somewhere in it; the drives take no notice of case.
static bool within(const char *inner, const char *outer)
{
	size_t n = strlen(outer);
	while (n && outer[n - 1] == '/')
		n--;
	return !strncasecmp(inner, outer, n) && (!inner[n] || inner[n] == '/');
}

static bool same_folder(const char *path, const char *dest)
{
	const char *const slash = strrchr(path, '/');
	if (!slash)
		return false;
	size_t parent = (size_t)(slash - path), d = strlen(dest);
	while (d && dest[d - 1] == '/')
		d--;
	return parent == d && !strncasecmp(path, dest, d);
}

static bool same_drive(const char *a, const char *b)
{
	const char *const colon = strchr(a, ':');
	return colon && !strncasecmp(a, b, (size_t)(colon - a) + 1);
}

// ---- zips

// A zip to be read: one file, or the pieces name.zip.0, name.zip.1 and on, as one.
enum { ZIP_PARTS = 16 };
typedef struct {
	FsxFile file[ZIP_PARTS];
	uint64_t start[ZIP_PARTS + 1];
	int count;
} ZipFiles;

static int64_t zip_file_read(void *context, uint64_t offset, void *out, size_t len)
{
	const ZipFiles *const z = context;
	size_t total = 0;
	for (int i = 0; i < z->count && total < len; i++) {
		if (offset >= z->start[i + 1])
			continue;
		const uint64_t room = z->start[i + 1] - offset;
		const size_t want = (uint64_t)(len - total) < room ? len - total : (size_t)room;
		const int64_t got = fsx_read(z->file[i], offset - z->start[i], (uint8_t *)out + total, want);
		if (got < 0)
			return -1;
		total += (size_t)got;
		offset += (uint64_t)got;
		if ((size_t)got < want)
			break;
	}
	return (int64_t)total;
}

static void zip_files_close(ZipFiles *z)
{
	for (int i = 0; i < z->count; i++)
		fsx_close(z->file[i]);
	z->count = 0;
}

static bool zip_files_open(ZipFiles *z, const char *path)
{
	memset(z, 0, sizeof *z);
	const size_t n = strlen(path);
	const bool pieces = n > 6 && !strcasecmp(path + n - 6, ".zip.0");
	for (int i = 0; i < (pieces ? ZIP_PARTS : 1); i++) {
		char piece[FSX_PATH];
		if (pieces)
			snprintf(piece, sizeof piece, "%.*s%d", (int)n - 1, path, i);
		else
			snprintf(piece, sizeof piece, "%s", path);
		const FsxFile file = fsx_open(piece, FSX_READ);
		if (file == FSX_NONE)
			break;
		const int64_t size = fsx_size(file);
		if (size < 0) {
			fsx_close(file);
			break;
		}
		z->file[i] = file;
		z->start[i + 1] = z->start[i] + (uint64_t)size;
		z->count = i + 1;
	}
	return z->count > 0;
}

typedef struct {
	const char *folder;
	ZipFiles zip;
	bool hard_drive, ok;
	// The first pass adds up what there is; the second unpacks it.
	bool unpack;
	uint64_t total;
	int left_out, files;
} Extract;

// folder/the entry's path, each part of it made a name that can't lead out of the folder. False for one with nothing in it.
static bool entry_target(const Extract *x, const char *path, size_t length, char *out, size_t out_bytes)
{
	size_t n = (size_t)snprintf(out, out_bytes, "%s", x->folder);
	size_t at = 0;
	int parts = 0;
	while (at < length) {
		size_t end = at;
		while (end < length && path[end] != '/' && path[end] != '\\')
			end++;
		if (end > at && !(end - at == 1 && path[at] == '.')) {
			char raw[FSX_NAME], safe[FSX_NAME_MAX + 1];
			const size_t take = end - at < sizeof raw - 1 ? end - at : sizeof raw - 1;
			memcpy(raw, path + at, take);
			raw[take] = 0;
			const char *name = raw;
			fsx_safe_name(raw, safe);
			if (x->hard_drive || !strcmp(raw, "..") || strchr(raw, ':'))
				name = safe;
			if (++parts > DEPTH_MAX || n + strlen(name) + 2 > out_bytes)
				return false;
			n += (size_t)snprintf(out + n, out_bytes - n, "/%s", name);
		}
		at = end + 1;
	}
	return parts > 0;
}

static void *unpack_thread(void *argument)
{
	zip_pipe_produce(argument);
	return NULL;
}

static bool extract_entry(Extract *x, const ZipEntry *entry, const char *target)
{
	static ZipPipe pipe;
	if (!fsx_make_parents(target))
		return fail_on("Can't make a folder for", target);
	pthread_mutex_lock(&lock);
	snprintf(status.name, sizeof status.name, "%.60s", base_name(target));
	pthread_mutex_unlock(&lock);
	const FsxFile out = fsx_open(target, FSX_CREATE);
	if (out == FSX_NONE)
		return fail_on("Can't make", target);
	bool ok = true;
	if (entry->bytes) {
		pthread_t unpacker;
		if (!zip_pipe_open(&pipe, zip_file_read, &x->zip, entry)) {
			ok = fail_on("Out of memory for", target);
		} else {
			if (pthread_create(&unpacker, NULL, unpack_thread, &pipe) != 0) {
				ok = fail_on("Can't unpack", target);
			} else {
				uint64_t at = 0;
				while (ok && !cancel) {
					const int64_t got = zip_pipe_read(&pipe, buffer, COPY_BYTES);
					if (got < 0) {
						say(pipe.message);
						ok = false;
					} else if (got == 0) {
						break;
					} else if (!fsx_write(out, at, buffer, (size_t)got)) {
						ok = fail_on("Writing failed (is the drive full?):", target);
					} else {
						at += (uint64_t)got;
						pthread_mutex_lock(&lock);
						status.done += (uint64_t)got;
						pthread_mutex_unlock(&lock);
					}
				}
				zip_pipe_stop(&pipe);
				pthread_join(unpacker, NULL);
			}
			zip_pipe_close(&pipe);
		}
	}
	fsx_close(out);
	if (!ok || cancel) {
		(void)fsx_remove(target);
		return false;
	}
	return true;
}

static bool visit_entry(void *visitor, const ZipEntry *entry, const char *path, size_t length)
{
	Extract *const x = visitor;
	if (cancel)
		return x->ok = false;
	char target[FSX_PATH];
	if (!entry_target(x, path, length, target, sizeof target))
		return true;
	if (length && (path[length - 1] == '/' || path[length - 1] == '\\')) {
		if (x->unpack) {
			(void)fsx_make_parents(target);
			(void)fsx_mkdir(target);
		}
		return true;
	}
	if (x->hard_drive && entry->bytes > 0xFFFFFFFFULL) {
		x->left_out += !x->unpack;
		return true;
	}
	if (!x->unpack) {
		x->total += entry->bytes;
		x->files++;
		return true;
	}
	// Two names can come out the same once cut to the drive's length: the later one is numbered, not written over the first.
	FsxInfo there;
	if (fsx_stat(target, &there)) {
		char folder[FSX_PATH], other[FSX_PATH];
		snprintf(folder, sizeof folder, "%s", target);
		char *const slash = strrchr(folder, '/');
		if (slash) {
			*slash = 0;
			if (!free_path(folder, slash + 1, other, sizeof other))
				return x->ok = fail_on("Two files by one name:", target);
			snprintf(target, sizeof target, "%s", other);
		}
	}
	return x->ok = extract_entry(x, entry, target);
}

static bool extract_zip(const char *path)
{
	Extract x;
	memset(&x, 0, sizeof x);
	if (!zip_files_open(&x.zip, path))
		return fail_on("Can't open", path);
	const int64_t size = (int64_t)x.zip.start[x.zip.count];
	char stem[FSX_NAME], folder[FSX_PATH];
	snprintf(stem, sizeof stem, "%.*s", (int)strcspn(base_name(path), "\0"), base_name(path));
	if (strlen(stem) > 6 && !strcasecmp(stem + strlen(stem) - 6, ".zip.0"))
		stem[strlen(stem) - 6] = 0;
	else if (strlen(stem) > 4 && !strcasecmp(stem + strlen(stem) - 4, ".zip"))
		stem[strlen(stem) - 4] = 0;
	x.folder = folder;
	x.hard_drive = !strncasecmp(dest_dir, "hdd:", 4);
	x.ok = true;
	bool ok = size > 0 && free_path(dest_dir, stem, folder, sizeof folder) && zip_walk(zip_file_read, &x.zip, (uint64_t)size, visit_entry, &x) >= 0;
	if (!ok) {
		fail_on("It can't be read as a zip:", path);
	} else if (!x.files) {
		ok = fail_on(x.left_out ? "Its files are over 4 GB, too big for the hard drive:" : "There is nothing in", path);
	}
	uint64_t room = 0;
	if (ok && fsx_free_bytes(dest_dir, &room) && room < x.total) {
		char text[128];
		snprintf(text, sizeof text, "Not enough room: %llu MB are needed, %llu are free", (unsigned long long)(x.total >> 20),
			(unsigned long long)(room >> 20));
		say(text);
		ok = false;
	}
	if (ok) {
		pthread_mutex_lock(&lock);
		status.total += x.total;
		pthread_mutex_unlock(&lock);
		x.unpack = true;
		if (!fsx_mkdir(folder)) {
			ok = fail_on("Can't make the folder", folder);
		} else {
			const bool walked = zip_walk(zip_file_read, &x.zip, (uint64_t)size, visit_entry, &x) >= 0;
			if (!walked)
				(void)fail_on("It can't be read as a zip:", path);
			ok = walked && x.ok && !cancel;
			// Half of a zip is no use: the folder made for it goes.
			if (!ok) {
				const bool stopped = cancel;
				cancel = false;
				(void)erase(folder, 0);
				cancel = stopped;
			}
		}
	}
	zip_files_close(&x.zip);
	if (ok && x.left_out) {
		char text[128];
		snprintf(text, sizeof text, "Extracted, but %d file(s) over 4 GB were left out", x.left_out);
		say(text);
		return false;
	}
	return ok;
}

static bool run_job(FileOpKind kind)
{
	if (kind == FILEOP_EXTRACT) {
		for (int i = 0; i < paths_count; i++)
			if (!extract_zip(paths_list[i]))
				return false;
		return !cancel;
	}
	if (kind == FILEOP_DELETE) {
		for (int i = 0; i < paths_count; i++)
			if (!erase(paths_list[i], 0))
				return false;
		return true;
	}
	uint64_t total = 0;
	for (int i = 0; i < paths_count; i++) {
		if (within(dest_dir, paths_list[i])) {
			say("A folder can't be put inside itself");
			return false;
		}
		// Moving on one drive only changes names.
		if (kind == FILEOP_MOVE && same_drive(paths_list[i], dest_dir))
			continue;
		if (!measure(paths_list[i], &total, 0) || cancel)
			return false;
	}
	uint64_t room = 0;
	if (total && fsx_free_bytes(dest_dir, &room) && room < total) {
		char text[128];
		snprintf(text, sizeof text, "Not enough room: %llu MB are needed, %llu are free", (unsigned long long)(total >> 20),
			(unsigned long long)(room >> 20));
		say(text);
		return false;
	}
	pthread_mutex_lock(&lock);
	status.total = total;
	pthread_mutex_unlock(&lock);
	for (int i = 0; i < paths_count && !cancel; i++) {
		const char *const from = paths_list[i];
		if (kind == FILEOP_MOVE && same_folder(from, dest_dir))
			continue;
		char to[FSX_PATH];
		if (!free_path(dest_dir, base_name(from), to, sizeof to))
			return fail_on("Can't name the copy of", from);
		if (kind == FILEOP_MOVE && same_drive(from, dest_dir)) {
			if (!fsx_rename(from, to))
				return fail_on("Can't move", from);
		} else {
			if (!copy_tree(from, to, 0))
				return false;
			// The original goes only once all of it has been copied.
			if (kind == FILEOP_MOVE && !erase(from, 0))
				return false;
		}
	}
	return !cancel;
}

static void *job(void *argument)
{
	(void)argument;
	const bool ok = run_job(status.kind);
	for (int i = 0; i < paths_count; i++)
		free(paths_list[i]);
	free(paths_list);
	paths_list = NULL;
	free(buffer);
	buffer = NULL;
	pthread_mutex_lock(&lock);
	status.state = ok ? FILEOP_DONE : cancel ? FILEOP_CANCELLED : FILEOP_FAILED;
	pthread_mutex_unlock(&lock);
	return NULL;
}

bool fileop_start(FileOpKind kind, const char *const *paths, int count, const char *dest)
{
	FileOpStatus now;
	fileop_status(&now);
	if (now.state == FILEOP_RUNNING || count <= 0)
		return false;
	if (thread_made) {
		pthread_join(thread, NULL);
		thread_made = false;
	}
	paths_list = calloc((size_t)count, sizeof *paths_list);
	buffer = malloc(COPY_BYTES);
	paths_count = 0;
	bool ok = paths_list && buffer;
	for (int i = 0; ok && i < count; i++) {
		ok = (paths_list[i] = strdup(paths[i])) != NULL;
		paths_count += ok;
	}
	snprintf(dest_dir, sizeof dest_dir, "%s", dest ? dest : "");
	cancel = false;
	pthread_mutex_lock(&lock);
	memset(&status, 0, sizeof status);
	status.kind = kind;
	status.state = ok ? FILEOP_RUNNING : FILEOP_FAILED;
	if (!ok)
		snprintf(status.message, sizeof status.message, "Out of memory");
	pthread_mutex_unlock(&lock);
	if (ok) {
		pthread_attr_t attributes;
		pthread_attr_init(&attributes);
		pthread_attr_setstacksize(&attributes, 256 * 1024);
		thread_made = pthread_create(&thread, &attributes, job, NULL) == 0;
		pthread_attr_destroy(&attributes);
	}
	if (!thread_made) {
		for (int i = 0; i < paths_count; i++)
			free(paths_list[i]);
		free(paths_list);
		free(buffer);
		paths_list = NULL;
		buffer = NULL;
		pthread_mutex_lock(&lock);
		status.state = FILEOP_FAILED;
		pthread_mutex_unlock(&lock);
	}
	return true;
}

void fileop_status(FileOpStatus *out)
{
	pthread_mutex_lock(&lock);
	*out = status;
	pthread_mutex_unlock(&lock);
}

void fileop_cancel(void)
{
	cancel = true;
}

void fileop_clear(void)
{
	pthread_mutex_lock(&lock);
	if (status.state != FILEOP_RUNNING)
		status.state = FILEOP_IDLE;
	pthread_mutex_unlock(&lock);
}

void fileop_stop(void)
{
	cancel = true;
	if (thread_made) {
		pthread_join(thread, NULL);
		thread_made = false;
	}
}
