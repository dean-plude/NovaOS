/* Configuration Manager callbacks around registry value writes and deletes. */
#include "nt.h"
#include "../ke/irql.h"
#include "../ke/scheduler.h"
#include "../ke/spinlock.h"
#include "../lib/string.h"

#define CM_CALLBACK_SLOTS 32
#define CM_ALTITUDE_DIGITS 16
#define STATUS_CALLBACK_BYPASS ((NTSTATUS)0xC0000503u)
#define STATUS_ALTITUDE_COLLISION ((NTSTATUS)0xC01C0011u)

typedef NTSTATUS (NT_API *RegistryCallback)(void *, void *, void *);

enum CmNotifyClass {
    CM_PRE_SET_VALUE = 1,
    CM_PRE_DELETE_VALUE = 2,
    CM_POST_SET_VALUE = 16,
    CM_POST_DELETE_VALUE = 17
};

typedef struct {
    RegistryCallback routine;
    NtDriver *driver;
    void *context;
    UINT64 cookie;
    UINT32 running;
    bool removing;
    char altitude[2 * CM_ALTITUDE_DIGITS];
} CmCallback;

typedef struct {
    CmCallback *callback;
    void *context;
} CmInvocation;

typedef struct {
    void *object;
    NT_UNICODE_STRING *name;
    UINT32 title, type;
    const void *data;
    UINT32 size;
    void *call_context, *object_context, *reserved;
} CmSetValueInfo;

typedef struct {
    void *object;
    NT_UNICODE_STRING *name;
    void *call_context, *object_context, *reserved;
} CmDeleteValueInfo;

typedef struct {
    void *object;
    NTSTATUS status;
    void *pre_info;
    NTSTATUS return_status;
    void *call_context, *object_context, *reserved;
} CmPostInfo;

_Static_assert(sizeof(CmSetValueInfo) == 64 && sizeof(CmDeleteValueInfo) == 40 &&
               sizeof(CmPostInfo) == 56, "registry callback ABI");

static KSpinLock g_cm_lock = KSPINLOCK_INIT;
static CmCallback g_cm_callbacks[CM_CALLBACK_SLOTS];
static UINT64 g_cm_cookie;
static UINT32 g_cm_count;

/* Align the integral and fractional digits so byte ordering is numeric. */
static bool parse_altitude(const NT_UNICODE_STRING *s, char out[2 * CM_ALTITUDE_DIGITS])
{
    if (!s || !s->Buffer || !s->Length || (s->Length & 1) || s->Length > s->MaximumLength)
        return false;
    unsigned int length = s->Length / 2, dot = 0;
    while (dot < length && s->Buffer[dot] != '.') dot++;
    unsigned int fraction = dot < length ? length - dot - 1 : 0;
    if (!dot || dot > CM_ALTITUDE_DIGITS || fraction > CM_ALTITUDE_DIGITS) return false;
    memset(out, '0', 2 * CM_ALTITUDE_DIGITS);
    for (unsigned int i = 0; i < length; i++) {
        if (i == dot) continue;
        UINT16 digit = s->Buffer[i];
        if (digit < '0' || digit > '9') return false;
        out[CM_ALTITUDE_DIGITS - dot + i - (i > dot)] = (char)digit;
    }
    return true;
}

NT_API NTSTATUS nt_CmRegisterCallbackEx(RegistryCallback routine, const NT_UNICODE_STRING *altitude,
                                        NT_DRIVER_OBJECT *object, void *context, UINT64 *cookie, void *reserved)
{
    char digits[2 * CM_ALTITUDE_DIGITS];
    if (!routine || !object || !cookie || reserved || KeIrql() != PASSIVE_LEVEL ||
        !parse_altitude(altitude, digits))
        return NT_STATUS_INVALID_PARAMETER;
    NtDriver *driver = NtIoDriverOf(object);
    if (!driver) return NT_STATUS_INVALID_PARAMETER;

    IrqState irq = spin_lock_irqsave(&g_cm_lock);
    CmCallback *available = NULL;
    for (unsigned int i = 0; i < CM_CALLBACK_SLOTS; i++) {
        CmCallback *cb = &g_cm_callbacks[i];
        if (!cb->routine && !available) available = cb;
        if (cb->routine && !memcmp(cb->altitude, digits, sizeof(digits))) {
            spin_unlock_irqrestore(&g_cm_lock, irq);
            return STATUS_ALTITUDE_COLLISION;
        }
    }
    if (!available) {
        spin_unlock_irqrestore(&g_cm_lock, irq);
        return NT_STATUS_INSUFFICIENT_RESOURCES;
    }
    *available = (CmCallback){ .routine = routine, .driver = driver, .context = context, .cookie = ++g_cm_cookie };
    memcpy(available->altitude, digits, sizeof(digits));
    *cookie = available->cookie;
    __atomic_add_fetch(&g_cm_count, 1, __ATOMIC_RELAXED);
    spin_unlock_irqrestore(&g_cm_lock, irq);
    return NT_STATUS_SUCCESS;
}

