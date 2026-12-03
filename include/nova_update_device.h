/* Win32 DeviceIoControl contract for the existing NovaOS update service. */
#pragma once

#include <stdint.h>

#define NOVA_UPDATE_DEVICE L"\\\\.\\NovaUpdate"

/* FILE_DEVICE_UNKNOWN, METHOD_BUFFERED, FILE_ANY_ACCESS. The driver checks
 * the current interactive session and the effective token on each request. */
#define NOVA_UPDATE_QUERY   0x00222000u
#define NOVA_UPDATE_CHECK   0x00222004u
#define NOVA_UPDATE_STAGE   0x00222008u

enum {
    NOVA_UPDATE_IDLE,
    NOVA_UPDATE_CHECKING,
    NOVA_UPDATE_CURRENT,
    NOVA_UPDATE_AVAILABLE,
    NOVA_UPDATE_DOWNLOADING,
    NOVA_UPDATE_READY,
    NOVA_UPDATE_FAILED,
};

typedef struct {
    uint32_t state, busy;
    uint64_t size, received;
    char installed[32], version[32];
    char notes[160], step[96], error[192], notice[160], channel[512];
} NovaUpdateStatus;

_Static_assert(sizeof(NovaUpdateStatus) == 1208, "NovaUpdateStatus ABI");
