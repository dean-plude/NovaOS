#include "um_scanout_turn.h"
#include "um.h"
#include "../gdi/gdi.h"
#include "../hal/display.h"
#include "../ke/scheduler.h"
#include "../ke/smp.h"
#include "../wm/wm.h"

#define SCANOUT_DRAIN_TICKS 100

/* Everything except the observer flags is serialized by DesktopLock. */
static struct ScanoutTurn {
    VgpuScreen screen;                    /* pinned until normal disarm */
    VgpuScanoutCheckpoint frontier;
    UmScanoutOwner owner;
    UmScanoutPhase phase;
    UINT64 serial, deadline, direct_sequence;
    VgpuFlushTicket upload;
    GdiRect damage;
    UINT64 upload_deadline;
    bool software_frame, full_damage, redraw;
} g_turn;
static bool g_armed;
static UINT64 g_bitmap_ticket;
static UINT32 g_kick;
static Thread *g_worker;

bool UmScanoutArmed(void)
{
    return __atomic_load_n(&g_armed, __ATOMIC_ACQUIRE);
}

static bool desktop_owned(void)
{
    return DesktopLockOwner() == sched_current();
}

static bool output_current(void)
{
    VgpuScreen live;
    return DisplayHeadCount() == 1 && DisplayHeadScreen(0, &live) &&
           um_scanout_same_output(g_turn.screen.ram, live.ram);
}

static bool writer_current(void)
{
    VgpuScanoutCheckpoint live;
    return output_current() && VgpuScanoutCapture(&live) && live.device == g_turn.frontier.device &&
           live.epoch == g_turn.frontier.epoch;
}

static void wake_worker(void)
{
    __atomic_store_n(&g_kick, 1, __ATOMIC_RELEASE);
    sched_unblock(g_worker);
}

static void begin_drain(void)
{
    g_turn.phase = UM_SCANOUT_FAILED;
    g_turn.direct_sequence = 0;
    VgpuScanoutCheckpoint frontier;
    if (g_turn.serial == UINT64_MAX || !output_current() ||
        !VgpuScanoutCapture(&frontier) || frontier.device != g_turn.frontier.device ||
        frontier.epoch != g_turn.frontier.epoch)
        return;
    g_turn.frontier = frontier;
    ++g_turn.serial;
    g_turn.deadline = sched_ticks() + SCANOUT_DRAIN_TICKS;
    g_turn.phase = UM_SCANOUT_DRAINING;
    wake_worker();
}

static void software_turn(void)
{
    __atomic_store_n(&g_bitmap_ticket, 0, __ATOMIC_RELEASE);
    g_turn.owner = (UmScanoutOwner){0};
    g_turn.phase = UM_SCANOUT_SOFTWARE;
    g_turn.software_frame = false;
    WmInvalidateBackground();
}

/* Seal the CPU damage under DesktopLock, after all composing and cursor
 * stores have completed. Once staged, no CPU or direct writer can start. */
static VgpuFlushTicket stage_upload(void)
{
    if (g_turn.phase != UM_SCANOUT_SOFTWARE || !g_turn.damage.w) return (VgpuFlushTicket){0};
    if (g_turn.upload.serial) return g_turn.upload;
    if (!writer_current() || sched_ticks() >= g_turn.upload_deadline) {
        g_turn.phase = UM_SCANOUT_FAILED;
        return (VgpuFlushTicket){0};
    }
    GdiRect d = g_turn.damage;
    VgpuFlushBegin begin = VgpuFlushTry(&g_turn.screen, d.x, d.y, d.w, d.h, &g_turn.upload);
    if (begin == VGPU_FLUSH_DENIED) g_turn.phase = UM_SCANOUT_FAILED;
    return g_turn.upload;
}

static void finish_upload(VgpuFlushTicket ticket, VgpuFlushResult result)
{
    if (g_turn.phase != UM_SCANOUT_SOFTWARE || g_turn.upload.serial != ticket.serial) return;
    if (!writer_current() ||
        (result == VGPU_FLUSH_PENDING && sched_ticks() >= g_turn.upload_deadline)) {
        g_turn.phase = UM_SCANOUT_FAILED;
        return;
    }
    if (result == VGPU_FLUSH_PENDING) return;
    if (result != VGPU_FLUSH_VISIBLE && result != VGPU_FLUSH_RETIRED_ERROR) {
        g_turn.phase = UM_SCANOUT_FAILED;
        return;
    }

    if (result == VGPU_FLUSH_VISIBLE && g_turn.full_damage) g_turn.software_frame = true;
    if (result == VGPU_FLUSH_RETIRED_ERROR) g_turn.software_frame = false;
    g_turn.upload = (VgpuFlushTicket){0};
    g_turn.damage = (GdiRect){0};
    g_turn.full_damage = false;
    if (g_turn.redraw || result == VGPU_FLUSH_RETIRED_ERROR) WmInvalidateBackground();
    g_turn.redraw = false;
}

