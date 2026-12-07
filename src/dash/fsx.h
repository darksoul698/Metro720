#ifndef DASH_FSX_H
#define DASH_FSX_H

// Files on the console's drives ("hdd:/...", "usb0:/...") with 64-bit offsets, which the POSIX calls here don't have, for
// the file explorer and the torrent client. On a PC (FSX_POSIX) the same calls are the system's, for testing.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef intptr_t FsxFile;
#define FSX_NONE ((FsxFile)-1)

enum {
	FSX_READ,
	// Opened for writing and reading, made if it isn't there, what is in it kept.
	FSX_WRITE,
	// Made anew: a file that is there is emptied.
	FSX_CREATE,
};

enum { FSX_PATH = 600, FSX_NAME = 256, FSX_NAME_MAX = 42 };

FsxFile fsx_open(const char *path, int mode);
// Up to len bytes at offset; how many, fewer only at the file's end, or -1.
int64_t fsx_read(FsxFile file, uint64_t offset, void *buffer, size_t len);
bool fsx_write(FsxFile file, uint64_t offset, const void *buffer, size_t len);
int64_t fsx_size(FsxFile file);
void fsx_close(FsxFile file);

typedef struct {
	bool folder;
	uint64_t size;
} FsxInfo;
bool fsx_stat(const char *path, FsxInfo *info);
// True if the folder is there afterwards.
bool fsx_mkdir(const char *path);
// Every folder on the way to path's last part.
bool fsx_make_parents(const char *path);
// A file, or an empty folder.
bool fsx_remove(const char *path);
// Within one drive; fails if something is at the new path.
bool fsx_rename(const char *from, const char *to);
bool fsx_free_bytes(const char *path, uint64_t *bytes);

typedef struct FsxDir FsxDir;
FsxDir *fsx_dir_open(const char *path);
bool fsx_dir_next(FsxDir *dir, char name[FSX_NAME]);
void fsx_dir_close(FsxDir *dir);

// dir/name, with one slash between them; false if it doesn't fit.
bool fsx_join(char *out, size_t out_bytes, const char *dir, const char *name);
// A name the console's drives take: ASCII, no characters they refuse, 42 at the most, its ending kept.
void fsx_safe_name(const char *name, char out[FSX_NAME_MAX + 1]);
// The same, max characters at the most (8 or more; out holds one more); true if it had to be cut to that.
bool fsx_safe_name_max(const char *name, char *out, size_t max);

#endif
