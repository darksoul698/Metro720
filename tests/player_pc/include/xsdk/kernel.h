// What audio.h and thread.h need of the console's kernel, for the PC test.
#ifndef XSDK_KERNEL_H
#define XSDK_KERNEL_H

#include <stdint.h>

typedef int32_t NTSTATUS;
typedef uintptr_t HANDLE;
#define STATUS_SUCCESS ((NTSTATUS)0)
#define STATUS_IO_TIMEOUT ((NTSTATUS)0xC00000B5)
#define STATUS_INVALID_HANDLE ((NTSTATUS)0xC0000008)

#endif
