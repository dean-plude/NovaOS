#include "um_scanout_turn.h"
#include "um.h"
#include "../gdi/gdi.h"
#ifdef NOVA_WM_GL_PROBE
#include "../fs/recovery.h"
#include "../fs/setup.h"
#endif
#include "../hal/display.h"
#include "../ke/scheduler.h"
#include "../ke/smp.h"
#include "../wm/wm.h"
#include "../wm/consent.h"
#include "../wm/logon.h"
#include "../ke/printf.h"

#define SCANOUT_DRAIN_TICKS 100
#ifdef NOVA_WM_GL_RUNTIME
#define SCANOUT_LATE_UPLOAD_TICKS 200
#define SCANOUT_LATE_POLL_TICKS 5
#endif

/* Everything except the observer flags is serialized by DesktopLock. */
static struct ScanoutTurn {
    VgpuScreen screen;                    /* pinned until normal disarm */
    VgpuScanoutCheckpoint frontier;
    UmScanoutOwner owner;
    UmScanoutPhase phase;
    UINT64 serial, deadline;
    VgpuDirectTicket direct;
    VgpuFlushTicket upload;
    GdiRect damage, direct_damage;
    UINT64 upload_deadline;
#ifdef NOVA_WM_GL_RUNTIME
    UINT64 late_upload_deadline;
#endif
    bool software_frame, full_damage, redraw, closing, protected, cpu_only;
} g_turn;
static bool g_armed;
static UINT64 g_bitmap_ticket;
static UINT32 g_kick;
static Thread *g_worker;

#ifdef NOVA_WM_SCANOUT_DIAG
static struct {
    UINT32 session;
    VgpuScreen screen;
    VgpuScanoutCheckpoint frontier;
    bool requested, observing, acknowledged, complete;
    bool sealed, delivered, protected_requested;
} g_diagnostic;
#endif

#if defined(NOVA_WM_GL_PROBE) || defined(NOVA_WM_SCENE_TEST)
static struct {
    UINT32 session;
    VgpuScreen screen;
    VgpuScanoutCheckpoint frontier;
    UmScanoutOwner direct_owner;
    bool probing, complete, ready, submitted, delivered, bitmap;
#ifdef NOVA_WM_GL_BOOTSTRAP
    bool preparing, cancelled, bootstrap;
#endif
#ifdef NOVA_WM_GL_RUNTIME
    bool resume_pending, resuming, protected_resume;
#endif
#ifdef NOVA_WM_SCENE_TEST
    VgpuFlushTicket qualification;
    UINT64 frame_job, next_job;
    VgpuFlushResult frame_result;
    bool revoked, reported, suspended, scene_accepted;
#endif
} g_gl;
#endif

bool UmScanoutArmed(void)
{
    return __atomic_load_n(&g_armed, __ATOMIC_ACQUIRE);
}

static bool desktop_owned(void)
{
    return DesktopLockOwner() == sched_current();
}

static bool turn_screen(bool cpu_only, VgpuScreen *screen)
{
#ifdef NOVA_WM_SCANOUT_DIAG
    if (cpu_only) return DisplayDiagnosticRamPrimary(screen);
#else
    (void)cpu_only;
#endif
#ifdef NOVA_WM_GL_PROBE
    return DisplayGlWriterPrimary(screen);
#else
    return DisplayHeadCount() == 1 && DisplayHeadScreen(0, screen);
#endif
}

static bool capture_turn(bool cpu_only, const VgpuScreen *screen, VgpuScanoutCheckpoint *frontier)
{
#ifdef NOVA_WM_SCANOUT_DIAG
    if (cpu_only) return VgpuRamQueueCapture(screen, frontier);
#else
    (void)cpu_only;
    (void)screen;
#endif
    return VgpuScanoutCapture(frontier);
}

static bool capture_live(VgpuScanoutCheckpoint *frontier)
{
    VgpuScreen live;
    return turn_screen(g_turn.cpu_only, &live) &&
        um_scanout_same_output(g_turn.screen.ram, live.ram) &&
        capture_turn(g_turn.cpu_only, &live, frontier) &&
        frontier->device == g_turn.frontier.device && frontier->epoch == g_turn.frontier.epoch;
}

static bool writer_current(void)
{
    VgpuScanoutCheckpoint live;
    return capture_live(&live);
}

static void wake_worker(void)
{
    __atomic_store_n(&g_kick, 1, __ATOMIC_RELEASE);
    sched_unblock(g_worker);
}

static void begin_drain(void)
{
    g_turn.phase = UM_SCANOUT_FAILED;
    VgpuScanoutCheckpoint frontier;
    if (g_turn.serial == UINT64_MAX || !capture_live(&frontier)) return;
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
#ifdef NOVA_WM_SCANOUT_DIAG
    if (begin == VGPU_FLUSH_STAGED && g_turn.cpu_only && g_turn.full_damage && !g_diagnostic.sealed) {
        g_diagnostic.sealed = true;
        kprintf("[WM SCANOUT DIAG] full 2D sealed serial %llu %dx%d\n", g_turn.upload.serial, d.w, d.h);
    }
#endif
    return g_turn.upload;
}

