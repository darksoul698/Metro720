// The SDK's log is wrapped here (-Wl,--wrap, CMakeLists.txt), so that with logging off its file isn't even opened and
// nothing the SDK itself says goes anywhere. The dashboard and the launcher both link this.

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include "logging.h"
#include "xsdk/log.h"

#define MARKER "game:\\nolog.txt"
#define LAUNCHERS_MARKER "game:\\stubs\\nolog.txt"

NTSTATUS __real_xsdk_log_open(void);
NTSTATUS __wrap_xsdk_log_open(void);
void __real_xsdk_log_write(const char *format, ...);
void __wrap_xsdk_log_write(const char *format, ...);
void __real_xsdk_log_write_bytes(const char *bytes, size_t length_bytes);
void __wrap_xsdk_log_write_bytes(const char *bytes, size_t length_bytes);
void __real_xsdk_log_close(void);
void __wrap_xsdk_log_close(void);

static volatile bool off;
// The SDK's log has a lock that only its opening makes: nothing may reach it before.
static bool opened;

NTSTATUS __wrap_xsdk_log_open(void)
{
	FILE *const marker = fopen(MARKER, "r");
	if (marker) {
		fclose(marker);
		off = true;
		return 0;
	}
	opened = true;
	return __real_xsdk_log_open();
}

void __wrap_xsdk_log_write(const char *format, ...)
{
	if (off || !opened)
		return;
	char line[512];
	va_list args;
	va_start(args, format);
	(void)vsnprintf(line, sizeof line, format, args);
	va_end(args);
	__real_xsdk_log_write("%s", line);
}

void __wrap_xsdk_log_write_bytes(const char *bytes, size_t length_bytes)
{
	if (!off && opened)
		__real_xsdk_log_write_bytes(bytes, length_bytes);
}

void __wrap_xsdk_log_close(void)
{
	if (opened)
		__real_xsdk_log_close();
}

bool logging_on(void)
{
	return !off;
}

static bool mark(const char *path, bool present)
{
	if (!present)
		return unlink(path) == 0 || errno == ENOENT;
	const int fd = open(path, O_WRONLY | O_CREAT, 0666);
	if (fd < 0)
		return false;
	return close(fd) == 0;
}

void logging_for_launchers(void)
{
	(void)mkdir("game:\\stubs", 0777);
	(void)mark(LAUNCHERS_MARKER, off);
}

bool logging_set(bool on)
{
	if (on && !opened) {
		// This start began with logging off, so the log is opened now. It stays silent until it is ready.
		opened = true;
		(void)__real_xsdk_log_open();
	}
	off = !on;
	const bool saved = mark(MARKER, !on);
	logging_for_launchers();
	return saved;
}