NT_API NTSTATUS nt_CmUnRegisterCallback(UINT64 cookie)
{
    Thread *thread = sched_current();
    if (!cookie || KeIrql() != PASSIVE_LEVEL || (thread && thread->nt_cm_callback))
        return NT_STATUS_INVALID_PARAMETER;

    IrqState irq = spin_lock_irqsave(&g_cm_lock);
    CmCallback *callback = NULL;
    for (unsigned int i = 0; i < CM_CALLBACK_SLOTS; i++)
        if (g_cm_callbacks[i].cookie == cookie) callback = &g_cm_callbacks[i];
    if (!callback || callback->removing) {
        spin_unlock_irqrestore(&g_cm_lock, irq);
        return NT_STATUS_INVALID_PARAMETER;
    }

    callback->removing = true;
    __atomic_sub_fetch(&g_cm_count, 1, __ATOMIC_RELAXED);
    while (callback->running) {
        spin_unlock_irqrestore(&g_cm_lock, irq);
        sched_sleep_until(NULL, sched_ticks() + 1);
        irq = spin_lock_irqsave(&g_cm_lock);
    }
    memset(callback, 0, sizeof(*callback));
    spin_unlock_irqrestore(&g_cm_lock, irq);
    return NT_STATUS_SUCCESS;
}

void NtCmForgetDriver(NtDriver *driver)
{
    IrqState irq = spin_lock_irqsave(&g_cm_lock);
    for (unsigned int i = 0; i < CM_CALLBACK_SLOTS; i++) {
        CmCallback *callback = &g_cm_callbacks[i];
        if (callback->driver != driver) continue;
        if (callback->removing) callback->driver = NULL;
        else {
            memset(callback, 0, sizeof(*callback));
            __atomic_sub_fetch(&g_cm_count, 1, __ATOMIC_RELAXED);
        }
    }
    spin_unlock_irqrestore(&g_cm_lock, irq);
}

static unsigned int acquire_callbacks(CmInvocation *calls, const CmCallback *parent)
{
    unsigned int count = 0;
    IrqState irq = spin_lock_irqsave(&g_cm_lock);
    for (unsigned int i = 0; i < CM_CALLBACK_SLOTS; i++) {
        CmCallback *cb = &g_cm_callbacks[i];
        if (!cb->routine || cb->removing ||
            (parent && memcmp(cb->altitude, parent->altitude, sizeof(cb->altitude)) >= 0) ||
            !NtIoHoldDriver(cb->driver))
            continue;

        cb->running++;
        unsigned int at = count++;
        while (at && memcmp(cb->altitude, calls[at - 1].callback->altitude, sizeof(cb->altitude)) > 0) {
            calls[at] = calls[at - 1];
            at--;
        }
        calls[at] = (CmInvocation){cb, NULL};
    }
    spin_unlock_irqrestore(&g_cm_lock, irq);
    return count;
}

static void release_callbacks(CmInvocation *calls, unsigned int count)
{
    for (unsigned int i = 0; i < count; i++) {
        CmCallback *cb = calls[i].callback;
        IrqState irq = spin_lock_irqsave(&g_cm_lock);
        NtDriver *driver = cb->driver;
        cb->running--;
        spin_unlock_irqrestore(&g_cm_lock, irq);
        NtIoReleaseDriver(driver);
    }
}

NTSTATUS NtCmEditValue(void *key, NT_UNICODE_STRING *name, UINT32 title, UINT32 type,
                       const void *data, UINT32 size, bool remove, NTSTATUS (*edit)(void *), void *context)
{
    Thread *thread = sched_current();
    if (!thread || !__atomic_load_n(&g_cm_count, __ATOMIC_RELAXED))
        return edit(context);

    CmCallback *parent = thread->nt_cm_callback;
    CmInvocation calls[CM_CALLBACK_SLOTS];
    unsigned int count = acquire_callbacks(calls, parent), completed = 0;
    CmSetValueInfo set = { .object = key, .name = name, .title = title, .type = type, .data = data, .size = size };
    CmDeleteValueInfo del = { .object = key, .name = name };
    void *pre = remove ? (void *)&del : (void *)&set;
    void **call_context = remove ? &del.call_context : &set.call_context;
    void *pre_class = (void *)(uintptr_t)(remove ? CM_PRE_DELETE_VALUE : CM_PRE_SET_VALUE);
    void *post_class = (void *)(uintptr_t)(remove ? CM_POST_DELETE_VALUE : CM_POST_SET_VALUE);
    NTSTATUS status = NT_STATUS_SUCCESS;
    for (; completed < count; completed++) {
        CmCallback *cb = calls[completed].callback;
        thread->nt_cm_callback = cb;
        *call_context = NULL;
        status = cb->routine(cb->context, pre_class, pre);
        calls[completed].context = *call_context;
        if (!NT_SUCCESS(status)) break;
    }

    thread->nt_cm_callback = parent;
    if (status == STATUS_CALLBACK_BYPASS) status = NT_STATUS_SUCCESS;
    else if (NT_SUCCESS(status)) status = edit(context);

    while (completed) {
        CmInvocation *call = &calls[--completed];
        thread->nt_cm_callback = call->callback;
        *call_context = call->context;
        CmPostInfo post = {
            .object = NT_SUCCESS(status) ? key : NULL,
            .status = status, .pre_info = pre, .return_status = status, .call_context = call->context
        };
        if (call->callback->routine(call->callback->context, post_class, &post) == STATUS_CALLBACK_BYPASS)
            status = post.return_status;
    }
    thread->nt_cm_callback = parent;
    release_callbacks(calls, count);
    return status;
}