static void fail_upload_wait(void)
{
#ifdef NOVA_WM_GL_RUNTIME
    /* Only the driver can retire this exact submitted ticket. A late
     * receipt may release native drawing, but cannot accept the scene. */
    if (g_turn.upload.serial && !g_turn.direct.serial && !g_turn.owner.id &&
        g_gl.session && (g_gl.bootstrap || g_gl.qualification.serial)) {
        g_turn.late_upload_deadline = sched_ticks() + SCANOUT_LATE_UPLOAD_TICKS;
        wake_worker();
    }
#endif
    g_turn.phase = UM_SCANOUT_FAILED;
}

#ifdef NOVA_WM_GL_RUNTIME
static void finish_late_upload(VgpuFlushResult result)
{
    if (!g_turn.late_upload_deadline) return;
    if (result == VGPU_FLUSH_PENDING && writer_current()) return;
    g_turn.late_upload_deadline = 0;
    if ((result != VGPU_FLUSH_VISIBLE && result != VGPU_FLUSH_RETIRED_ERROR) || !writer_current()) return;

    UmScanoutGlSceneRevoke();
    g_gl.revoked = true;
    g_gl.bootstrap = false;
    if (g_gl.frame_job) g_gl.frame_result = VGPU_FLUSH_RETIRED_ERROR;
    g_turn.upload = (VgpuFlushTicket){0};
    g_turn.damage = (GdiRect){0};
    g_turn.full_damage = g_turn.software_frame = g_turn.redraw = false;
    g_turn.phase = g_turn.closing ? UM_SCANOUT_QUIESCENT : UM_SCANOUT_SOFTWARE;
    kprintf("[WM GL SCENE] late upload retired; awaiting native software frame\n");
    WmInvalidateBackground();
}
#endif

static void finish_upload(VgpuFlushTicket ticket, VgpuFlushResult result)
{
    if (g_turn.upload.serial != ticket.serial) return;
    if (g_turn.phase == UM_SCANOUT_FAILED) {
#ifdef NOVA_WM_GL_RUNTIME
        finish_late_upload(result);
#endif
        return;
    }
    if (!writer_current()) {
        g_turn.phase = UM_SCANOUT_FAILED;
        return;
    }
    if (result == VGPU_FLUSH_PENDING && sched_ticks() >= g_turn.upload_deadline) {
        fail_upload_wait();
        return;
    }
    if (result == VGPU_FLUSH_PENDING) return;
    if (result != VGPU_FLUSH_VISIBLE && result != VGPU_FLUSH_RETIRED_ERROR) {
        g_turn.phase = UM_SCANOUT_FAILED;
        return;
    }
    g_turn.upload = (VgpuFlushTicket){0};
    if (g_turn.direct.serial) {
#ifdef NOVA_WM_GL_PROBE
        if (result == VGPU_FLUSH_VISIBLE && !g_gl.delivered) {
            g_gl.delivered = true;
            g_gl.direct_owner = g_turn.owner;
            kprintf("[WM GL DIAG] direct delivered serial %llu upload %llu\n", g_turn.direct.serial, ticket.serial);
        }
#endif
        g_turn.direct = (VgpuDirectTicket){0};
        if (result == VGPU_FLUSH_RETIRED_ERROR && g_turn.phase == UM_SCANOUT_DIRECT) begin_drain();
        return;
    }
    bool visible_full = result == VGPU_FLUSH_VISIBLE && g_turn.full_damage;
#ifdef NOVA_WM_SCENE_TEST
    if (g_gl.frame_job)
        g_gl.frame_result = visible_full ? VGPU_FLUSH_VISIBLE : VGPU_FLUSH_RETIRED_ERROR;
#endif
    if (g_turn.closing) return;
    if (visible_full) {
        g_turn.software_frame = true;
#ifdef NOVA_WM_GL_PROBE
        if (!g_gl.ready) {
            g_gl.ready = true;
            kprintf("[WM GL DIAG] software ready serial %llu\n", ticket.serial);
        }
#endif
#ifdef NOVA_WM_SCANOUT_DIAG
        if (g_turn.cpu_only && !g_diagnostic.delivered) {
            g_diagnostic.delivered = true;
            kprintf("[WM SCANOUT DIAG] full 2D delivered serial %llu\n", ticket.serial);
        }
#endif
    }
#ifdef NOVA_WM_SCENE_TEST
    bool raster_proof = g_gl.delivered && g_gl.bitmap;
#ifdef NOVA_WM_GL_BOOTSTRAP
    raster_proof |= g_gl.bootstrap && !g_gl.qualification.serial;
#endif
    if (g_gl.session && !g_gl.frame_job && visible_full && raster_proof && !g_gl.revoked &&
        (!g_gl.qualification.serial || g_gl.suspended) && !g_turn.protected && ticket.epoch == g_turn.frontier.epoch &&
        um_scanout_same_output(ticket.ram, g_turn.screen.ram)) {
        g_gl.qualification = ticket;
        g_gl.suspended = false;
        WmInvalidateBackground();
        kprintf("[WM GL SCENE] qualified software upload %llu epoch %llu allocation %llu binding %llu\n",
                ticket.serial, ticket.epoch, ticket.ram.allocation, ticket.ram.binding);
    }
#endif
    if (result == VGPU_FLUSH_RETIRED_ERROR) g_turn.software_frame = false;
    g_turn.damage = (GdiRect){0};
    g_turn.full_damage = false;
    if (g_turn.redraw || result == VGPU_FLUSH_RETIRED_ERROR) WmInvalidateBackground();
    g_turn.redraw = false;
#ifdef NOVA_WM_GL_RUNTIME
    /* A recovered native full frame retires a revoked runtime writer. */
    if (visible_full && g_gl.revoked && !g_gl.frame_job && !g_turn.protected && UmScanoutDisarm())
        kprintf("[WM GL SCENE] native software delivery restored; writer released\n");
#endif
#if defined(NOVA_WM_GL_SCANOUT_DIAG) && !defined(NOVA_WM_GL_SCENE_DIAG)
    if (result == VGPU_FLUSH_VISIBLE && g_turn.software_frame && g_gl.delivered &&
        g_gl.bitmap && UmScanoutDisarm())
        kprintf("[WM GL DIAG] full software delivered serial %llu; disarmed\n", ticket.serial);
#endif
}

