/* Kernel-issued authority, the desktop control queue and its test display grant. */
#include "um_internal.h"
#include "../../include/nova_wm.h"
#include "../ke/printf.h"
#include "../ke/probe.h"
#include "../ke/waitq.h"
#include "../gdi/gdi.h"
#include "../hal/display.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../wm/consent.h"
#include "../wm/logon.h"
#include "../wm/wm.h"

#define ST_ACCESS_DENIED          0xC0000022u
#define ST_INVALID_PARAMETER      0xC000000Du
#define ST_REVISION_MISMATCH      0xC0000059u
#define ST_INVALID_DEVICE_STATE   0xC0000184u
#define ST_TIMEOUT                0x00000102u
#define ST_NO_MEMORY              0xC0000017u
#define ST_DEVICE_NOT_READY       0xC00000A3u
#define ST_NOT_SUPPORTED          0xC00000BBu

#define WM_HEARTBEAT_TICKS 500
#define WM_WATCHDOG_TICKS 3000
#define WM_RESTART_TICKS 100

/* Protected by DesktopLock. The single outstanding request stays present
 * until acknowledged, so a failed CopyToUser cannot lose a message. */
static WaitQueue g_events = WAITQ_INIT;
static UmProcess *g_owner;
static UINT64 g_epoch, g_sequence, g_pending;
static UINT64 g_deadline, g_ping_at, g_retry_at;
static UINT32 g_session;
static bool g_launching, g_registered, g_delivered, g_revoked;

#ifdef NOVA_WM_DISPLAY_TEST
#define WM_DISPLAY_LEFT 64
#define WM_DISPLAY_TOP 64

_Static_assert(NOVA_WM_DISPLAY_SIDE * NOVA_WM_DISPLAY_SIDE * sizeof(UINT32) == PAGE_SIZE,
               "one dedicated staging page");

static UINT64 g_display_generation = 1, g_last_grant;
static struct {
    UINT32 *pixels;
    UINT64 address, grant, sequence;
    GdiRect last_damage;
} g_display;

/* The view's teardown only drops its mapping of the page. The display
 * lease owns that page independently of the view. */
static void display_view_released(void *ctx) { (void)ctx; }
#endif

bool UmWmDisplayActive(void)
{
#ifdef NOVA_WM_DISPLAY_TEST
    return g_display.pixels != NULL;
#else
    return false;
#endif
}

void UmWmDisplayReset(void)
{
#ifdef NOVA_WM_DISPLAY_TEST
    if (++g_display_generation == 0) ++g_display_generation;
    if (!g_display.pixels) return;
    um_unmap_view_at(g_owner, g_display.address, &g_display);
    kernel_free_pages(g_display.pixels, 1);
    kprintf("[WM DISPLAY] revoked grant %llu\n", (unsigned long long)g_display.grant);
    memset(&g_display, 0, sizeof(g_display));
    WmInvalidateBackground();
    WmInvalidate();
#endif
}

static void queue_ping(UINT64 now)
{
    if (++g_sequence == 0) ++g_sequence;
    g_pending = g_sequence;
    g_delivered = false;
    g_deadline = now + WM_WATCHDOG_TICKS;
    waitq_wake(&g_events);
}

bool UmWmRoleCanLaunch(UINT32 session)
{
    return g_launching && !g_owner && session == g_session && session == um_session_rid();
}

void UmWmRoleLaunchFinished(UmProcess *p)
{
    g_launching = false;
    if (!p) {
        g_retry_at = sched_ticks() + WM_RESTART_TICKS;
        return;
    }
    g_owner = p;
    if (++g_epoch == 0) ++g_epoch;
    g_sequence = 0;
    g_deadline = sched_ticks() + WM_WATCHDOG_TICKS;
}

void UmWmRoleProcessGone(UmProcess *p)
{
    if (g_owner != p) return;
    kprintf("[WM ROLE] released PID %u epoch %llu\n", p->pid, (unsigned long long)g_epoch);
    UmWmDisplayReset();
    g_owner = NULL;
    g_registered = g_delivered = g_revoked = false;
    g_pending = 0;
    g_retry_at = sched_ticks() + WM_RESTART_TICKS;
    waitq_wake(&g_events);
}

