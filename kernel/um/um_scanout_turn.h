/* Writer turns for one RAM-backed scanout. Hooks are dormant until armed. */
#pragma once
#include "../drivers/virtio_gpu.h"

typedef struct {
    UINT32 id, pid;
    UINT64 surface;
} UmScanoutOwner;

typedef enum {
    UM_SCANOUT_OFF,
    UM_SCANOUT_SOFTWARE,
    UM_SCANOUT_DIRECT,
    UM_SCANOUT_DRAINING,
    UM_SCANOUT_BITMAP,
    UM_SCANOUT_QUIESCENT,
    UM_SCANOUT_FAILED,
} UmScanoutPhase;

typedef enum {
    UM_SCANOUT_PAINT_QUEUED,
    UM_SCANOUT_PAINT_BUSY,
    UM_SCANOUT_WINDOW_GONE,
    UM_SCANOUT_SURFACE_CHANGED,
} UmScanoutPaint;

typedef enum {
    UM_SCANOUT_TRANSITION_TRY,        /* a synchronous caller may report busy */
    UM_SCANOUT_TRANSITION_DEFER,      /* caller retains the request for retry */
    UM_SCANOUT_TRANSITION_PROTECTED,  /* defer and stop ordinary input */
} UmScanoutTransition;

static inline bool um_scanout_same_owner(UmScanoutOwner a, UmScanoutOwner b)
{
    return a.id == b.id && a.pid == b.pid && a.surface == b.surface;
}

static inline bool um_scanout_same_output(VgpuRamIdentity a, VgpuRamIdentity b)
{
    return a.allocation && a.allocation == b.allocation && a.binding == b.binding &&
           a.device == b.device && a.output == b.output;
}

static inline UmScanoutPhase um_scanout_retired(VgpuScanoutRetirement result, bool owner)
{
    if (result == VGPU_SCANOUT_PENDING) return UM_SCANOUT_DRAINING;
    if (result == VGPU_SCANOUT_RETIRED_OK || result == VGPU_SCANOUT_RETIRED_ERROR)
        return owner ? UM_SCANOUT_BITMAP : UM_SCANOUT_SOFTWARE;
    return UM_SCANOUT_FAILED;
}

static inline bool um_scanout_fresh(UmScanoutPhase phase, UINT64 expected, UINT64 offered,
                                    UmScanoutOwner owner, UmScanoutOwner sender, bool full)
{
    return phase == UM_SCANOUT_BITMAP && expected && expected == offered &&
           full && um_scanout_same_owner(owner, sender);
}

#if defined(NOVA_WM_SCENE_TEST) || defined(NOVA_WM_SCANOUT_DIAG) || defined(NOVA_WM_GL_SCANOUT_DIAG)
/* The experimental arbiter remains unarmed until output lifecycle and
 * asynchronous flush are wired. All state changes require DesktopLock. */
bool UmScanoutArm(void);
bool UmScanoutDisarm(void);
bool UmScanoutArmed(void);
/* No device wait. A deferring caller must retry under DesktopLock and
 * commit its transition before releasing that lock. */
bool UmScanoutQuiesce(UmScanoutTransition transition);
bool UmScanoutProtecting(void);
bool UmScanoutBeforeCpu(void);
bool UmScanoutBeforeCursor(void);
/* Aggregate software writes until the worker seals and verifies delivery. */
void UmScanoutCpuDamage(int head, int x, int y, int w, int h);
bool UmScanoutBeforeDirect(const VgpuScreen *screen, UmScanoutOwner owner);
void UmScanoutDirectSubmitted(UmScanoutOwner owner, VgpuDirectTicket ticket, int x, int y, int w, int h);
void UmScanoutStopDirect(UmScanoutOwner owner);
void UmScanoutOwnerGone(UmScanoutOwner owner);
/* Sample at CTL_PRESENT entry, before capture or the desktop lock. */
UINT64 UmScanoutBitmapTicket(void);
/* Publish while the queued repaint is still protected by the GUI lock. */
void UmScanoutBitmapQueued(UINT64 ticket);
void UmScanoutBitmapPresented(UINT64 ticket, UmScanoutOwner owner, bool full);
bool UmGuiScanoutPrepare(void);
void UmGuiScanoutClear(UmScanoutOwner owner);
UmScanoutPaint UmGuiScanoutRepaint(UmScanoutOwner owner, UINT64 ticket);
#else
static inline bool UmScanoutArmed(void) { return false; }
static inline bool UmScanoutQuiesce(UmScanoutTransition transition) { (void)transition; return true; }
static inline bool UmScanoutProtecting(void) { return false; }
static inline bool UmScanoutBeforeCpu(void) { return true; }
static inline bool UmScanoutBeforeCursor(void) { return true; }
static inline void UmScanoutCpuDamage(int head, int x, int y, int w, int h)
{ (void)head; (void)x; (void)y; (void)w; (void)h; }
static inline bool UmScanoutBeforeDirect(const VgpuScreen *screen, UmScanoutOwner owner)
{ (void)screen; (void)owner; return true; }
static inline void UmScanoutDirectSubmitted(UmScanoutOwner owner, VgpuDirectTicket ticket, int x, int y, int w, int h)
{ (void)owner; (void)ticket; (void)x; (void)y; (void)w; (void)h; }
static inline void UmScanoutStopDirect(UmScanoutOwner owner) { (void)owner; }
static inline void UmScanoutOwnerGone(UmScanoutOwner owner) { (void)owner; }
static inline UINT64 UmScanoutBitmapTicket(void) { return 0; }
static inline void UmScanoutBitmapPresented(UINT64 ticket, UmScanoutOwner owner, bool full)
{ (void)ticket; (void)owner; (void)full; }
#endif

#ifdef NOVA_WM_GL_SCANOUT_DIAG
void UmScanoutGlDiagnosticLegacy(const VgpuScreen *screen);
#endif
#ifdef NOVA_WM_GL_PROBE
void UmScanoutGlPresenterCheck(UINT32 session);
#endif

#ifdef NOVA_WM_SCENE_TEST
bool UmScanoutGlSceneOutput(VgpuSceneOutput *output);
bool UmScanoutGlSceneCanStage(void);
void UmScanoutGlSceneAccepted(void);
bool UmScanoutGlSceneCanYield(void);
UINT64 UmScanoutGlSceneSeal(void);
void UmScanoutGlSceneWait(UINT64 job);
bool UmScanoutGlSceneFinish(UINT64 job);
bool UmScanoutGlSceneRevoke(void);
#endif

#ifdef NOVA_WM_SCANOUT_DIAG
/* These calls form a one-shot probe around the first locked full compose
 * in a normal session. Damage observes the existing synchronous upload. */
void UmScanoutDiagnosticRequest(UINT32 session);
void UmScanoutDiagnosticBegin(void);
bool UmScanoutDiagnosticDamage(int x, int y, int w, int h);
void UmScanoutDiagnosticEnd(void);
#endif