static void finish_direct(VgpuDirectTicket ticket, VgpuScanoutRetirement result)
{
    if (g_turn.direct.serial != ticket.serial || g_turn.phase == UM_SCANOUT_FAILED) return;
    if (!writer_current() || sched_ticks() >= g_turn.upload_deadline ||
        (result != VGPU_SCANOUT_PENDING && result != VGPU_SCANOUT_RETIRED_OK &&
         result != VGPU_SCANOUT_RETIRED_ERROR)) {
        g_turn.phase = UM_SCANOUT_FAILED;
        return;
    }
    if (result == VGPU_SCANOUT_PENDING) return;
    if (g_turn.phase != UM_SCANOUT_DIRECT || result == VGPU_SCANOUT_RETIRED_ERROR) {
        g_turn.direct = (VgpuDirectTicket){0};
        if (g_turn.phase == UM_SCANOUT_DIRECT) begin_drain();
        return;
    }

    GdiRect d = g_turn.direct_damage;
    VgpuFlushBegin begin = VgpuFlushTry(&g_turn.screen, d.x, d.y, d.w, d.h, &g_turn.upload);
    if (begin == VGPU_FLUSH_DENIED) g_turn.phase = UM_SCANOUT_FAILED;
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
        VgpuFlushTicket upload = {0};
        VgpuDirectTicket direct = {0};
        UINT64 upload_delay = 1;
        if (g_turn.phase != UM_SCANOUT_FAILED) {
            upload = g_turn.upload.serial ? g_turn.upload : stage_upload();
            direct = g_turn.direct;
        }
#ifdef NOVA_WM_GL_RUNTIME
        else if (g_turn.late_upload_deadline) {
            if (sched_ticks() < g_turn.late_upload_deadline) {
                upload = g_turn.upload;
                upload_delay = SCANOUT_LATE_POLL_TICKS;
            } else {
                g_turn.late_upload_deadline = 0;
            }
        }
#endif
        bool waiting_to_stage = g_turn.phase == UM_SCANOUT_SOFTWARE && g_turn.damage.w;
        DesktopUnlockAlone();

        if (upload.serial) {
            VgpuFlushResult result = VgpuFlushPoll(&upload);
            DesktopLockAlone();
            finish_upload(upload, result);
            DesktopUnlockAlone();
            if (result == VGPU_FLUSH_PENDING) sched_sleep_until(&g_kick, sched_ticks() + upload_delay);
            continue;
        }

        if (direct.serial) {
            VgpuScanoutRetirement result = VgpuDirectPoll(&direct);
            DesktopLockAlone();
            finish_direct(direct, result);
            bool retry = g_turn.direct.serial && !g_turn.upload.serial && g_turn.phase != UM_SCANOUT_FAILED;
            DesktopUnlockAlone();
            if (retry) sched_sleep_until(&g_kick, sched_ticks() + 1);
            continue;
        }

        if (!serial) {
            sched_sleep_until(&g_kick, sched_ticks() + (waiting_to_stage ? 1 : 100));
            continue;
        }
        VgpuScanoutRetirement actual = VgpuScanoutPoll(&frontier);
        bool retry_paint = false;
        DesktopLockAlone();
        if (g_turn.phase == UM_SCANOUT_DRAINING && g_turn.serial == serial) {
            if (!writer_current() ||
                (actual == VGPU_SCANOUT_PENDING && sched_ticks() >= g_turn.deadline)) {
                g_turn.phase = UM_SCANOUT_FAILED;
            } else {
                g_turn.phase = um_scanout_retired(actual, g_turn.owner.id != 0);
                if (g_turn.closing && (g_turn.phase == UM_SCANOUT_SOFTWARE || g_turn.phase == UM_SCANOUT_BITMAP))
                    g_turn.phase = UM_SCANOUT_QUIESCENT;
                if (g_turn.phase == UM_SCANOUT_SOFTWARE) software_turn();
                if (g_turn.phase == UM_SCANOUT_BITMAP) {
                    UmScanoutPaint paint = UmGuiScanoutRepaint(g_turn.owner, serial);
                    if (paint == UM_SCANOUT_WINDOW_GONE) software_turn();
                    else if (paint == UM_SCANOUT_SURFACE_CHANGED) g_turn.phase = UM_SCANOUT_FAILED;
                    else if (paint == UM_SCANOUT_PAINT_BUSY) {
                        retry_paint = sched_ticks() < g_turn.deadline;
                        g_turn.phase = retry_paint ? UM_SCANOUT_DRAINING : UM_SCANOUT_FAILED;
                    }
                }
            }
        }
        DesktopUnlockAlone();
        if (actual == VGPU_SCANOUT_PENDING || retry_paint) sched_sleep_until(&g_kick, sched_ticks() + 1);
    }
}

