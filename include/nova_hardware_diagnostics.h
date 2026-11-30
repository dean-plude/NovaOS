/* Fixed Win32 DeviceIoControl requests for the NovaOS device self-checks. */
#pragma once

#include <stdint.h>

#define NOVA_HWDIAG_DEVICE L"\\\\.\\NovaHardwareDiagnostics"
#define NOVA_HWDIAG_RUN 0x00226000u /* FILE_DEVICE_UNKNOWN, FILE_READ_ACCESS, METHOD_BUFFERED */
#define NOVA_HWDIAG_VERSION 1u
#define NOVA_HWDIAG_OUTPUT_MAX 32768u

enum {
    NOVA_HWDIAG_USB = 1,
    NOVA_HWDIAG_HARDWARE,
    NOVA_HWDIAG_MICROPHONES,
    NOVA_HWDIAG_MICROPHONES_SLEEP,
};

typedef struct {
    uint32_t version, operation;
} NovaHardwareDiagnosticRequest;

typedef struct {
    uint32_t failed, bytes;
    char lines[NOVA_HWDIAG_OUTPUT_MAX]; /* UTF-8 lines terminated by LF */
} NovaHardwareDiagnosticResult;

_Static_assert(sizeof(NovaHardwareDiagnosticRequest) == 8 &&
               sizeof(NovaHardwareDiagnosticResult) == 8 + NOVA_HWDIAG_OUTPUT_MAX,
               "Hardware diagnostics x86/x64 ABI");
