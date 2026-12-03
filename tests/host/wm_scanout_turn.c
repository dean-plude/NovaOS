#include <assert.h>
#include <setjmp.h>
#include <string.h>

#undef __unused
#undef __used
#include "../../kernel/gdi/gdi.h"
#include "../../kernel/hal/display.h"
#include "../../kernel/ke/scheduler.h"
#include "../../kernel/ke/smp.h"
#include "../../kernel/um/um.h"
#include "../../kernel/um/um_scanout_turn.h"

static Thread thread;
static ThreadEntry worker;
static jmp_buf yielded;
static bool locked, console, protected_active, reset_proof, repaint_queue_full;
static UINT64 ticks, queue_epoch = 1;
static int pins, repaints, invalidates, revokes, clears;
static VgpuScanoutRetirement retirement;
static VgpuScreen screen = { .stride = 800, .lines = 600,
    .ram = { .allocation = 7, .binding = 11, .device = 0, .output = 0 } };
static VgpuFlushResult delivery;
static UINT64 upload_serial;
static VgpuScanoutRetirement direct_retirement;
static int direct_polls, direct_uploads;

#ifdef NOVA_WM_GL_PROBE
static ThreadEntry probe;
static bool gl_capable = true;
static UINT32 gl_session = 101;
#ifdef NOVA_WM_GL_BOOTSTRAP
static bool bootstrap, prepared_gl, reject_context, cancel_context;
static UINT64 bootstrap_frontier;

bool VgpuGlPreparePresenter(const VgpuScreen *out, UINT64 epoch)
{
    assert(!locked && epoch == queue_epoch && um_scanout_same_output(out->ram, screen.ram));
    DesktopLockAlone();
    assert(!UmScanoutQuiesce(UM_SCANOUT_TRANSITION_TRY));
    if (cancel_context) assert(UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED));
    DesktopUnlockAlone();
    return prepared_gl = !reject_context;
}
#endif
static bool scene_active, scene_dirty;
static int qualifications, visible_scenes, suspensions;

void kprintf(const char *fmt, ...)
{
    if (strstr(fmt, "qualified software upload")) qualifications++;
    if (strstr(fmt, "first exact scene upload")) visible_scenes++;
}

UINT32 um_session_rid(void) { return gl_session; }
bool um_session_signed_in(UINT32 session) { return session == um_session_rid(); }
bool SetupIsLive(void) { return false; }
bool RecoverySafeMode(void) { return false; }
bool Vgpu3dPresent(void) { return true; }
bool VgpuGlPresenterCaps(int device) { assert(!locked && !device); return gl_capable; }
bool DisplayGlWriterPrimary(VgpuScreen *out)
{
    assert(locked);
    *out = screen;
    return true;
}
void sched_sleep_tick(void) { assert(!locked); ticks++; }
void bkl_acquire(void) { assert(!locked); }
bool WmNeedsRedraw(void) { assert(locked); return scene_dirty; }
void UmWmDisplaySuspend(void)
{
    assert(locked && scene_active);
    scene_active = false;
    suspensions++;
}
#endif

#ifdef NOVA_WM_SCANOUT_DIAG
static bool eligible, signed_in, baseline_ack = true, direct_context = true;
static int baselines, arm_logs, seal_logs, delivery_logs, protected_logs;

void kprintf(const char *fmt, ...)
{
    if (strstr(fmt, "armed CPU only")) arm_logs++;
    if (strstr(fmt, "full 2D sealed")) seal_logs++;
    if (strstr(fmt, "full 2D delivered")) delivery_logs++;
    if (strstr(fmt, "protected quiesce")) protected_logs++;
}

UINT32 um_session_rid(void) { return 101; }
bool um_session_signed_in(UINT32 session) { return session == um_session_rid() && signed_in; }

bool DisplayDiagnosticRamPrimary(VgpuScreen *out)
{
    assert(locked);
    if (eligible) *out = screen;
    return eligible;
}

bool VgpuRamQueueCapture(const VgpuScreen *out, VgpuScanoutCheckpoint *checkpoint)
{
    assert(locked && um_scanout_same_output(screen.ram, out->ram));
    *checkpoint = (VgpuScanoutCheckpoint){ .device = 0, .epoch = queue_epoch };
    return true;
}

bool VgpuRamFlushBaseline(const VgpuScreen *out)
{
    assert(locked && um_scanout_same_output(screen.ram, out->ram));
    baselines++;
    return baseline_ack;
}
#endif