static bool arm_turn(bool cpu_only, const VgpuScreen *expected, UINT64 expected_epoch)
{
    if (!desktop_owned() || UmScanoutArmed() || UmWmDisplayActive() ||
        kprintf_fb_enabled() || ConsentActive() || LogonActive() ||
        !GdiHasBackBuffer() || DisplayHeadCount() != 1)
        return false;
    VgpuScreen screen;
    VgpuScanoutCheckpoint frontier;
    if (!turn_screen(cpu_only, &screen) || !screen.ram.allocation ||
        !capture_turn(cpu_only, &screen, &frontier) || frontier.device != screen.ram.device)
        return false;
    if (cpu_only) {
        if (!expected || !um_scanout_same_output(screen.ram, expected->ram) ||
            frontier.epoch != expected_epoch) return false;
    } else if (!VgpuDirectReady(&screen) || !UmGuiScanoutPrepare()) {
        return false;
    }
    if (!g_worker && !(g_worker = sched_create_thread("scanout drain", scanout_worker, NULL, PRIO_DESKTOP)))
        return false;
    if (!VgpuRamPin(&screen)) return false;
    g_turn = (struct ScanoutTurn){
        .screen = screen, .frontier = frontier, .serial = g_turn.serial, .cpu_only = cpu_only,
    };
    begin_drain();
    if (g_turn.phase == UM_SCANOUT_FAILED) {
        VgpuRamUnpin(screen.ram);
        g_turn.phase = UM_SCANOUT_OFF;
        return false;
    }
    __atomic_store_n(&g_armed, true, __ATOMIC_RELEASE);
    return true;
}

bool UmScanoutArm(void)
{
    return arm_turn(false, NULL, 0);
}

#if defined(NOVA_WM_SCANOUT_DIAG) || defined(NOVA_WM_GL_PROBE)
static bool normal_session(UINT32 session)
{
    return desktop_owned() && session && session == um_session_rid() &&
        um_session_signed_in(session) && !ConsentActive() && !LogonActive() && !kprintf_fb_enabled();
}

static bool diagnostic_session(UINT32 session)
{
    return normal_session(session) && !UmWmDisplayActive();
}
#endif

#ifdef NOVA_WM_SCENE_TEST
bool UmScanoutGlSceneOutput(VgpuSceneOutput *output)
{
    if (!normal_session(g_gl.session) || SetupIsLive() || RecoverySafeMode()) return false;
    VgpuFlushTicket proof = g_gl.qualification;
    if (!proof.serial || g_gl.revoked || g_gl.suspended || !UmScanoutArmed() || g_turn.phase != UM_SCANOUT_SOFTWARE ||
        g_turn.protected || g_turn.closing || !writer_current() ||
        proof.epoch != g_turn.frontier.epoch || !um_scanout_same_output(proof.ram, g_turn.screen.ram) ||
        !VgpuDirectReady(&g_turn.screen))
        return false;
    *output = (VgpuSceneOutput){ .epoch = proof.epoch, .screen = g_turn.screen, .fenced = true };
    return true;
}

bool UmScanoutGlSceneCanStage(void)
{
    VgpuSceneOutput output;
    return UmScanoutGlSceneOutput(&output) && !g_gl.frame_job && !g_turn.damage.w &&
        !g_turn.upload.serial && g_gl.next_job != UINT64_MAX;
}

void UmScanoutGlSceneAccepted(void)
{
    VgpuSceneOutput output;
    if (UmScanoutGlSceneOutput(&output)) g_gl.scene_accepted = true;
}

bool UmScanoutGlSceneCanYield(void)
{
    return g_gl.scene_accepted && UmWmDisplayActive() && !WmNeedsRedraw() && UmScanoutGlSceneCanStage();
}

UINT64 UmScanoutGlSceneSeal(void)
{
    if (!desktop_owned() || !g_turn.full_damage || g_gl.frame_job) return 0;
    g_gl.frame_result = VGPU_FLUSH_PENDING;
    g_gl.frame_job = ++g_gl.next_job;
    return g_gl.frame_job;
}

/* The arbiter polls the device. The broker waits without DesktopLock or
 * FsLock while the job excludes the next raw framebuffer writer. */
void UmScanoutGlSceneWait(UINT64 job)
{
    UINT64 deadline = sched_ticks() + 2 * SCANOUT_DRAIN_TICKS;
    do {
        DesktopLockAlone();
        bool pending = g_gl.frame_job == job && g_gl.frame_result == VGPU_FLUSH_PENDING &&
            g_turn.phase == UM_SCANOUT_SOFTWARE;
        DesktopUnlockAlone();
        if (!pending) return;
        sched_sleep_tick();
    } while (sched_ticks() < deadline);
}

