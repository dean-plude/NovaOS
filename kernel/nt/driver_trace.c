#include "driver_trace.h"
#include "nt.h"
#include "../fs/bootlog.h"
#include "../fs/setup.h"
#include "../ke/irql.h"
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
    const Thread *thread = sched_current();
    kprintf("[DRVTRACE] id=%llu %s %s %s begin tick=%llu tid=%llu irql=%u\n",
            (unsigned long long)span.id, component, name, operation, (unsigned long long)span.start,
            (unsigned long long)(thread ? thread->tid : 0), KeIrql());
    if (KeIrql() < DISPATCH_LEVEL) BootLogRequest();
    return span;
}

void NtDriverTracePoint(NtDriverTrace span, const char *stage, UINT64 value)
{
    if (!span.id) return;
    kprintf("[DRVTRACE] id=%llu %s %s %s stage=%s value=0x%llx\n",
            (unsigned long long)span.id, span.component, span.name, span.operation, stage,
            (unsigned long long)value);
    if (KeIrql() < DISPATCH_LEVEL) BootLogRequest();
}

void NtDriverTraceEnd(NtDriverTrace span, UINT32 status)
{
    if (!span.id) return;
    kprintf("[DRVTRACE] id=%llu %s %s %s end status=0x%08x elapsed_ticks=%llu\n",
            (unsigned long long)span.id, span.component, span.name, span.operation, status,
            (unsigned long long)(sched_ticks() - span.start));
    if (KeIrql() < DISPATCH_LEVEL) BootLogRequest();
}

NtDriverTrace NtDriverTraceBlockingCall(UINT64 caller, const char *operation, bool delay)
{
    if (!NtDriverTraceEnabled()) return (NtDriverTrace){0};
    NtDriver *drv = NtDrvByAddress(caller);
    if (!drv) return (NtDriverTrace){0};
    UINT32 *count = delay ? &drv->trace_delays : &drv->trace_waits;
    if (__atomic_load_n(count, __ATOMIC_RELAXED) >= 16 ||
        __atomic_fetch_add(count, 1, __ATOMIC_RELAXED) >= 16)
        return (NtDriverTrace){0};
    NtDriverTrace span = NtDriverTraceBegin("nt", drv->service, operation);
    NtDriverTracePoint(span, "caller-rva", caller - drv->base);
    return span;
}