static void scanout_worker(void *context)
{
    (void)context;
    bkl_release();
    for (;;) {
        __atomic_store_n(&g_kick, 0, __ATOMIC_RELEASE);
        DesktopLockAlone();
        UINT64 serial = g_turn.phase == UM_SCANOUT_DRAINING ? g_turn.serial : 0;
        VgpuScanoutCheckpoint frontier = g_turn.frontier;
        VgpuFlushTicket upload = stage_upload();
        bool waiting_to_stage = g_turn.phase == UM_SCANOUT_SOFTWARE && g_turn.damage.w;
        DesktopUnlockAlone();

        if (upload.serial) {
            VgpuFlushResult result = VgpuFlushPoll(&upload);
            DesktopLockAlone();
            finish_upload(upload, result);
            DesktopUnlockAlone();
            if (result == VGPU_FLUSH_PENDING) sched_sleep_until(&g_kick, sched_ticks() + 1);
            continue;
        }

        if (!serial) {
            sched_sleep_until(&g_kick, sched_ticks() + (waiting_to_stage ? 1 : 100));
            continue;
        }
        VgpuScanoutRetirement actual = VgpuScanoutPoll(&frontier);
        DesktopLockAlone();
        if (g_turn.phase == UM_SCANOUT_DRAINING && g_turn.serial == serial) {
            if (!writer_current() ||
                (actual == VGPU_SCANOUT_PENDING && sched_ticks() >= g_turn.deadline)) {
                g_turn.phase = UM_SCANOUT_FAILED;
            } else {
                g_turn.phase = um_scanout_retired(actual, g_turn.owner.id != 0);
                if (g_turn.phase == UM_SCANOUT_SOFTWARE) software_turn();
                if (g_turn.phase == UM_SCANOUT_BITMAP) {
                    UmScanoutPaint paint = UmGuiScanoutRepaint(g_turn.owner);
                    if (paint == UM_SCANOUT_WINDOW_GONE) software_turn();
                    else if (paint == UM_SCANOUT_SURFACE_CHANGED) g_turn.phase = UM_SCANOUT_FAILED;
                    else __atomic_store_n(&g_bitmap_ticket, serial, __ATOMIC_RELEASE);
                }
            }
        }
        DesktopUnlockAlone();
        if (actual == VGPU_SCANOUT_PENDING) sched_sleep_until(&g_kick, sched_ticks() + 1);
    }
}

bool UmScanoutArm(void)
{
    if (!desktop_owned() || UmScanoutArmed() || UmWmDisplayActive() ||
        !GdiHasBackBuffer() || DisplayHeadCount() != 1)
        return false;
    VgpuScreen screen;
    VgpuScanoutCheckpoint frontier;
    if (!DisplayHeadScreen(0, &screen) || !screen.ram.allocation ||
        !VgpuScanoutCapture(&frontier) || frontier.device != screen.ram.device ||
        !UmGuiScanoutPrepare())
        return false;
    if (!g_worker && !(g_worker = sched_create_thread("scanout drain", scanout_worker, NULL, PRIO_DESKTOP)))
        return false;
    if (!VgpuRamPin(&screen)) return false;
    g_turn = (struct ScanoutTurn){ .screen = screen, .frontier = frontier, .serial = g_turn.serial };
    begin_drain();
    if (g_turn.phase == UM_SCANOUT_FAILED) {
        VgpuRamUnpin(screen.ram);
        g_turn.phase = UM_SCANOUT_OFF;
        return false;
    }
    __atomic_store_n(&g_armed, true, __ATOMIC_RELEASE);
    return true;
}

bool UmScanoutDisarm(void)
{
    if (!desktop_owned()) return false;
    if (!UmScanoutArmed()) return true;
    if (g_turn.phase == UM_SCANOUT_DIRECT) begin_drain();
    if (g_turn.phase != UM_SCANOUT_SOFTWARE || !g_turn.software_frame ||
        g_turn.damage.w || g_turn.upload.serial || !writer_current()) return false;
    VgpuRamUnpin(g_turn.screen.ram);
    g_turn.phase = UM_SCANOUT_OFF;
    __atomic_store_n(&g_armed, false, __ATOMIC_RELEASE);
    return true;
}