bool UmScanoutGlSceneFinish(UINT64 job)
{
    if (!desktop_owned() || g_gl.frame_job != job || !job) return false;
    VgpuSceneOutput output;
    bool visible = g_gl.frame_result == VGPU_FLUSH_VISIBLE && UmScanoutGlSceneOutput(&output);
    if (g_gl.frame_result == VGPU_FLUSH_PENDING && g_turn.phase == UM_SCANOUT_SOFTWARE && !g_gl.revoked)
        fail_upload_wait();
    g_gl.frame_job = 0;
    if (visible && !g_gl.reported) {
        g_gl.reported = true;
        kprintf("[WM GL SCENE] first exact scene upload verified epoch %llu binding %llu\n",
                output.epoch, output.screen.ram.binding);
    }
    return visible;
}

bool UmScanoutGlSceneRevoke(void)
{
    if (!g_gl.qualification.serial || g_gl.revoked) return false;
    g_gl.revoked = true;
    if (g_gl.frame_job && g_gl.frame_result == VGPU_FLUSH_PENDING && !g_turn.upload.serial) {
        g_gl.frame_result = VGPU_FLUSH_INVALIDATED;
        g_turn.damage = (GdiRect){0};
        g_turn.full_damage = false;
    }
    kprintf("[WM GL SCENE] revoked binding %llu\n", g_gl.qualification.ram.binding);
    return true;
}
#endif

#ifdef NOVA_WM_GL_PROBE
/* Exactly one device is permitted by DisplayGlWriterPrimary. Bind its
 * acknowledged capability and old write frontier to the captured output. */
static bool gl_identity(const VgpuScreen *expected, VgpuScanoutCheckpoint *frontier)
{
    VgpuScreen live;
    return DisplayGlWriterPrimary(&live) && um_scanout_same_output(live.ram, expected->ram) &&
#ifndef NOVA_WM_GL_BOOTSTRAP
        VgpuDirectReady(&live) &&
#endif
        VgpuScanoutCapture(frontier) && frontier->device == live.ram.device;
}

#ifdef NOVA_WM_GL_SCANOUT_DIAG
void UmScanoutGlDiagnosticLegacy(const VgpuScreen *screen)
{
    UINT32 session = um_session_rid();
    VgpuScanoutCheckpoint frontier;
    if (g_gl.probing || g_gl.complete || !diagnostic_session(session) ||
        !gl_identity(screen, &frontier) || !frontier.through)
        return;
    if (!g_gl.frontier.through)
        kprintf("[WM GL DIAG] legacy direct submitted epoch %llu frontier %llu\n", frontier.epoch, frontier.through);
    g_gl.session = session;
    g_gl.screen = *screen;
    g_gl.frontier = frontier;
}
#endif

#ifdef NOVA_WM_GL_BOOTSTRAP
static bool gl_bootstrap_context(const VgpuScanoutCheckpoint *frontier)
{
    DesktopLockAlone();
    VgpuScreen screen = g_gl.screen;
    VgpuScanoutCheckpoint live;
    bool prepare = !g_gl.cancelled && diagnostic_session(g_gl.session) &&
        gl_identity(&screen, &live) && live.epoch == frontier->epoch && !live.through &&
        UmGuiScanoutPrepare();
    g_gl.preparing = prepare;
    DesktopUnlockAlone();
    return prepare && VgpuGlPreparePresenter(&screen, frontier->epoch);
}
#endif

static void gl_probe(void *unused)
{
    (void)unused;
    bkl_release();
    DesktopLockAlone();
    VgpuScanoutCheckpoint frontier = g_gl.frontier;
#ifdef NOVA_WM_GL_RUNTIME
    bool resuming = g_gl.resuming;
#elif defined(NOVA_WM_GL_BOOTSTRAP)
    const bool resuming = false;
#endif
    DesktopUnlockAlone();

    /* The round trip may block, so run it outside DesktopLock. */
    bool capable = VgpuGlPresenterCaps(frontier.device);
    VgpuScanoutRetirement retired = VGPU_SCANOUT_UNVERIFIED;
    if (capable) {
        UINT64 deadline = sched_ticks() + SCANOUT_DRAIN_TICKS;
        do {
            retired = VgpuScanoutPoll(&frontier);
            if (retired == VGPU_SCANOUT_PENDING) sched_sleep_tick();
        } while (retired == VGPU_SCANOUT_PENDING && sched_ticks() < deadline);
    }

#ifdef NOVA_WM_GL_BOOTSTRAP
    bool prepared = retired == VGPU_SCANOUT_RETIRED_OK && (resuming || gl_bootstrap_context(&frontier));
#endif
    DesktopLockAlone();
    VgpuScanoutCheckpoint live;
    bool armed = retired == VGPU_SCANOUT_RETIRED_OK && !SetupIsLive() && !RecoverySafeMode() &&
        diagnostic_session(g_gl.session) &&
        gl_identity(&g_gl.screen, &live) && live.epoch == frontier.epoch &&
        live.through == frontier.through &&
#ifdef NOVA_WM_GL_BOOTSTRAP
        prepared && !g_gl.cancelled &&
#endif
        UmScanoutArm();
    g_gl.probing = false;
    g_gl.complete = true;
#ifdef NOVA_WM_GL_BOOTSTRAP
    g_gl.preparing = false;
    g_gl.bootstrap = armed;
#ifdef NOVA_WM_GL_RUNTIME
    g_gl.resuming = false;
    if (resuming) {
        if (armed) {
            g_gl.qualification = (VgpuFlushTicket){0};
            g_gl.revoked = g_gl.suspended = g_gl.reported = g_gl.scene_accepted = false;
            g_gl.ready = g_gl.submitted = g_gl.delivered = g_gl.bitmap = false;
            g_gl.direct_owner = (UmScanoutOwner){0};
            kprintf("[WM GL SCENE] resumed writer epoch %llu binding %llu retired frontier %llu\n",
                    frontier.epoch, g_gl.screen.ram.binding, frontier.through);
        } else {
            kprintf("[WM GL SCENE] same-binding resume refused, retirement %d\n", retired);
        }
    } else
#endif
    if (armed)
        kprintf("[WM GL SCENE] software-first armed VirGL2 epoch %llu; no legacy writes\n", frontier.epoch);
    else
        kprintf("[WM GL SCENE] software-first refused VirGL2 %d context %d retirement %d\n",
                capable, prepared, retired);
#else
    if (armed)
        kprintf("[WM GL DIAG] armed VirGL2 epoch %llu retired frontier %llu\n", frontier.epoch, frontier.through);
    else
        kprintf("[WM GL DIAG] refused arm VirGL2 %d retirement %d\n", capable, retired);
#endif
    DesktopUnlockAlone();
    bkl_acquire();
}

