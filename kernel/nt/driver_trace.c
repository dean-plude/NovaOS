#include "driver_trace.h"
#include "../fs/bootlog.h"
#include "../fs/setup.h"
#include "../ke/printf.h"
#include "../ke/scheduler.h"

static UINT64 g_sequence;

bool NtDriverTraceEnabled(void)
{
    return SetupDesktopTrace();
}

NtDriverTrace NtDriverTraceBegin(const char *component, const char *name, const char *operation)
{
    NtDriverTrace span = {0};
    if (!NtDriverTraceEnabled()) return span;
    span = (NtDriverTrace){component, name, operation,
                           __atomic_add_fetch(&g_sequence, 1, __ATOMIC_RELAXED), sched_ticks()};
    kprintf("[DRVTRACE] id=%llu %s %s %s begin tick=%llu\n",
            (unsigned long long)span.id, component, name, operation, (unsigned long long)span.start);
    BootLogRequest();
    return span;
}

void NtDriverTracePoint(NtDriverTrace span, const char *stage, UINT64 value)
{
    if (!span.id) return;
    kprintf("[DRVTRACE] id=%llu %s %s %s stage=%s value=0x%llx\n",
            (unsigned long long)span.id, span.component, span.name, span.operation, stage,
            (unsigned long long)value);
    BootLogRequest();
}

void NtDriverTraceEnd(NtDriverTrace span, UINT32 status)
{
    if (!span.id) return;
    kprintf("[DRVTRACE] id=%llu %s %s %s end status=0x%08x elapsed_ticks=%llu\n",
            (unsigned long long)span.id, span.component, span.name, span.operation, status,
            (unsigned long long)(sched_ticks() - span.start));
    BootLogRequest();
}