bool UmScanoutBeforeCpu(void)
{
    if (!UmScanoutArmed()) return true;
    if (!desktop_owned()) return false;
    if (g_turn.phase == UM_SCANOUT_DIRECT) begin_drain();
    return g_turn.phase == UM_SCANOUT_SOFTWARE && !g_turn.upload.serial && writer_current();
}

bool UmScanoutBeforeCursor(void)
{
    if (UmScanoutBeforeCpu()) return true;
    if (desktop_owned() && g_turn.phase == UM_SCANOUT_SOFTWARE && g_turn.upload.serial)
        g_turn.redraw = true;
    return false;
}

void UmScanoutCpuDamage(int head, int x, int y, int w, int h)
{
    if (!UmScanoutArmed() || !desktop_owned() || head != 0 ||
        g_turn.phase != UM_SCANOUT_SOFTWARE || g_turn.upload.serial ||
        w <= 0 || h <= 0 || x < 0 || y < 0 ||
        x > g_turn.screen.stride - w || y > g_turn.screen.lines - h)
        return;
    GdiRect *d = &g_turn.damage;
    if (!x && !y && w == g_turn.screen.stride && h == g_turn.screen.lines)
        g_turn.full_damage = true;
    if (!d->w) {
        *d = (GdiRect){x, y, w, h};
        g_turn.upload_deadline = sched_ticks() + SCANOUT_DRAIN_TICKS;
    } else {
        int right = x + w > d->x + d->w ? x + w : d->x + d->w;
        int bottom = y + h > d->y + d->h ? y + h : d->y + d->h;
        if (x < d->x) d->x = x;
        if (y < d->y) d->y = y;
        d->w = right - d->x;
        d->h = bottom - d->y;
    }
    wake_worker();
}

bool UmScanoutBeforeDirect(const VgpuScreen *screen, UmScanoutOwner owner)
{
    if (!UmScanoutArmed()) return true;
    if (!desktop_owned() || !owner.id || !owner.surface ||
        !um_scanout_same_output(g_turn.screen.ram, screen->ram) || !writer_current())
        return false;
    if (g_turn.phase == UM_SCANOUT_DIRECT) return um_scanout_same_owner(g_turn.owner, owner);
    if (g_turn.phase != UM_SCANOUT_SOFTWARE || !g_turn.software_frame) return false;
    g_turn.phase = UM_SCANOUT_DIRECT;
    g_turn.owner = owner;
    g_turn.direct_sequence = 0;
    UmWmDisplayReset();
    return true;
}

void UmScanoutDirectSubmitted(UmScanoutOwner owner, UINT64 sequence)
{
    if (UmScanoutArmed() && desktop_owned() && g_turn.phase == UM_SCANOUT_DIRECT &&
        um_scanout_same_owner(g_turn.owner, owner))
        g_turn.direct_sequence = sequence;
}

void UmScanoutStopDirect(UmScanoutOwner owner)
{
    if (UmScanoutArmed() && desktop_owned() && g_turn.phase == UM_SCANOUT_DIRECT &&
        um_scanout_same_owner(g_turn.owner, owner))
        begin_drain();
}

void UmScanoutOwnerGone(UmScanoutOwner owner)
{
    if (!UmScanoutArmed() || !desktop_owned() || !um_scanout_same_owner(g_turn.owner, owner))
        return;
    g_turn.owner = (UmScanoutOwner){0};
    if (g_turn.phase == UM_SCANOUT_DIRECT) begin_drain();
    if (g_turn.phase == UM_SCANOUT_BITMAP && writer_current()) software_turn();
}

bool UmScanoutAllowNotification(const VgpuScreen *screen, UINT64 sequence)
{
    return !UmScanoutArmed() || (desktop_owned() && g_turn.phase == UM_SCANOUT_DIRECT &&
           sequence && sequence == g_turn.direct_sequence && writer_current() &&
           um_scanout_same_output(g_turn.screen.ram, screen->ram));
}

UINT64 UmScanoutBitmapTicket(void)
{
    return __atomic_load_n(&g_bitmap_ticket, __ATOMIC_ACQUIRE);
}

void UmScanoutBitmapPresented(UINT64 ticket, UmScanoutOwner owner, bool full)
{
    if (desktop_owned() && writer_current() &&
        um_scanout_fresh(g_turn.phase, UmScanoutBitmapTicket(), ticket, g_turn.owner, owner, full))
        software_turn();
}