#ifdef NOVA_WM_GL_RUNTIME
static void gl_resume_check(UINT32 session)
{
    g_gl.resume_pending = false;
    VgpuScanoutCheckpoint live;
    if (session != g_gl.session || !GdiHasBackBuffer() ||
        !gl_identity(&g_gl.screen, &live) || live.epoch != g_gl.frontier.epoch ||
        live.through != g_gl.frontier.through || !VgpuDirectReady(&g_gl.screen) || !UmGuiScanoutPrepare())
        return;

    g_gl.cancelled = false;
    g_gl.resuming = true;
    g_gl.probing = sched_create_thread("scanout GL probe", gl_probe, NULL, PRIO_DESKTOP) != NULL;
    if (g_gl.probing) {
        g_gl.complete = false;
    } else {
        g_gl.resuming = false;
        g_gl.resume_pending = true;
    }
}
#endif

void UmScanoutGlPresenterCheck(UINT32 session)
{
    if (g_gl.probing || !diagnostic_session(session)) return;
#ifdef NOVA_WM_GL_RUNTIME
    if (g_gl.resume_pending) {
        gl_resume_check(session);
        return;
    }
#endif
    if (g_gl.complete) return;
    if (!Vgpu3dPresent()) {
#ifdef NOVA_WM_GL_SCANOUT_DIAG
        g_gl.complete = true;
        kprintf("[WM GL DIAG] refused arm; no 3D capability\n");
#endif
        return;
    }
    VgpuScanoutCheckpoint frontier;
#ifdef NOVA_WM_GL_BOOTSTRAP
    VgpuScreen screen;
    if (!GdiHasBackBuffer() || !DisplayGlWriterPrimary(&screen) ||
        !gl_identity(&screen, &frontier) || frontier.through) {
        g_gl.complete = true;
        kprintf("[WM GL SCENE] software-first refused output or nonempty frontier\n");
        return;
    }
    if (!UmGuiScanoutPrepare()) return;
    g_gl.session = session;
    g_gl.screen = screen;
#else
    if (!g_gl.frontier.through || session != g_gl.session ||
        !gl_identity(&g_gl.screen, &frontier) || frontier.epoch != g_gl.frontier.epoch ||
        frontier.through < g_gl.frontier.through || !UmGuiScanoutPrepare())
        return;
#endif
    g_gl.frontier = frontier;
    g_gl.probing = sched_create_thread("scanout GL probe", gl_probe, NULL, PRIO_DESKTOP) != NULL;
}
#endif

#ifdef NOVA_WM_SCANOUT_DIAG
void UmScanoutDiagnosticRequest(UINT32 session)
{
    if (!desktop_owned() || g_diagnostic.requested || g_diagnostic.complete ||
        !diagnostic_session(session)) return;
    VgpuScreen screen;
    VgpuScanoutCheckpoint frontier;
    if (!GdiHasBackBuffer() || !DisplayDiagnosticRamPrimary(&screen) ||
        !VgpuRamQueueCapture(&screen, &frontier)) return;
    g_diagnostic.requested = true;
    g_diagnostic.session = session;
    g_diagnostic.screen = screen;
    g_diagnostic.frontier = frontier;
    WmInvalidateBackground();
}

void UmScanoutDiagnosticBegin(void)
{
    if (desktop_owned() && g_diagnostic.requested && diagnostic_session(g_diagnostic.session))
        g_diagnostic.observing = true;
}