Thread *sched_current(void) { return &thread; }
Thread *DesktopLockOwner(void) { return locked ? &thread : NULL; }
void DesktopLockAlone(void) { assert(!locked); locked = true; }
void DesktopUnlockAlone(void) { assert(locked); locked = false; }
UINT64 sched_ticks(void) { return ticks; }
Thread *sched_create_thread(const char *name, ThreadEntry entry, void *arg, UINT8 priority)
{
    (void)name; (void)arg; (void)priority;
#ifdef NOVA_WM_GL_PROBE
    if (!strcmp(name, "scanout GL probe")) {
        assert(locked && !probe);
        probe = entry;
        return &thread;
    }
#endif
    assert(locked && !worker);
    worker = entry;
    return &thread;
}
void sched_unblock(Thread *t) { assert(locked && t == &thread); }
void sched_sleep_until(volatile UINT32 *flag, UINT64 deadline)
{
    (void)flag;
    assert(!locked && deadline > ticks);
    longjmp(yielded, 1);
}
void bkl_release(void) { assert(!locked); }

bool kprintf_fb_enabled(void) { return console; }
bool LogonActive(void) { return protected_active; }
bool ConsentActive(void) { return false; }

bool GdiHasBackBuffer(void) { return true; }
int DisplayHeadCount(void) { return 1; }
bool DisplayHeadScreen(int head, VgpuScreen *out)
{
    assert(locked && head == 0);
    *out = screen;
    return true;
}
bool VgpuRamPin(const VgpuScreen *out)
{
    assert(locked && um_scanout_same_output(screen.ram, out->ram));
    pins++;
    return true;
}
void VgpuRamUnpin(VgpuRamIdentity identity)
{
    assert(locked && pins == 1 && identity.allocation == screen.ram.allocation);
    pins--;
}
bool VgpuScanoutCapture(VgpuScanoutCheckpoint *checkpoint)
{
    assert(locked);
    *checkpoint = (VgpuScanoutCheckpoint){ .device = 0, .through = 20, .epoch = queue_epoch };
#ifdef NOVA_WM_GL_BOOTSTRAP
    if (bootstrap) checkpoint->through = bootstrap_frontier;
#endif
    return true;
}
bool VgpuRamResetRetired(const VgpuScreen *captured, const VgpuScanoutCheckpoint *frontier,
                         const VgpuScreen *current)
{
    assert(locked && captured->ram.allocation == current->ram.allocation);
    return reset_proof && frontier->epoch < queue_epoch &&
           captured->ram.binding < current->ram.binding;
}

VgpuScanoutRetirement VgpuScanoutPoll(const VgpuScanoutCheckpoint *checkpoint)
{
    assert(!locked && checkpoint->device == 0);
#ifdef NOVA_WM_SCANOUT_DIAG
    assert(checkpoint->through == (eligible ? 0 : 20));
#elif defined(NOVA_WM_GL_BOOTSTRAP)
    assert(checkpoint->through == (bootstrap ? bootstrap_frontier : 20));
#else
    assert(checkpoint->through == 20);
#endif
    return retirement;
}
VgpuFlushBegin VgpuFlushTry(const VgpuScreen *out, int x, int y, int w, int h, VgpuFlushTicket *ticket)
{
    assert(locked && um_scanout_same_output(screen.ram, out->ram));
    if (x || y) {
        assert(x == 30 && y == 40 && w == 50 && h == 60);
        assert(direct_retirement == VGPU_SCANOUT_RETIRED_OK && direct_polls);
        direct_uploads++;
    } else {
        assert(w == 800 && h == 600);
    }
    *ticket = (VgpuFlushTicket){ .ram = out->ram, .epoch = queue_epoch, .serial = ++upload_serial };
    return VGPU_FLUSH_STAGED;
}

VgpuFlushResult VgpuFlushPoll(const VgpuFlushTicket *ticket)
{
    assert(!locked && ticket->epoch == queue_epoch && ticket->serial == upload_serial);
    return delivery;
}

bool VgpuDirectReady(const VgpuScreen *out)
{
    assert(locked && um_scanout_same_output(screen.ram, out->ram));
#ifdef NOVA_WM_SCANOUT_DIAG
    return direct_context;
#elif defined(NOVA_WM_GL_BOOTSTRAP)
    return !bootstrap || prepared_gl;
#else
    return true;
#endif
}

VgpuScanoutRetirement VgpuDirectPoll(const VgpuDirectTicket *ticket)
{
    assert(!locked && ticket->epoch == queue_epoch && ticket->serial);
    direct_polls++;
    return direct_retirement;
}

