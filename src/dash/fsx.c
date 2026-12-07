#ifdef FSX_POSIX
#define _FILE_OFFSET_BITS 64
#define _DEFAULT_SOURCE
#endif

#include "fsx.h"

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#ifndef FSX_POSIX
#include "xsdk/kernel.h"

// "usb0:/dir/file" or "hdd:/dir/file" as the kernel's name for it.
static bool kernel_name(const char *path, char *out, size_t out_bytes)
{
	char device[32];
	const char *rest;
	if (!strncmp(path, "hdd:", 4)) {
		snprintf(device, sizeof device, "\\Device\\Harddisk0\\Partition1");
		rest = path + 4;
	} else if (!strncmp(path, "usb", 3) && path[3] >= '0' && path[3] <= '2' && path[4] == ':') {
		snprintf(device, sizeof device, "\\Device\\Mass%c", path[3]);
		rest = path + 5;
	} else {
		return false;
	}
	if (snprintf(out, out_bytes, "%s%s", device, rest) >= (int)out_bytes)
		return false;
	for (char *p = out; *p; p++)
		if (*p == '/')
			*p = '\\';
	return true;
}

FsxFile fsx_open(const char *path, int mode)
{
	char kernel[FSX_PATH + 32];
	if (!kernel_name(path, kernel, sizeof kernel))
		return FSX_NONE;
	ANSI_STRING name = { .length = (uint16_t)strlen(kernel), .maximum_length = (uint16_t)(strlen(kernel) + 1), .pointer = kernel };
	OBJECT_ATTRIBUTES attributes = { .root_directory = 0, .name = &name, .attributes = 0 };
	IO_STATUS_BLOCK io;
	HANDLE handle;
	const uint32_t access = (mode == FSX_READ ? GENERIC_READ : GENERIC_READ | GENERIC_WRITE) | SYNCHRONIZE;
	const uint32_t how = mode == FSX_READ ? FILE_OPEN : mode == FSX_WRITE ? FILE_OPEN_IF : FILE_OVERWRITE_IF;
	if (!NT_SUCCESS(NtCreateFile(&handle, access, &attributes, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE,
			how, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE)))
		return FSX_NONE;
	return (FsxFile)handle;
}

int64_t fsx_read(FsxFile file, uint64_t offset, void *buffer, size_t len)
{
	size_t total = 0;
	while (total < len) {
		const size_t want = len - total < 1024 * 1024 ? len - total : 1024 * 1024;
		const uint64_t at = offset + total;
		IO_STATUS_BLOCK io;
		const NTSTATUS status = NtReadFile((HANDLE)file, 0, NULL, NULL, &io, (uint8_t *)buffer + total, (uint32_t)want, &at);
		if (status == (NTSTATUS)0xC0000011 || (NT_SUCCESS(status) && io.information == 0))
			break;
		if (!NT_SUCCESS(status))
			return -1;
		total += io.information;
	}
	return (int64_t)total;
}

bool fsx_write(FsxFile file, uint64_t offset, const void *buffer, size_t len)
{
	size_t total = 0;
	while (total < len) {
		const size_t want = len - total < 1024 * 1024 ? len - total : 1024 * 1024;
		const uint64_t at = offset + total;
		IO_STATUS_BLOCK io;
		const NTSTATUS status = NtWriteFile((HANDLE)file, 0, NULL, NULL, &io, (const uint8_t *)buffer + total, (uint32_t)want, &at);
		if (!NT_SUCCESS(status) || io.information == 0)
			return false;
		total += io.information;
	}
	return true;
}

int64_t fsx_size(FsxFile file)
{
	IO_STATUS_BLOCK io;
	FILE_NETWORK_OPEN_INFORMATION info;
	if (!NT_SUCCESS(NtQueryInformationFile((HANDLE)file, &io, &info, sizeof info, FILE_NETWORK_OPEN_INFORMATION_CLASS)))
		return -1;
	return (int64_t)info.end_of_file;
}

void fsx_close(FsxFile file)
{
	if (file != FSX_NONE)
		NtClose((HANDLE)file);
}

#else

FsxFile fsx_open(const char *path, int mode)
{
	const int flags = mode == FSX_READ ? O_RDONLY : mode == FSX_WRITE ? O_RDWR | O_CREAT : O_RDWR | O_CREAT | O_TRUNC;
	const int fd = open(path, flags, 0666);
	return fd < 0 ? FSX_NONE : (FsxFile)fd;
}

int64_t fsx_read(FsxFile file, uint64_t offset, void *buffer, size_t len)
{
	size_t total = 0;
	while (total < len) {
		const ssize_t got = pread((int)file, (uint8_t *)buffer + total, len - total, (off_t)(offset + total));
		if (got < 0)
			return -1;
		if (got == 0)
			break;
		total += (size_t)got;
	}
	return (int64_t)total;
}

bool fsx_write(FsxFile file, uint64_t offset, const void *buffer, size_t len)
{
	size_t total = 0;
	while (total < len) {
		const ssize_t put = pwrite((int)file, (const uint8_t *)buffer + total, len - total, (off_t)(offset + total));
		if (put <= 0)
			return false;
		total += (size_t)put;
	}
	return true;
}

int64_t fsx_size(FsxFile file)
{
	struct stat info;
	return fstat((int)file, &info) == 0 ? (int64_t)info.st_size : -1;
}