bool UmScanoutDiagnosticDamage(int x, int y, int w, int h)
{
    if (!desktop_owned() || !g_diagnostic.observing || x || y || w != g_diagnostic.screen.stride ||
        h != g_diagnostic.screen.lines) return false;
    VgpuScreen live;
    VgpuScanoutCheckpoint frontier;
    if (!DisplayDiagnosticRamPrimary(&live) || !um_scanout_same_output(g_diagnostic.screen.ram, live.ram) ||
        !VgpuRamQueueCapture(&live, &frontier) || frontier.epoch != g_diagnostic.frontier.epoch)
        return false;
    g_diagnostic.acknowledged = VgpuRamFlushBaseline(&live);
    return true;
}

void UmScanoutDiagnosticEnd(void)
{
    if (!desktop_owned() || !g_diagnostic.observing) return;
    g_diagnostic.observing = false;
    g_diagnostic.requested = false;
    g_diagnostic.complete = true;
    if (!g_diagnostic.acknowledged || !diagnostic_session(g_diagnostic.session) ||
        !arm_turn(true, &g_diagnostic.screen, g_diagnostic.frontier.epoch)) {
        kprintf("[WM SCANOUT DIAG] baseline or arm rejected\n");
        return;
    }
    kprintf("[WM SCANOUT DIAG] armed CPU only, device %d output %d epoch %llu allocation %llu binding %llu %dx%d\n",
            g_turn.screen.ram.device, g_turn.screen.ram.output, g_turn.frontier.epoch, g_turn.screen.ram.allocation,
            g_turn.screen.ram.binding, g_turn.screen.stride, g_turn.screen.lines);
}
#endif

static void release_turn(void)
{
    if (g_turn.owner.id) UmGuiScanoutClear(g_turn.owner);
    VgpuRamUnpin(g_turn.screen.ram);
    g_turn.phase = UM_SCANOUT_OFF;
    g_turn.protected = false;
#ifdef NOVA_WM_SCENE_TEST
    g_gl.frame_job = 0;
#endif
    __atomic_store_n(&g_bitmap_ticket, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_armed, false, __ATOMIC_RELEASE);
}

bool UmScanoutProtecting(void)
{
    return desktop_owned() && g_turn.protected;
}

/* A new binding is only safe if the driver proves which old queue and
 * allocation it retired and that the current frame backing was restored. */
static bool reset_retired(void)
{
    VgpuScreen current;
    return turn_screen(g_turn.cpu_only, &current) &&
        VgpuRamResetRetired(&g_turn.screen, &g_turn.frontier, &current);
}

bool UmScanoutQuiesce(UmScanoutTransition transition)
{
    if (!UmScanoutArmed()) {
#ifdef NOVA_WM_GL_BOOTSTRAP
        if (desktop_owned() && g_gl.probing && !g_gl.complete) {
            if (transition == UM_SCANOUT_TRANSITION_PROTECTED) g_gl.cancelled = true;
            else if (g_gl.preparing) return false;
        }
#endif
        return true;
    }
    if (!desktop_owned()) return false;
#ifdef NOVA_WM_GL_RUNTIME
    if (transition == UM_SCANOUT_TRANSITION_PROTECTED && !g_turn.protected)
        g_gl.protected_resume = g_gl.qualification.serial && !g_gl.revoked;
#endif
#ifdef NOVA_WM_SCENE_TEST
    if (g_gl.qualification.serial && !g_gl.revoked) {
        UmWmDisplayReset();
#ifdef NOVA_WM_GL_RUNTIME
        UmScanoutGlSceneRevoke();
#endif
    }
#endif
    if (transition == UM_SCANOUT_TRANSITION_PROTECTED) {
        g_turn.protected = true;
#ifdef NOVA_WM_SCANOUT_DIAG
        if (g_turn.cpu_only && !g_diagnostic.protected_requested) {
            g_diagnostic.protected_requested = true;
            kprintf("[WM SCANOUT DIAG] protected quiesce requested\n");
        }
#endif
    } else if (g_turn.protected) {
        return false;
    }
    VgpuScanoutCheckpoint frontier;
    bool current = capture_live(&frontier);
    bool quiet = current
        ? g_turn.phase == UM_SCANOUT_QUIESCENT || g_turn.phase == UM_SCANOUT_BITMAP ||
          (g_turn.phase == UM_SCANOUT_SOFTWARE && !g_turn.upload.serial)
        : reset_retired();
    if (quiet) {
#ifdef NOVA_WM_GL_RUNTIME
        /* Preserve only a quiet, still-current binding for the same account.
         * Its frontier must retire positively and remain unchanged on resume. */
        g_gl.resume_pending = g_gl.protected_resume && current && !g_turn.owner.id &&
            (g_turn.phase == UM_SCANOUT_SOFTWARE || g_turn.phase == UM_SCANOUT_QUIESCENT) && !g_gl.frame_job &&
            !g_turn.upload.serial && !g_turn.direct.serial && !g_turn.damage.w &&
            g_gl.session == um_session_rid() && frontier.epoch == g_gl.qualification.epoch &&
            um_scanout_same_output(g_turn.screen.ram, g_gl.screen.ram) && VgpuDirectReady(&g_gl.screen);
        if (g_gl.resume_pending) g_gl.frontier = frontier;
        g_gl.protected_resume = false;
#endif
#ifdef NOVA_WM_SCANOUT_DIAG
        if (g_turn.cpu_only && g_turn.protected) kprintf("[WM SCANOUT DIAG] protected quiesce complete\n");
#endif
        release_turn();
        WmInvalidateBackground();
        return true;
    }
    if (transition != UM_SCANOUT_TRANSITION_TRY && !g_turn.closing) {
        g_turn.closing = true;
        if (g_turn.phase == UM_SCANOUT_SOFTWARE || g_turn.phase == UM_SCANOUT_DIRECT)
            begin_drain();
    }
    return false;
}