bool UmWmDisplayActive(void)
{
#ifdef NOVA_WM_GL_PROBE
    return scene_active;
#else
    return false;
#endif
}
void UmWmDisplayReset(void)
{
    assert(locked);
    revokes++;
#ifdef NOVA_WM_GL_SCENE_DIAG
    UmScanoutGlSceneRevoke();
#endif
#ifdef NOVA_WM_GL_PROBE
    scene_active = false;
#endif
}
void WmInvalidateBackground(void) { assert(locked); invalidates++; }
bool UmGuiScanoutPrepare(void) { assert(locked); return true; }
void UmGuiScanoutClear(UmScanoutOwner owner) { assert(locked && (owner.id == 3 || owner.id == 6)); clears++; }
UmScanoutPaint UmGuiScanoutRepaint(UmScanoutOwner owner, UINT64 ticket)
{
    assert(locked && (owner.id == 3 || owner.id == 6) && ticket && !UmScanoutBitmapTicket());
    if (repaint_queue_full) return UM_SCANOUT_PAINT_BUSY;
    repaints++;
    UmScanoutBitmapQueued(ticket);
    return UM_SCANOUT_PAINT_QUEUED;
}

static void step(VgpuScanoutRetirement status)
{
    assert(locked);
    retirement = status;
    DesktopUnlockAlone();
    if (!setjmp(yielded)) worker(NULL);
    DesktopLockAlone();
}

static void publish_full_frame(UmScanoutOwner owner)
{
    /* Software and cursor stores can finish before the worker seals the upload. */
    UmScanoutCpuDamage(0, 0, 0, 800, 600);
    assert(UmScanoutBeforeCpu() && !UmScanoutBeforeDirect(&screen, owner));
    UmScanoutCpuDamage(0, 40, 70, 10, 20);
    delivery = VGPU_FLUSH_PENDING;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(!UmScanoutBeforeCursor() && !UmScanoutBeforeDirect(&screen, owner));
    delivery = VGPU_FLUSH_VISIBLE;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(UmScanoutBeforeCpu());
}

#ifdef NOVA_WM_SCANOUT_DIAG
static void diagnostic(UmScanoutOwner owner)
{
    assert(locked && !UmScanoutArmed());
    eligible = true;
    direct_context = false;
    UmScanoutDiagnosticRequest(101);
    UmScanoutDiagnosticBegin();
    assert(!UmScanoutDiagnosticDamage(0, 0, 800, 600)); /* unsigned session */
    UmScanoutDiagnosticEnd();
    signed_in = true;
    UmScanoutDiagnosticRequest(101);
    UmScanoutDiagnosticBegin();
    assert(!UmScanoutDiagnosticDamage(0, 0, 100, 100)); /* partial damage */
    assert(UmScanoutDiagnosticDamage(0, 0, 800, 600));
    assert(baselines == 1 && !UmScanoutArmed());       /* remaining cursor work */
    UmScanoutDiagnosticEnd();
    assert(UmScanoutArmed() && pins == 1 && arm_logs == 1);
    step(VGPU_SCANOUT_RETIRED_OK);
    publish_full_frame(owner);
    assert(seal_logs == 1 && delivery_logs == 1);
    assert(!UmScanoutBeforeDirect(&screen, owner));   /* even after full delivery */
    assert(UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED));
    assert(protected_logs == 2 && pins == 0);
    UmScanoutDiagnosticRequest(101);
    UmScanoutDiagnosticBegin();
    assert(!UmScanoutDiagnosticDamage(0, 0, 800, 600)); /* one shot */
}
#endif

