// What the dashboard hands the launcher (stub.c) as launch data.

#ifndef LAUNCH_REQUEST_H
#define LAUNCH_REQUEST_H

#include <stdint.h>

enum { REQUEST_MAGIC = 0x44415348 };

typedef struct {
	uint32_t magic;
	uint32_t content_type;
	char file[43];
	uint8_t padding[1];
} LaunchRequest;

#endif
