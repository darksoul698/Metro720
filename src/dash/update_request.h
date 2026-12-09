#pragma once
#include <stdint.h>

#define UPDATE_MAGIC 0x4D373230u /* "M720" */

typedef struct {
        uint32_t magic;
        char dash_path[256];
} UpdateRequest;