#ifdef NOVA_WM_GL_PROBE
#ifdef NOVA_WM_GL_BOOTSTRAP
#ifdef NOVA_WM_GL_RUNTIME
static void protected_resume(const char *scenario, UmScanoutOwner owner)
{
    VgpuSceneOutput output;
    bootstrap_frontier = 7;                /* historical writes, now fully retired */
    if (!strcmp(scenario, "resume-owned")) {
        VgpuDirectTicket ticket = {.epoch = queue_epoch, .serial = 12, .ram = screen.ram};
        UmScanoutDirectSubmitted(owner, ticket, 30, 40, 50, 60);
        direct_retirement = VGPU_SCANOUT_RETIRED_OK;
        step(VGPU_SCANOUT_RETIRED_OK);
        assert(!UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED) && pins);
        step(VGPU_SCANOUT_RETIRED_OK);
        assert(UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED) && !pins);
        UmScanoutGlPresenterCheck(101);
        assert(!probe && !UmScanoutArmed() && !UmScanoutGlSceneOutput(&output));
        return;
    }
    assert(UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED) && !pins);
    assert(!UmScanoutGlSceneOutput(&output));
    protected_active = true;
    UmScanoutGlPresenterCheck(101);
    assert(!probe && !UmScanoutBeforeDirect(&screen, owner));
    protected_active = false;
    bool changed = !strcmp(scenario, "resume-legacy-write"), rebound = !strcmp(scenario, "resume-rebound");
    bool other_account = !strcmp(scenario, "resume-other-account");
    if (changed) bootstrap_frontier++;
    if (rebound) screen.ram.binding++;
    if (other_account) gl_session++;
    UmScanoutGlPresenterCheck(gl_session);
    if (changed || rebound || other_account) {
        assert(!probe && !UmScanoutArmed() && UmScanoutBeforeDirect(&screen, owner));
        return;
    }

    assert(probe && !UmScanoutArmed() && !UmScanoutBeforeDirect(&screen, owner));
    ThreadEntry run = probe;
    probe = NULL;
    DesktopUnlockAlone();
    bool rejected = !strcmp(scenario, "resume-unverified");
    retirement = rejected ? VGPU_SCANOUT_UNVERIFIED : VGPU_SCANOUT_RETIRED_OK;
    run(NULL);
    DesktopLockAlone();
    if (rejected) {
        assert(!UmScanoutArmed() && !UmScanoutGlSceneOutput(&output) && !pins);
        assert(UmScanoutBeforeDirect(&screen, owner));
        return;
    }
    assert(UmScanoutArmed() && pins == 1 && !UmScanoutGlSceneOutput(&output));
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(!UmScanoutGlSceneOutput(&output));
    UmScanoutCpuDamage(0, 0, 0, 800, 600);
    delivery = VGPU_FLUSH_PENDING;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(!UmScanoutGlSceneOutput(&output));
    delivery = VGPU_FLUSH_VISIBLE;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(qualifications == 2 && UmScanoutGlSceneOutput(&output) && output.fenced);
    assert(output.epoch == queue_epoch && um_scanout_same_output(output.screen.ram, screen.ram));
    UmScanoutCpuDamage(0, 0, 0, 800, 600);
    UINT64 job = UmScanoutGlSceneSeal();
    assert(job);
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(UmScanoutGlSceneFinish(job) && visible_scenes == 2);
}
#endif