void fsx_close(FsxFile file)
{
	if (file != FSX_NONE)
		close((int)file);
}

#endif

bool fsx_stat(const char *path, FsxInfo *info)
{
	struct stat s;
	if (stat(path, &s) == 0) {
		info->folder = S_ISDIR(s.st_mode);
		info->size = info->folder ? 0 : (uint64_t)s.st_size;
#ifndef FSX_POSIX
		// A size past what the call can say: the kernel's own.
		if (!info->folder) {
			const FsxFile file = fsx_open(path, FSX_READ);
			if (file != FSX_NONE) {
				const int64_t size = fsx_size(file);
				if (size >= 0)
					info->size = (uint64_t)size;
				fsx_close(file);
			}
		}
#endif
		return true;
	}
	// A file past 2 GB can fail to stat: the kernel opens it.
	const FsxFile file = fsx_open(path, FSX_READ);
	if (file == FSX_NONE)
		return false;
	const int64_t size = fsx_size(file);
	fsx_close(file);
	info->folder = false;
	info->size = size < 0 ? 0 : (uint64_t)size;
	return true;
}

bool fsx_mkdir(const char *path)
{
	if (mkdir(path, 0777) == 0)
		return true;
	struct stat s;
	return stat(path, &s) == 0 && S_ISDIR(s.st_mode);
}

bool fsx_make_parents(const char *path)
{
	char part[FSX_PATH];
	if (snprintf(part, sizeof part, "%s", path) >= (int)sizeof part)
		return false;
	// From the first folder under the drive.
	char *p = strchr(part, '/');
	if (!p)
		return true;
	for (p = strchr(p + 1, '/'); p; p = strchr(p + 1, '/')) {
		*p = 0;
		const bool ok = fsx_mkdir(part);
		*p = '/';
		if (!ok)
			return false;
	}
	return true;
}

bool fsx_remove(const char *path)
{
	struct stat s;
	if (stat(path, &s) == 0 && S_ISDIR(s.st_mode))
		return rmdir(path) == 0;
	return unlink(path) == 0;
}

bool fsx_rename(const char *from, const char *to)
{
	FsxInfo there;
	// The console's drives take no notice of a name's case: a change of case alone is the same file at the new path.
	if (strlen(from) != strlen(to) || strncmp(from, to, strlen(from)) != 0) {
		bool same = strlen(from) == strlen(to);
		for (size_t i = 0; same && from[i]; i++)
			same = tolower((unsigned char)from[i]) == tolower((unsigned char)to[i]);
		if (!same && fsx_stat(to, &there))
			return false;
	}
	return rename(from, to) == 0;
}

bool fsx_free_bytes(const char *path, uint64_t *bytes)
{
	struct statvfs s;
	if (statvfs(path, &s) != 0)
		return false;
	*bytes = (uint64_t)s.f_bavail * (uint64_t)s.f_frsize;
	return true;
}

struct FsxDir {
	DIR *dir;
};

FsxDir *fsx_dir_open(const char *path)
{
	FsxDir *const d = malloc(sizeof *d);
	if (!d)
		return NULL;
	d->dir = opendir(path);
	if (!d->dir) {
		free(d);
		return NULL;
	}
	return d;
}

bool fsx_dir_next(FsxDir *dir, char name[FSX_NAME])
{
	struct dirent *entry;
	while ((entry = readdir(dir->dir)) != NULL) {
		if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
			continue;
		if (strlen(entry->d_name) >= FSX_NAME)
			continue;
		strcpy(name, entry->d_name);
		return true;
	}
	return false;
}

void fsx_dir_close(FsxDir *dir)
{
	if (dir) {
		closedir(dir->dir);
		free(dir);
	}
}

bool fsx_join(char *out, size_t out_bytes, const char *dir, const char *name)
{
	const size_t n = strlen(dir);
	return snprintf(out, out_bytes, "%s%s%s", dir, n && dir[n - 1] == '/' ? "" : "/", name) < (int)out_bytes;
}

void fsx_safe_name(const char *name, char out[FSX_NAME_MAX + 1])
{
	(void)fsx_safe_name_max(name, out, FSX_NAME_MAX);
}

bool fsx_safe_name_max(const char *name, char *out, size_t max)
{
	char clean[FSX_NAME];
	size_t n = 0;
	for (const unsigned char *p = (const unsigned char *)name; *p && n + 1 < sizeof clean; p++) {
		// A letter outside ASCII is several bytes: one underline for them all.
		if (*p >= 0x80 && *p < 0xC0)
			continue;
		clean[n++] = *p < 0x20 || *p >= 0x7F || strchr("\\/:*?\"<>|+,;=", *p) ? '_' : (char)*p;
	}
	while (n && (clean[n - 1] == ' ' || clean[n - 1] == '.'))
		n--;
	clean[n] = 0;
	const char *start = clean;
	while (*start == ' ')
		start++;
	if (!*start || !strcmp(start, ".") || !strcmp(start, "..")) {
		strcpy(out, "_");
		return false;
	}
	n = strlen(start);
	if (n <= max) {
		memcpy(out, start, n + 1);
		return false;
	}
	// Too long: the middle goes, the ending stays.
	const char *const dot = strrchr(start, '.');
	const size_t tail = dot && strlen(dot) <= 8 ? strlen(dot) : 0;
	memcpy(out, start, max - tail);
	memcpy(out + max - tail, start + n - tail, tail);
	out[max] = 0;
	return true;
}
