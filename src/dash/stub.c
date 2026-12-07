// The launcher: what the dashboard writes to game:\stubs\ with a game's title ID patched in (xexpatch.h) and starts to launch
// that game. XAM starts a package's default.xex only for a title carrying the package's own title ID, so this title, which has
// no screen, asks for it and ends. It is a program of its own and not a copy of the dashboard, so the console loads it in a
// moment on the way to the game.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "launch_request.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/xam.h"

int main(void)
{
	LaunchRequest request;
	memset(&request, 0, sizeof request);
	if (xsdk_launch_data(&request, sizeof request) != sizeof request || request.magic != REQUEST_MAGIC) {
		xsdk_log_write("stub: started without a game to launch");
		return 1;
	}
	uint32_t device_id;
	const uint32_t found = xsdk_save_device(&device_id);
	if (found != ERROR_SUCCESS) {
		xsdk_log_write("stub: no hard disk: 0x%08X", (unsigned)found);
		return 1;
	}
	XCONTENT_DATA data;
	memset(&data, 0, sizeof data);
	data.device_id = device_id;
	data.content_type = request.content_type;
	request.file[sizeof request.file - 1] = 0;
	strcpy(data.file_name, request.file);
	xsdk_log_write("stub: XamContentLaunchImage of %s (device %08X, type %08X)", data.file_name, (unsigned)device_id,
		(unsigned)data.content_type);
	static const uint32_t users[] = { 0xFE, 0xFF, 0 };
	for (size_t u = 0; u < sizeof users / sizeof users[0]; u++) {
		const uint32_t result = XamContentLaunchImage(users[u], &data, "default.xex");
		// It doesn't return when it works.
		xsdk_log_write("stub: XamContentLaunchImage(user %02X) returned 0x%08X", (unsigned)users[u], (unsigned)result);
	}
	return 1;
}