static int software_first(const char *scenario)
{
    bootstrap = true;
    bool bad_caps = !strcmp(scenario, "no-cap");
    reject_context = !strcmp(scenario, "bad-context");
    cancel_context = !strcmp(scenario, "protected-context");
    gl_capable = !bad_caps;
    UmScanoutOwner owner = {.id = 3, .pid = 4, .surface = 5};
    VgpuSceneOutput output;
    DesktopLockAlone();
#ifdef NOVA_WM_GL_RUNTIME
    assert(UmScanoutBeforeDirect(&screen, owner));
#else
    assert(!UmScanoutBeforeDirect(&screen, owner));
#endif
    UmScanoutGlPresenterCheck(101);
    assert(probe && !prepared_gl && !UmScanoutArmed());
    assert(!UmScanoutBeforeDirect(&screen, owner));
#ifdef NOVA_WM_GL_RUNTIME
    VgpuScreen unrelated = screen;
    unrelated.ram.binding++;
    assert(UmScanoutBeforeDirect(&unrelated, owner));
#endif
    ThreadEntry run = probe;
    probe = NULL;
    DesktopUnlockAlone();
    retirement = VGPU_SCANOUT_RETIRED_OK;
    run(NULL);
    DesktopLockAlone();
    if (bad_caps || reject_context || cancel_context) {
        assert(!UmScanoutArmed() && !pins && !UmScanoutGlSceneOutput(&output));
        assert(UmScanoutBeforeDirect(&screen, owner));
        DesktopUnlockAlone();
        return 0;
    }
    assert(prepared_gl && UmScanoutArmed() && pins == 1);
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(!UmScanoutGlSceneOutput(&output) && !UmScanoutBeforeDirect(&screen, owner));
    UmScanoutCpuDamage(0, 0, 0, 800, 600);
    delivery = VGPU_FLUSH_PENDING;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(!UmScanoutGlSceneOutput(&output) && !UmScanoutBeforeDirect(&screen, owner));
    delivery = VGPU_FLUSH_VISIBLE;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(qualifications == 1 && direct_uploads == 0 && !repaints);
    assert(UmScanoutGlSceneOutput(&output) && output.fenced);
#ifdef NOVA_WM_GL_RUNTIME
    assert(UmScanoutBeforeDirect(&screen, owner));
    scene_active = true;
    UmWmDisplayReset();
    assert(!UmWmDisplayActive() && UmScanoutGlSceneOutput(&output));
#else
    assert(!UmScanoutBeforeDirect(&screen, owner));
#endif

    UmScanoutCpuDamage(0, 0, 0, 800, 600);
    UINT64 scene_job = UmScanoutGlSceneSeal();
#ifdef NOVA_WM_GL_RUNTIME
    if (!strncmp(scenario, "late-upload", 11)) {
        delivery = VGPU_FLUSH_PENDING;
        step(VGPU_SCANOUT_RETIRED_OK);
        ticks += 101;
        step(VGPU_SCANOUT_RETIRED_OK);
        assert(!UmScanoutGlSceneFinish(scene_job) && !visible_scenes);
        assert(!UmScanoutBeforeCpu() && !UmScanoutBeforeDirect(&screen, owner));

        bool unverified = !strcmp(scenario, "late-upload-unverified");
        bool expired = !strcmp(scenario, "late-upload-expired");
        if (expired) ticks += 201;
        delivery = unverified ? VGPU_FLUSH_UNVERIFIED : VGPU_FLUSH_VISIBLE;
        step(VGPU_SCANOUT_RETIRED_OK);
        assert(!UmScanoutGlSceneOutput(&output) && !visible_scenes);
        assert(!UmScanoutBeforeDirect(&screen, owner) && pins);
        if (unverified || expired) {
            assert(!UmScanoutBeforeCpu());
        } else {
            assert(UmScanoutBeforeCpu());
            publish_full_frame(owner);
            assert(!UmScanoutArmed() && !pins && UmScanoutBeforeDirect(&screen, owner));
        }
        DesktopUnlockAlone();
        return 0;
    }
    if (!strcmp(scenario, "native-recovery")) {
        delivery = VGPU_FLUSH_RETIRED_ERROR;
        step(VGPU_SCANOUT_RETIRED_OK);
        assert(!UmScanoutGlSceneFinish(scene_job) && !visible_scenes);
        assert(UmScanoutGlSceneRevoke() && !UmScanoutGlSceneOutput(&output));
        assert(UmScanoutArmed() && !UmScanoutBeforeDirect(&screen, owner));
        publish_full_frame(owner);
        assert(!UmScanoutArmed() && !pins && UmScanoutBeforeDirect(&screen, owner));
        assert(!UmScanoutGlSceneOutput(&output));
        DesktopUnlockAlone();
        return 0;
    }
#endif
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(UmScanoutGlSceneFinish(scene_job));
    scene_active = true;
    UmScanoutGlSceneAccepted();
    assert(UmScanoutBeforeDirect(&screen, owner));
#ifdef NOVA_WM_GL_RUNTIME
    if (!strncmp(scenario, "resume", 6)) {
        protected_resume(scenario, owner);
        DesktopUnlockAlone();
        return 0;
    }
#endif
    VgpuDirectTicket direct = {.epoch = queue_epoch, .serial = 12, .ram = screen.ram};
    UmScanoutDirectSubmitted(owner, direct, 30, 40, 50, 60);
    direct_retirement = VGPU_SCANOUT_RETIRED_OK;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(direct_uploads == 1 && !UmScanoutGlSceneOutput(&output));
    UmScanoutStopDirect(owner);
    step(VGPU_SCANOUT_RETIRED_OK);
    UINT64 bitmap = UmScanoutBitmapTicket();
    assert(bitmap && repaints == 1);
    UmScanoutBitmapPresented(bitmap, owner, false);
    assert(!UmScanoutBeforeCpu() && !UmScanoutGlSceneOutput(&output));
    UmScanoutBitmapPresented(bitmap, owner, true);
    assert(UmScanoutBeforeCpu() && !UmScanoutGlSceneOutput(&output));
    publish_full_frame(owner);
    assert(qualifications == 2 && UmScanoutGlSceneOutput(&output));
    assert(UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED));
    assert(!UmScanoutGlSceneOutput(&output) && !pins);
#ifdef NOVA_WM_GL_RUNTIME
    protected_active = true;
    assert(!UmScanoutBeforeDirect(&screen, owner));
    protected_active = false;
    assert(UmScanoutBeforeDirect(&screen, owner));
#else
    assert(!UmScanoutBeforeDirect(&screen, owner));
