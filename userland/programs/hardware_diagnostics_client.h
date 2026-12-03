#pragma once

#include <windows.h>
#include <stddef.h>
#include <stdio.h>

#include "../../include/nova_hardware_diagnostics.h"

static int run_diagnostic(uint32_t operation, const char *name)
{
    HANDLE device = CreateFileW(NOVA_HWDIAG_DEVICE, GENERIC_READ, FILE_SHARE_READ,
                                NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (device == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "%s: could not open hardware diagnostics (error %lu).\n",
                name, (unsigned long)GetLastError());
        return 1;
    }

    NovaHardwareDiagnosticResult *result = HeapAlloc(GetProcessHeap(), 0, sizeof(*result));
    if (!result) {
        CloseHandle(device);
        fprintf(stderr, "%s: insufficient memory.\n", name);
        return 1;
    }

    NovaHardwareDiagnosticRequest request = { NOVA_HWDIAG_VERSION, operation };
    DWORD received;
    BOOL ok = DeviceIoControl(device, NOVA_HWDIAG_RUN, &request, sizeof(request),
                              result, sizeof(*result), &received, NULL);
    DWORD error = ok ? 0 : GetLastError();
    CloseHandle(device);
    int status = 1;
    if (!ok) {
        fprintf(stderr, "%s: hardware diagnostic failed to run (error %lu).\n",
                name, (unsigned long)error);
    } else if (received < offsetof(NovaHardwareDiagnosticResult, lines) ||
               result->bytes > sizeof(result->lines) ||
               received - offsetof(NovaHardwareDiagnosticResult, lines) != result->bytes) {
        fprintf(stderr, "%s: invalid hardware diagnostic response.\n", name);
    } else if (fwrite(result->lines, 1, result->bytes, stdout) == result->bytes) {
        status = result->failed != 0;
    }
    HeapFree(GetProcessHeap(), 0, result);
    return status;
}