void UmWmRolePoll(bool available)
{
#ifndef NOVA_WM_ROLE_TEST
    (void)available;
#else
    UINT32 session = available ? um_session_rid() : 0;
    g_session = session && um_session_signed_in(session) ? session : 0;

    UINT64 now = sched_ticks();
    if (g_owner) {
        if (g_revoked) return;
        if (g_owner->exited || g_owner->kill_pending || g_owner->session != g_session || now >= g_deadline) {
            g_revoked = true;
            UmWmDisplayReset();
            waitq_wake(&g_events);
            if (!g_owner->exited && !g_owner->kill_pending) {
                kprintf("[WM ROLE] revoking PID %u (%s)\n", g_owner->pid,
                        g_owner->session != g_session ? "session unavailable" : "control timeout");
                UmKill(g_owner, 1);
            }
        } else if (g_registered && !g_pending && now >= g_ping_at) {
            queue_ping(now);
        }
        return;
    }
    if (!g_session || g_launching || now < g_retry_at) return;
    g_launching = true;
    if (!UmSpawnWmRole(g_session)) UmWmRoleLaunchFinished(NULL);
#endif
}

static NovaWmReply make_reply(UINT32 size, UINT16 event, UINT64 sequence)
{
    return (NovaWmReply){
        .size = size, .version = NOVA_WM_PROTOCOL_VERSION, .event = event,
        .epoch = g_epoch, .sequence = sequence, .session = g_session,
    };
}

static bool copy_reply(UINT64 address, UINT16 event, UINT64 sequence)
{
    NovaWmReply reply = make_reply(sizeof(reply), event, sequence);
    return NT_SUCCESS(CopyToUser((void *)(uintptr_t)address, &reply, sizeof(reply)));
}

#ifdef NOVA_WM_DISPLAY_TEST
static UINT64 display_acquire(UmProcess *p, UINT64 reply)
{
    /* This diagnostic grant requires a software scanout. The normal GPU
     * path keeps its ownership, including host writes still in flight. */
    if (!DisplayCanTestWmGrant()) return ST_NOT_SUPPORTED;
    if (g_display.pixels) return ST_INVALID_DEVICE_STATE;
    if (!GdiHasBackBuffer() || DisplayHeadCount() != 1 ||
        GdiScreenW() < WM_DISPLAY_LEFT + NOVA_WM_DISPLAY_SIDE ||
        GdiScreenH() < WM_DISPLAY_TOP + NOVA_WM_DISPLAY_SIDE)
        return ST_DEVICE_NOT_READY;

    UINT32 *page = kernel_alloc_pages(1);
    if (!page) return ST_NO_MEMORY;
    memset(page, 0, PAGE_SIZE);
    PADDR pa = VIRT_TO_PHYS(page);
    UINT64 address = um_map_frames_view(p, &pa, 1, 0x04 /* PAGE_READWRITE */,
                                        display_view_released, &g_display);
    if (!address) {
        kernel_free_pages(page, 1);
        return ST_NO_MEMORY;
    }
    if (++g_last_grant == 0) ++g_last_grant;
    NovaWmDisplayGrant grant = {
        .header = make_reply(sizeof(grant), NOVA_WM_EVENT_DISPLAY_GRANT, 0),
        .generation = g_display_generation, .grant = g_last_grant, .address = address,
        .bytes = PAGE_SIZE, .stride = NOVA_WM_DISPLAY_SIDE * sizeof(UINT32),
        .x = WM_DISPLAY_LEFT, .y = WM_DISPLAY_TOP,
        .width = NOVA_WM_DISPLAY_SIDE, .height = NOVA_WM_DISPLAY_SIDE,
        .scale = (UINT32)GdiMonitorScale(0),
    };
    if (!NT_SUCCESS(CopyToUser((void *)(uintptr_t)reply, &grant, sizeof(grant)))) {
        um_unmap_view_at(p, address, &g_display);
        kernel_free_pages(page, 1);
        return UM_STATUS_ACCESS_VIOLATION;
    }
    WmCursorHide();
    g_display.pixels = page;
    g_display.address = address;
    g_display.grant = grant.grant;
    return 0;
}

static UINT64 display_present(const NovaWmDisplayRequest *r, UINT64 reply)
{
    if (r->x < 0 || r->y < 0 || r->x >= NOVA_WM_DISPLAY_SIDE || r->y >= NOVA_WM_DISPLAY_SIDE ||
        !r->width || !r->height || r->width > NOVA_WM_DISPLAY_SIDE - (UINT32)r->x ||
        r->height > NOVA_WM_DISPLAY_SIDE - (UINT32)r->y)
        return ST_INVALID_PARAMETER;
    GdiRect damage = RECT(WM_DISPLAY_LEFT + r->x, WM_DISPLAY_TOP + r->y, r->width, r->height);
    UINT64 sequence = r->header.sequence;
    if (sequence < g_display.sequence) return ST_INVALID_DEVICE_STATE;
    if (sequence == g_display.sequence) {
        /* Retry a reply that could not be copied after submission. */
        GdiRect last = g_display.last_damage;
        if (damage.x != last.x || damage.y != last.y || damage.w != last.w || damage.h != last.h)
            return ST_INVALID_DEVICE_STATE;
    } else {
        if (!GdiHasBackBuffer() || !GdiSetBounds(&damage)) return ST_DEVICE_NOT_READY;
        const UINT32 *pixels = g_display.pixels + (UINT32)r->y * NOVA_WM_DISPLAY_SIDE + (UINT32)r->x;
        GdiBlitBGRA(damage, pixels, NOVA_WM_DISPLAY_SIDE);
        GdiPresent();
        GdiFlip();
        if (!g_display.sequence)
            kprintf("[WM DISPLAY] presented grant %llu generation %llu at %d,%d %dx%d scale %d\n",
                    (unsigned long long)g_display.grant, (unsigned long long)g_display_generation,
                    damage.x, damage.y, damage.w, damage.h, GdiMonitorScale(0));
        g_display.sequence = sequence;
        g_display.last_damage = damage;
    }
    return copy_reply(reply, NOVA_WM_EVENT_DISPLAY_ACK, sequence) ? 0 : UM_STATUS_ACCESS_VIOLATION;
}
#endif