#endif
    DesktopUnlockAlone();
    return 0;
}
#else
static int combined_scene(const char *scenario)
{
    bool reject_cap = !strcmp(scenario, "no-cap");
    bool reject_frontier = !strcmp(scenario, "failed-frontier");
    gl_capable = !reject_cap;
    UmScanoutOwner owner = {.id = 3, .pid = 4, .surface = 5};
    VgpuSceneOutput output;
    DesktopLockAlone();
    assert(!UmScanoutGlSceneOutput(&output));
    UmScanoutGlPresenterCheck(101);
    assert(!probe);                                  /* no warmup submission */
    UmScanoutGlDiagnosticLegacy(&screen);
    UmScanoutGlPresenterCheck(101);
    assert(probe && !UmScanoutArmed() && !UmScanoutGlSceneOutput(&output));
    DesktopUnlockAlone();
    retirement = reject_frontier ? VGPU_SCANOUT_RETIRED_ERROR : VGPU_SCANOUT_RETIRED_OK;
    probe(NULL);
    DesktopLockAlone();
    if (reject_cap || reject_frontier) {
        assert(!UmScanoutArmed() && !pins && !UmScanoutGlSceneOutput(&output));
        DesktopUnlockAlone();
        return 0;
    }

    assert(UmScanoutArmed() && pins == 1);
    step(VGPU_SCANOUT_RETIRED_OK);
    publish_full_frame(owner);
    assert(!UmScanoutGlSceneOutput(&output));
    VgpuDirectTicket direct = {.epoch = queue_epoch, .serial = 12, .ram = screen.ram};
    assert(UmScanoutBeforeDirect(&screen, owner));
    UmScanoutDirectSubmitted(owner, direct, 30, 40, 50, 60);
    direct_retirement = VGPU_SCANOUT_RETIRED_OK;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(direct_uploads == 1 && !UmScanoutGlSceneOutput(&output));
    UmScanoutStopDirect(owner);
    step(VGPU_SCANOUT_RETIRED_OK);
    UINT64 bitmap = UmScanoutBitmapTicket();
    assert(bitmap && !UmScanoutGlSceneOutput(&output));
    UmScanoutBitmapPresented(bitmap - 1, owner, true);
    assert(!UmScanoutBeforeCpu());
    UmScanoutBitmapPresented(bitmap, owner, true);
    assert(UmScanoutBeforeCpu() && !UmScanoutGlSceneOutput(&output));
    publish_full_frame(owner);
    assert(qualifications == 1 && UmScanoutGlSceneOutput(&output) && output.epoch == queue_epoch);
    assert(um_scanout_same_output(output.screen.ram, screen.ram));
    assert(!UmScanoutBeforeDirect(&screen, owner));
    screen.ram.binding++;
    assert(!UmScanoutGlSceneOutput(&output));
    screen.ram.binding--;
    queue_epoch++;
    assert(!UmScanoutGlSceneOutput(&output));
    queue_epoch--;

    assert(UmScanoutGlSceneCanStage());
    UmScanoutCpuDamage(0, 0, 0, 800, 600);
    UINT64 job = UmScanoutGlSceneSeal();
    assert(job && !UmScanoutBeforeCpu() && !UmScanoutGlSceneCanStage());
    delivery = VGPU_FLUSH_PENDING;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(visible_scenes == 0 && !UmScanoutBeforeCpu());
    if (!strcmp(scenario, "upload-error")) {
        delivery = VGPU_FLUSH_RETIRED_ERROR;
        step(VGPU_SCANOUT_RETIRED_OK);
        assert(!UmScanoutGlSceneFinish(job) && visible_scenes == 0);
        DesktopUnlockAlone();
        return 0;
    }
    delivery = VGPU_FLUSH_VISIBLE;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(!UmScanoutGlSceneFinish(job + 1) && !UmScanoutBeforeCpu());
    assert(UmScanoutGlSceneFinish(job) && visible_scenes == 1 && UmScanoutBeforeCpu());

    if (!strcmp(scenario, "bidirectional") || !strcmp(scenario, "second-protected")) {
        UmScanoutOwner next = {.id = 6, .pid = 7, .surface = 8};
        scene_active = true;
        assert(!UmScanoutBeforeDirect(&screen, next));   /* Completion alone is insufficient. */
        UmScanoutGlSceneAccepted();
        scene_dirty = true;
        assert(!UmScanoutBeforeDirect(&screen, next));
        scene_dirty = false;
        assert(UmScanoutBeforeDirect(&screen, next) && UmScanoutGlSceneOutput(&output));
        direct.serial++;
        UmScanoutDirectSubmitted(next, direct, 30, 40, 50, 60);
        assert(suspensions == 1 && !scene_active && !UmScanoutGlSceneOutput(&output));
        if (!strcmp(scenario, "second-protected")) {
            assert(!UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED));
            step(VGPU_SCANOUT_RETIRED_OK);
            assert(UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED));
            assert(qualifications == 1 && visible_scenes == 1 && direct_uploads == 1 && !pins);
            assert(!UmScanoutGlSceneOutput(&output) && !UmScanoutBeforeDirect(&screen, next));
            DesktopUnlockAlone();
            return 0;
        }
        step(VGPU_SCANOUT_RETIRED_OK);
        assert(direct_uploads == 2 && !UmScanoutGlSceneOutput(&output));
        UmScanoutStopDirect(next);
        step(VGPU_SCANOUT_RETIRED_OK);
        UINT64 fresh = UmScanoutBitmapTicket();
        assert(fresh && fresh != bitmap && !UmScanoutBeforeCpu());
        UmScanoutBitmapPresented(fresh, owner, true);
        UmScanoutBitmapPresented(bitmap, next, true);
        assert(!UmScanoutBeforeCpu());
        UmScanoutBitmapPresented(fresh, next, true);
        assert(UmScanoutBeforeCpu() && !UmScanoutGlSceneOutput(&output) &&
               !UmScanoutBeforeDirect(&screen, next));
        publish_full_frame(next);
        assert(qualifications == 2 && UmScanoutGlSceneOutput(&output) && output.epoch == queue_epoch);
        assert(!UmScanoutBeforeDirect(&screen, next));
        UmScanoutCpuDamage(0, 0, 0, 800, 600);
        job = UmScanoutGlSceneSeal();
        step(VGPU_SCANOUT_RETIRED_OK);
        assert(UmScanoutGlSceneFinish(job) && visible_scenes == 2);
        scene_active = true;
        UmScanoutGlSceneAccepted();
        assert(UmScanoutGlSceneCanYield());
        assert(UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED));
        assert(!scene_active && !pins && !UmScanoutBeforeDirect(&screen, next));
        DesktopUnlockAlone();
        return 0;
    }

    assert(UmScanoutGlSceneCanStage());
    UmScanoutCpuDamage(0, 0, 0, 800, 600);
    job = UmScanoutGlSceneSeal();
    if (!strcmp(scenario, "queued")) {
        delivery = VGPU_FLUSH_PENDING;
        step(VGPU_SCANOUT_RETIRED_OK);
        assert(!UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED));
        assert(!UmScanoutGlSceneFinish(job));
        delivery = VGPU_FLUSH_VISIBLE;
        step(VGPU_SCANOUT_RETIRED_OK);
    }
    assert(UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED));
    assert(!pins && !UmScanoutGlSceneOutput(&output) && !UmScanoutGlSceneFinish(job));
    assert(!UmScanoutBeforeDirect(&screen, owner));
    DesktopUnlockAlone();
    return 0;
}
#endif
#endif

