#pragma once

#include "../include/types.h"

/* Use static strings for component and operation. The name must remain
 * valid until the last checkpoint or the matching end. A zero id is off. */
typedef struct {
    const char *component, *name, *operation;
    UINT64 id, start;
} NtDriverTrace;

bool NtDriverTraceEnabled(void);
NtDriverTrace NtDriverTraceBegin(const char *component, const char *name, const char *operation);
void NtDriverTracePoint(NtDriverTrace span, const char *stage, UINT64 value);
void NtDriverTraceEnd(NtDriverTrace span, UINT32 status);
/* Trace the first blocking calls per driver, with the caller RVA. */
NtDriverTrace NtDriverTraceBlockingCall(UINT64 caller, const char *operation, bool delay);