bool UmScanoutDisarm(void)
{
    if (!desktop_owned()) return false;
    if (!UmScanoutArmed()) return true;
    if (g_turn.phase == UM_SCANOUT_DIRECT) begin_drain();
    if (g_turn.phase != UM_SCANOUT_SOFTWARE || !g_turn.software_frame ||
        g_turn.damage.w || g_turn.upload.serial || !writer_current()) return false;
    release_turn();
    return true;
}

bool UmScanoutBeforeCpu(void)
{
    if (!UmScanoutArmed()) return true;
    if (!desktop_owned()) return false;
#ifdef NOVA_WM_SCENE_TEST
    if (g_gl.frame_job) return false;
#endif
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
#ifdef NOVA_WM_GL_SOFTWARE_FIRST
    if (!g_gl.complete) return false;
#endif
#ifdef NOVA_WM_GL_RUNTIME
    if (um_scanout_same_output(g_gl.screen.ram, screen->ram) &&
        ((g_gl.probing && !g_gl.complete) || ConsentActive() || LogonActive()))
        return false;
    if (UmScanoutArmed() && (g_gl.revoked || g_gl.frame_job ||
        (UmWmDisplayActive() && g_turn.phase != UM_SCANOUT_DIRECT && !UmScanoutGlSceneCanYield())))
        return false;
#elif defined(NOVA_WM_GL_SCENE_DIAG)
    if (g_gl.revoked || (g_gl.qualification.serial &&
        g_turn.phase != UM_SCANOUT_DIRECT && !UmScanoutGlSceneCanYield())) return false;
#endif
    if (!UmScanoutArmed()) return true;
    if (g_turn.cpu_only || !desktop_owned() || !owner.id || !owner.surface ||
        !um_scanout_same_output(g_turn.screen.ram, screen->ram) || !writer_current())
        return false;
    if (g_turn.direct.serial || g_turn.upload.serial) return false;
    if (g_turn.phase == UM_SCANOUT_DIRECT) return um_scanout_same_owner(g_turn.owner, owner);
    return g_turn.phase == UM_SCANOUT_SOFTWARE && g_turn.software_frame && !g_turn.damage.w;
}

void UmScanoutDirectSubmitted(UmScanoutOwner owner, VgpuDirectTicket ticket, int x, int y, int w, int h)
{
    if (!UmScanoutArmed() || !desktop_owned()) return;
    if (g_turn.phase == UM_SCANOUT_SOFTWARE) {
        g_turn.phase = UM_SCANOUT_DIRECT;
        g_turn.owner = owner;
#ifdef NOVA_WM_SCENE_TEST
        if (g_gl.qualification.serial) {
            g_gl.suspended = true;
            g_gl.scene_accepted = g_gl.reported = false;
            g_gl.submitted = g_gl.delivered = g_gl.bitmap = false;
            g_gl.direct_owner = (UmScanoutOwner){0};
            kprintf("[WM GL SCENE] suspended binding %llu for direct owner %u\n",
                    g_gl.qualification.ram.binding, owner.id);
            UmWmDisplaySuspend();
        } else
#endif
        UmWmDisplayReset();
    }
    g_turn.direct = ticket;
    g_turn.direct_damage = (GdiRect){x, y, w, h};
    g_turn.upload_deadline = sched_ticks() + SCANOUT_DRAIN_TICKS;
#ifdef NOVA_WM_GL_PROBE
    if (!g_gl.submitted) {
        g_gl.submitted = true;
        kprintf("[WM GL DIAG] direct sealed serial %llu owner %u %dx%d at %d,%d\n",
                ticket.serial, owner.id, w, h, x, y);
    }
#endif
    wake_worker();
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

UINT64 UmScanoutBitmapTicket(void)
{
    return __atomic_load_n(&g_bitmap_ticket, __ATOMIC_ACQUIRE);
}

void UmScanoutBitmapQueued(UINT64 ticket)
{
    __atomic_store_n(&g_bitmap_ticket, ticket, __ATOMIC_RELEASE);
}

void UmScanoutBitmapPresented(UINT64 ticket, UmScanoutOwner owner, bool full)
{
    if (desktop_owned() && writer_current() &&
        um_scanout_fresh(g_turn.phase, UmScanoutBitmapTicket(), ticket, g_turn.owner, owner, full)) {
#ifdef NOVA_WM_GL_PROBE
        if (g_gl.delivered && !g_gl.bitmap && um_scanout_same_owner(g_gl.direct_owner, owner)) {
            g_gl.bitmap = true;
            kprintf("[WM GL DIAG] drained; fresh bitmap ticket %llu owner %u\n", ticket, owner.id);
        }
#endif
        software_turn();
    }
}
