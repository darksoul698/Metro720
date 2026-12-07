#ifndef DASH_FILEOPS_H
#define DASH_FILEOPS_H

// Copying, moving and deleting for the file explorer, one job at a time on a thread of its own.

#include <stdbool.h>
#include <stdint.h>

typedef enum { FILEOP_COPY, FILEOP_MOVE, FILEOP_DELETE, FILEOP_EXTRACT } FileOpKind;
typedef enum { FILEOP_IDLE, FILEOP_RUNNING, FILEOP_DONE, FILEOP_FAILED, FILEOP_CANCELLED } FileOpState;

typedef struct {
	FileOpState state;
	FileOpKind kind;
	// Bytes copied and to copy; both 0 when only names change, or things are deleted.
	uint64_t done, total;
	char name[64];
	char message[128];
} FileOpStatus;

// Extracting unpacks each zip into a folder of its name in dest. The paths (full ones) are copied; dest is the folder to put them in, unused for deleting. False if a job is running.
bool fileop_start(FileOpKind kind, const char *const *paths, int count, const char *dest);
void fileop_status(FileOpStatus *out);
void fileop_cancel(void);
// A finished job's state is forgotten.
void fileop_clear(void);
// Cancels what is running and waits for it.
void fileop_stop(void);

#endif