static UINT64 display_ctl(UmProcess *p, const NovaWmDisplayRequest *r, UINT64 reply)
{
#ifndef NOVA_WM_DISPLAY_TEST
    (void)p;
    (void)r;
    (void)reply;
    return ST_NOT_SUPPORTED;
#else
    if (LogonActive() || ConsentActive()) return ST_ACCESS_DENIED;
    if (r->header.operation == NOVA_WM_DISPLAY_ACQUIRE) return display_acquire(p, reply);
    if (g_display.pixels && !DisplayCanTestWmGrant()) UmWmDisplayReset();
    if (!g_display.pixels || r->grant != g_display.grant || r->generation != g_display_generation)
        return ST_INVALID_DEVICE_STATE;
    if (r->header.operation == NOVA_WM_DISPLAY_PRESENT) return display_present(r, reply);
    UmWmDisplayReset();
    return 0;
#endif
}

_Static_assert(NOVA_WM_SURFACE_LIMIT == WM_MAX_WINDOWS, "surface list fits the WM window table");

static UINT64 surface_list(UINT64 reply)
{
    WND *order[WM_MAX_WINDOWS];
    int count = WmListPaintOrder(order);
    NovaWmSurfaceList list;
    list.count = 0;
    list.reserved = 0;
    for (int i = 0; i < count; i++) {
        if (UmGuiWmDescribeSurface(order[i], g_session, &list.surfaces[list.count]))
            list.count++;
    }
    size_t size = offsetof(NovaWmSurfaceList, surfaces) + list.count * sizeof(list.surfaces[0]);
    list.header = make_reply((UINT32)size, NOVA_WM_EVENT_SURFACE_LIST, 0);
    return NT_SUCCESS(CopyToUser((void *)(uintptr_t)reply, &list, size)) ? 0 : UM_STATUS_ACCESS_VIOLATION;
}

static UINT64 surface_ctl(const NovaWmCopySurfaceRequest *r, UINT64 reply, size_t bytes)
{
    if (LogonActive() || ConsentActive()) return ST_ACCESS_DENIED;
    if (r->header.operation == NOVA_WM_LIST_SURFACES) return surface_list(reply);

    void *pixels = kmalloc(bytes);
    if (!pixels) return ST_NO_MEMORY;
    UINT64 status;
    if (!UmGuiWmCopySurface(g_session, &r->expected, &r->slice, pixels, bytes))
        status = ST_INVALID_DEVICE_STATE;
    else
        status = NT_SUCCESS(CopyToUser((void *)(uintptr_t)reply, pixels, bytes)) ? 0 : UM_STATUS_ACCESS_VIOLATION;
    kfree(pixels);
    return status;
}