int main(int argc, char **argv)
{
#ifdef NOVA_WM_GL_RUNTIME
    if (argc == 2) return software_first(argv[1]);
#elif defined(NOVA_WM_GL_SOFTWARE_FIRST)
    return software_first(argc == 2 ? argv[1] : "");
#elif defined(NOVA_WM_GL_SCENE_DIAG)
    return combined_scene(argc == 2 ? argv[1] : "");
#endif
#ifdef NOVA_WM_SCANOUT_DIAG
    if (argc == 2 && !strcmp(argv[1], "reject")) {
        DesktopLockAlone();
        eligible = signed_in = true;
        baseline_ack = false;
        UmScanoutDiagnosticRequest(101);
        UmScanoutDiagnosticBegin();
        assert(UmScanoutDiagnosticDamage(0, 0, 800, 600));
        UmScanoutDiagnosticEnd();
        assert(!UmScanoutArmed() && !pins && !arm_logs && baselines == 1);
        DesktopUnlockAlone();
        return 0;
    }
#else
    (void)argc; (void)argv;
#endif
    UmScanoutOwner owner = { .id = 3, .pid = 4, .surface = 5 };
    UmScanoutOwner replaced_surface = { .id = 3, .pid = 4, .surface = 6 };
    assert(um_scanout_retired(VGPU_SCANOUT_UNVERIFIED, true) == UM_SCANOUT_FAILED);
    assert(um_scanout_retired(VGPU_SCANOUT_INVALIDATED, false) == UM_SCANOUT_FAILED);
    assert(UmScanoutBeforeCpu() && UmScanoutBeforeDirect(&screen, owner));
    DesktopLockAlone();
    assert(UmScanoutArm() && pins == 1);
    assert(!UmScanoutBeforeCpu() && !UmScanoutBeforeDirect(&screen, owner));
    step(VGPU_SCANOUT_PENDING);
    assert(!UmScanoutBeforeCpu() && !repaints);
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(UmScanoutBeforeCpu() && invalidates == 1);
    assert(!UmScanoutBeforeDirect(&screen, owner));   /* no verified software frame yet */
    publish_full_frame(owner);
    assert(UmScanoutBeforeDirect(&screen, owner) && revokes == 0);
    VgpuDirectTicket direct = { .epoch = queue_epoch, .serial = 12, .ram = screen.ram };
    UmScanoutDirectSubmitted(owner, direct, 30, 40, 50, 60);
    assert(revokes == 1 && !UmScanoutBeforeDirect(&screen, owner));
    assert(!UmScanoutBeforeDirect(&screen, replaced_surface));
    direct_retirement = VGPU_SCANOUT_PENDING;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(direct_polls == 1 && direct_uploads == 0);
    direct_retirement = VGPU_SCANOUT_RETIRED_OK;
    delivery = VGPU_FLUSH_PENDING;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(direct_polls == 2 && direct_uploads == 1 && !UmScanoutBeforeDirect(&screen, owner));
    delivery = VGPU_FLUSH_VISIBLE;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(UmScanoutBeforeDirect(&screen, owner));
    VgpuScreen stale = screen;
    stale.ram.binding--;
    assert(!UmScanoutBeforeDirect(&stale, owner));

    assert(!UmScanoutBeforeCpu());
    assert(!UmScanoutBeforeDirect(&screen, owner));
    repaint_queue_full = true;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(!UmScanoutBitmapTicket() && repaints == 0 && !UmScanoutBeforeCpu());
    repaint_queue_full = false;
    step(VGPU_SCANOUT_RETIRED_ERROR);                /* DMA is quiet, bitmap still stale */
    UINT64 ticket = UmScanoutBitmapTicket();
    assert(ticket && repaints == 1 && !UmScanoutBeforeCpu());
    UmScanoutBitmapPresented(ticket, owner, false);
    UmScanoutBitmapPresented(ticket - 1, owner, true);
    UmScanoutBitmapPresented(ticket, replaced_surface, true);
    assert(!UmScanoutBeforeCpu());
    UmScanoutBitmapPresented(ticket, owner, true);
    assert(UmScanoutBeforeCpu() && !UmScanoutBitmapTicket() && invalidates == 3);
    publish_full_frame(owner);
    assert(UmScanoutBeforeDirect(&screen, owner));
    direct.serial++;
    UmScanoutDirectSubmitted(owner, direct, 30, 40, 50, 60);
    UmScanoutOwnerGone(owner);
    direct_retirement = VGPU_SCANOUT_PENDING;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(!UmScanoutBeforeCpu());
    direct_retirement = VGPU_SCANOUT_RETIRED_OK;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(direct_uploads == 1);  /* the stopped frame was drained without upload */

    assert(UmScanoutBeforeCpu() && repaints == 1);
    publish_full_frame(owner);
    assert(UmScanoutDisarm() && pins == 0);

    console = true;
    assert(!UmScanoutArm() && pins == 0);
    console = false;
    protected_active = true;
    assert(!UmScanoutArm() && pins == 0);
    protected_active = false;

    assert(UmScanoutArm() && pins == 1);
    step(VGPU_SCANOUT_RETIRED_OK);
    publish_full_frame(owner);
    direct.serial++;
    UmScanoutDirectSubmitted(owner, direct, 30, 40, 50, 60);
    assert(!UmScanoutQuiesce(UM_SCANOUT_TRANSITION_TRY));   /* synchronous caller may cancel */
    assert(!UmScanoutProtecting());
    assert(!UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED));
    assert(UmScanoutProtecting() && !UmScanoutBeforeCpu());
    direct_retirement = VGPU_SCANOUT_PENDING;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(!UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED) && pins == 1);
    direct_retirement = VGPU_SCANOUT_RETIRED_OK;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(repaints == 1 && direct_uploads == 1);
    assert(!UmScanoutBeforeCpu() && !UmScanoutBeforeDirect(&screen, owner));
    assert(!UmScanoutQuiesce(UM_SCANOUT_TRANSITION_DEFER)); /* hotplug cannot steal protected handoff */
    assert(UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED));
    assert(!UmScanoutProtecting() && !UmScanoutArmed() && pins == 0 && clears == 1);

    assert(UmScanoutArm() && pins == 1);
    step(VGPU_SCANOUT_RETIRED_OK);
    UmScanoutCpuDamage(0, 0, 0, 800, 600);
    delivery = VGPU_FLUSH_PENDING;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(!UmScanoutQuiesce(UM_SCANOUT_TRANSITION_DEFER));
    assert(!UmScanoutBeforeCpu() && !UmScanoutProtecting());
    delivery = VGPU_FLUSH_VISIBLE;
    step(VGPU_SCANOUT_RETIRED_OK);
    assert(UmScanoutQuiesce(UM_SCANOUT_TRANSITION_DEFER) && pins == 0);

    assert(UmScanoutArm() && pins == 1);
    queue_epoch++;
    step(VGPU_SCANOUT_RETIRED_OK);                   /* stale retirement cannot reopen CPU */
    assert(!UmScanoutBeforeCpu() && !UmScanoutBeforeDirect(&screen, owner));
    assert(!UmScanoutDisarm() && pins == 1);
    assert(!UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED) && pins == 1 && UmScanoutProtecting());
    reset_proof = true;
    assert(!UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED)); /* unchanged binding */
    screen.ram.binding++;
    assert(!UmScanoutQuiesce(UM_SCANOUT_TRANSITION_TRY));      /* protected request retains handoff */
    assert(UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED) && pins == 0);
    assert(!UmScanoutProtecting() && !UmScanoutArmed());
#ifdef NOVA_WM_SCANOUT_DIAG
    diagnostic(owner);
#endif
    DesktopUnlockAlone();
    return 0;
}
