#pragma once

#include "../../include/nova_hardware_diagnostics.h"

/* Returns the failure count, or -1 if a diagnostic is already running. */
int HardwareDiagnosticsRun(uint32_t operation, void (*say)(void *, const char *), void *context);
void HardwareDiagnosticsInit(void);