static UINT64 sys_wm_ctl(UINT64 address, UINT64 size, UINT64 reply, UINT64 reply_size)
{
    UmProcess *p = UmCurrent();
    if (!p || p->wow || !p->wm_role) return ST_ACCESS_DENIED;
    union {
        NovaWmRequest header;
        NovaWmDisplayRequest display;
        NovaWmCopySurfaceRequest surface;
    } request = {0};
    if (size != sizeof(request.header) && size != sizeof(request.display) &&
        size != sizeof(request.surface)) return ST_INVALID_PARAMETER;
    if (!NT_SUCCESS(CopyFromUser(&request, (const void *)(uintptr_t)address, size)))
        return UM_STATUS_ACCESS_VIOLATION;
    NovaWmRequest q = request.header;
    if (q.version != NOVA_WM_PROTOCOL_VERSION) return ST_REVISION_MISMATCH;
    if (q.size != size || q.reserved ||
        q.operation < NOVA_WM_REGISTER || q.operation > NOVA_WM_COPY_SURFACE)
        return ST_INVALID_PARAMETER;
    size_t expected_size = sizeof(q);
    if (q.operation == NOVA_WM_COPY_SURFACE) expected_size = sizeof(request.surface);
    if (q.operation == NOVA_WM_DISPLAY_PRESENT || q.operation == NOVA_WM_DISPLAY_RELEASE)
        expected_size = sizeof(request.display);
    if (size != expected_size) return ST_INVALID_PARAMETER;
    if (q.wait_ms > NOVA_WM_WAIT_MAX_MS || (q.operation != NOVA_WM_WAIT && q.wait_ms))
        return ST_INVALID_PARAMETER;
    bool sequence_required = q.operation == NOVA_WM_ACK || q.operation == NOVA_WM_DISPLAY_PRESENT;
    if ((q.sequence != 0) != sequence_required) return ST_INVALID_PARAMETER;
    if (q.operation == NOVA_WM_DISPLAY_RELEASE &&
        (request.display.x || request.display.y || request.display.width || request.display.height))
        return ST_INVALID_PARAMETER;
    UINT64 expected_reply = sizeof(NovaWmReply);
    switch (q.operation) {
        case NOVA_WM_ACK:
        case NOVA_WM_DISPLAY_RELEASE: expected_reply = 0; break;
        case NOVA_WM_DISPLAY_ACQUIRE: expected_reply = sizeof(NovaWmDisplayGrant); break;
        case NOVA_WM_LIST_SURFACES: expected_reply = sizeof(NovaWmSurfaceList); break;
        case NOVA_WM_COPY_SURFACE:
            if (!NovaWmSurfaceSliceFits(&request.surface.expected, &request.surface.slice, reply_size))
                return ST_INVALID_PARAMETER;
            expected_reply = reply_size;
            break;
    }
    if (reply_size != expected_reply || (!reply) != (!expected_reply)) return ST_INVALID_PARAMETER;
    if (q.operation == NOVA_WM_REGISTER ? q.epoch != 0 : q.epoch == 0)
        return ST_INVALID_PARAMETER;

    UINT64 until = sched_ticks() + (q.wait_ms + 9) / 10;
    for (;;) {
        UINT32 wake = waitq_gen(&g_events);
        DesktopLockAlone();
        if (g_owner != p || g_revoked || p->exited || p->kill_pending ||
            p->session != g_session || p->session != um_session_rid()) {
            DesktopUnlockAlone();
            return ST_ACCESS_DENIED;
        }
        UINT64 status = 0;
        if (q.operation == NOVA_WM_REGISTER) {
            if (g_registered) status = ST_INVALID_DEVICE_STATE;
            else if (!copy_reply(reply, NOVA_WM_EVENT_NONE, 0)) status = UM_STATUS_ACCESS_VIOLATION;
            else {
                g_registered = true;
                queue_ping(sched_ticks());
                kprintf("[WM ROLE] registered PID %u session %u epoch %llu\n",
                        p->pid, p->session, (unsigned long long)g_epoch);
            }
        } else if (!g_registered || q.epoch != g_epoch) {
            status = ST_INVALID_DEVICE_STATE;
        } else if (q.operation == NOVA_WM_LIST_SURFACES || q.operation == NOVA_WM_COPY_SURFACE) {
            status = surface_ctl(&request.surface, reply, reply_size);
        } else if (q.operation >= NOVA_WM_DISPLAY_ACQUIRE) {
            status = display_ctl(p, &request.display, reply);
        } else if (q.operation == NOVA_WM_ACK) {
            if (!g_delivered || q.sequence != g_pending) status = ST_INVALID_DEVICE_STATE;
            else {
                if (g_pending == 1)
                    kprintf("[WM ROLE] control acknowledged epoch %llu sequence 1\n",
                            (unsigned long long)g_epoch);
                g_pending = 0;
                g_delivered = false;
                g_ping_at = sched_ticks() + WM_HEARTBEAT_TICKS;
                g_deadline = g_ping_at + WM_WATCHDOG_TICKS;
            }
        } else if (g_pending) {
            if (!copy_reply(reply, NOVA_WM_EVENT_PING, g_pending)) status = UM_STATUS_ACCESS_VIOLATION;
            else g_delivered = true;
        } else {
            status = ST_TIMEOUT;
        }
        DesktopUnlockAlone();

        if (status != ST_TIMEOUT) return status;
        UINT64 now = sched_ticks();
        if (now >= until) return ST_TIMEOUT;
        if (um_stopping()) return ST_ACCESS_DENIED;
        waitq_wait(&g_events, wake, until - now);
    }
}

void UmWmRoleInstall(void)
{
    um_install(SYSCALL_NtNovaWmCtl, sys_wm_ctl);
}
