/*
 * wm.h — NovaOS Window Manager
 *
 * Owns top-level windows: z-order, focus, Windows 11 style frames with
 * caption buttons, dragging, minimize/maximize/close, and routing of mouse
 * and keyboard input to the focused window.  Applications are callbacks
 * that run on the desktop thread (there are no user-mode GUI apps yet).
 *
 * All coordinates are logical pixels (see gdi.h).
 */

#pragma once

#include "../include/types.h"
#include "../gdi/gdi.h"
#include "input.h"
#include "frame.h"
#include "geometry.h"
#include "scene.h"
#include "../../include/nova_wm_scene_frames.h"

#ifdef NOVA_WM_SCENE_TEST
#include "../../include/nova_wm_geometry.h"
#include "../../include/nova_wm_focus.h"
#include "../../include/nova_wm_position.h"
#include "../../include/nova_wm_activation.h"
#include "../../include/nova_wm_visibility.h"
#include "../../include/nova_wm_modal.h"
#include "../../include/nova_wm_show_desktop.h"
#endif

#define WM_MAX_WINDOWS   64
#define WM_TITLE_MAX     64

/* Mouse messages delivered to a window (client-relative coordinates) */
typedef enum {
    WM_MOUSE_DOWN = 1,     /* left button pressed */
    WM_MOUSE_UP,           /* left button released */
    WM_MOUSE_MOVE,         /* motion (while captured or hovering) */
    WM_MOUSE_DBLCLK,       /* second press of a double click */
    /* windows with WND.rbutton / WND.hover set also get: */
    WM_MOUSE_RDOWN,        /* right button */
    WM_MOUSE_RUP,
    WM_MOUSE_MDOWN,        /* middle button */
    WM_MOUSE_MUP,
    WM_MOUSE_WHEEL,        /* the wheel turned: WmWheelDelta() notches (+ = away from the user) */
    WM_MOUSE_LEAVE,        /* the pointer left the client area (hover windows) */
    WM_MOUSE_XDOWN,        /* a side button: WmWheelDelta() is which, 1 (back) or 2 (forward) */
    WM_MOUSE_XUP,
    WM_MOUSE_HWHEEL,       /* the horizontal wheel: WmWheelDelta() notches (+ = to the right) */
} WmMouseMsg;

/* A touch contact, as a window gets it: a frame's changed contacts at once */
typedef struct {
    UINT8 id;              /* the contact's slot, 0..TOUCH_MAX-1 */
    UINT8 flags;           /* WM_TOUCH_* */
    int   x, y;            /* screen position */
} WmTouch;
#define WM_TOUCH_DOWN     1    /* it touched down (in this window's client area) */
#define WM_TOUCH_MOVE     2
#define WM_TOUCH_UP       4    /* it lifted */
#define WM_TOUCH_PRIMARY  8    /* the first contact while none was down */

struct WND;
typedef void (*WndPaintFn)(struct WND *w);
typedef void (*WndKeyFn)(struct WND *w, const KeyEvent *k);
typedef void (*WndMouseFn)(struct WND *w, WmMouseMsg msg, int x, int y);
typedef void (*WndCloseFn)(struct WND *w);
typedef void (*WndTouchFn)(struct WND *w, const WmTouch *t, int n);
/* Called every pass of the desktop loop; return true to request a redraw
 * (used for work that completes asynchronously, e.g. network requests). */
typedef bool (*WndTickFn)(struct WND *w);

typedef struct WND {
    int        id;
    GdiRect    frame;        /* outer rect on screen (includes title bar) */
    GdiRect    restore;      /* frame to restore after maximize */
    GdiRect    wanted;       /* the frame before a smaller display mode shrank or
                              * moved it (w 0: none); it gets it back when the
                              * mode grows again */
    GdiRect    shrunk;       /* the frame that change left it with: moved or
                              * resized since, it keeps the new one instead */
    char       title[WM_TITLE_MAX];
    UINT32     style;
    GdiColor   client_bg;
    bool       acrylic;      /* native app opts into Aurora backdrop rendering */
    GdiColor   accent;       /* colour of the small app mark in the title */
    bool       visible;
    bool       minimized;
    bool       maximized;
    bool       active;       /* has keyboard focus */
    bool       snapped;      /* tiled to half the screen (restore holds the size) */
    bool       fixed_size;   /* no resizing, snapping or maximizing (program windows
                              * whose client bitmap has a fixed size) */
    int        z;            /* z-order; higher = nearer the top */
    int        app;          /* owning app id (for the dock), or -1 */
    char       program[96];  /* program image path (e.g. "C:\\Programs\\winhello.exe") for
                              * windows of Windows programs: their icon */
    bool       popup;        /* menus, drop-downs, tooltips: no frame, not in the
                              * dock or Alt+Tab, above every normal window */
    GdiRect    appbar_monitor, appbar_rect; /* logical monitor geometry and granted position */
    UINT64     appbar_order;
    UINT32     appbar_edge;
    bool       desktop_surface; /* canonical shell root, below ordinary windows */
    bool       secure_desktop; /* protected logon UI; shown/input only while LogonActive */
    bool       no_activate;  /* a click does not take the focus (menus) */
    bool       hover;        /* on_mouse also gets moves with no button held
                              * while the pointer is over the client area */
    bool       rbutton;      /* on_mouse also gets right/middle buttons and the wheel */
    bool       disabled;     /* input goes to the windows it owns (a modal dialog) */
    int        owner;        /* id of the window this one belongs to (0: none);
                              * it stays above its owner */

    WndPaintFn on_paint;     /* draw the client area (clip is set) */
    bool       paint_lock_free; /* on_paint needs only the desktop lock (else it
                              * runs under the big kernel lock: smp.h, and the
                              * file-system lock) */
    bool       paint_fs_free; /* on_paint reads no files, or takes the file-system
                              * lock itself around what does (a built-in app's) */
    WndKeyFn   on_key;       /* key pressed while focused */
    bool       key_releases; /* on_key also gets releases (pressed = false) */
    bool       presents;     /* a program's: it redraws itself and says where
                              * (WmInvalidateRect), so its input needs no frame */
    WndMouseFn on_mouse;     /* mouse in / captured by the client area */
    WndTouchFn on_touch;     /* touch contacts that went down in the client area (else
                              * the first contact works the mouse there) */
    WndCloseFn on_close;     /* window is being destroyed: free `user` */
    WndCloseFn on_close_request; /* if set, the close button and Alt+F4 call this
                              * instead of closing (the owner decides) */
    WndTickFn  on_tick;      /* optional periodic work */
    bool       tick_lock_free; /* on_tick takes the file-system lock itself
                              * if it needs it (else WmTick holds it) */
    const GdiCursorShape *cursor; /* the pointer over the client area (a program's
                              * SetCursor), or NULL: the arrow.  Set under the
                              * desktop lock, then WmCursorShapeChanged() */
    void      *user;         /* app state */
    UINT32     session;      /* the sign-in it belongs to (an account's RID: fast
                              * user switching), 0: every one (a service's) */
    bool       away;         /* its sign-in is switched away from: hidden, */
    bool       away_shown;   /* ... and whether it shows when it comes back */
} WND;

/* -----------------------------------------------------------------------
 * Windows
 * ----------------------------------------------------------------------- */
void WmInitialize(void);

WND *WmCreateWindow(const char *title, GdiRect frame, UINT32 style,
                    GdiColor client_bg, GdiColor accent,
                    WndPaintFn on_paint, void *user);
/* The same, optionally without taking the focus (popups) */
WND *WmCreateWindowEx(const char *title, GdiRect frame, UINT32 style,
                      GdiColor client_bg, GdiColor accent,
                      WndPaintFn on_paint, void *user, bool activate);
/* Move/resize by the outer frame (a program asking) */
void WmSetFrame(WND *w, GdiRect frame);
/* Every mouse event goes to @w's on_mouse until released (NULL) */
void WmSetCapture(WND *w);
WND *WmGetCapture(void);
/* Close: calls on_close, then frees the slot. */
void WmDestroyWindow(WND *w);
void WmShowWindow(WND *w, bool visible);
void WmSetTitle(WND *w, const char *title);

/* Focus and raise (also restores a minimized window). */
void WmSetActive(WND *w);
void WmSetDesktopSurface(WND *w);
void WmSetSecureDesktopWindow(WND *w);
/* Stack @w (a window @owner owns) above @owner, without activating either */
void WmKeepAbove(WND *w, const WND *owner);
WND *WmActiveWindow(void);

void WmMinimize(WND *w);
/* The close button / Alt+F4: asks on_close_request, or closes */
void WmRequestClose(WND *w);
void WmToggleMaximize(WND *w);

/* Resolve pending geometry before an ordered ordinary operation.
 * A NULL window fences any pending operation. Desktop lock held. */
#ifdef NOVA_WM_SCENE_TEST
void WmGeometryFence(const WND *window);
void WmGeometryMaintain(void);
UINT64 WmGeometryNotice(UINT32 session, UINT64 epoch);
void WmGeometryMarkNotice(UINT64 token);
bool WmGeometryGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmGeometryState *state);
bool WmGeometryApplyDecision(UINT32 session, UINT64 epoch, UINT64 token,
                             const NovaWmGeometryDecision *decision);
/* Resolve a pending focus transition before a synchronous observer. */
void WmFocusFence(void);
UINT64 WmFocusNotice(UINT32 session, UINT64 epoch);
bool WmFocusGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmFocusState *state);
bool WmFocusApplyDecision(UINT32 session, UINT64 epoch, UINT64 token, const NovaWmFocusDecision *decision);
struct UmGuiPositionCall;
bool WmPositionEligibleWindow(const WND *window);
bool WmPositionOffer(struct UmGuiPositionCall *call, const NovaWmPositionState *state, UINT64 *deadline);
bool WmPositionResolve(struct UmGuiPositionCall *call);
UINT64 WmPositionNotice(UINT32 session, UINT64 epoch);
bool WmPositionGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmPositionState *state);
bool WmPositionApplyDecision(UINT32 session, UINT64 epoch, UINT64 token, const NovaWmPositionDecision *decision);
/* Explicit Win32 activation enters and returns with DesktopLock held. */
bool WmTryClientActivation(WND *window, bool first_show);
bool WmTryClientFocusActivation(WND *window);
UINT64 WmActivationNotice(UINT32 session, UINT64 epoch);
bool WmActivationGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmActivationState *state);
bool WmActivationApplyDecision(UINT32 session, UINT64 epoch, UINT64 token, const NovaWmActivationDecision *decision);
/* Explicit Win32 visibility enters and returns with DesktopLock held. */
bool WmTryClientVisibility(WND *window, UINT32 action);
UINT64 WmVisibilityNotice(UINT32 session, UINT64 epoch);
bool WmVisibilityGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmVisibilityState *state);
bool WmVisibilityApplyDecision(UINT32 session, UINT64 epoch, UINT64 token, const NovaWmVisibilityDecision *decision);
struct NovaWmCaptureState;
struct NovaWmCaptureDecision;
bool WmTryClientCapture(WND *w, bool acquire);
UINT64 WmCaptureNotice(UINT32 session, UINT64 epoch);
bool WmCaptureGetIntent(UINT32 session, UINT64 epoch, UINT64 token, struct NovaWmCaptureState *state);
bool WmCaptureApplyDecision(UINT32 session, UINT64 epoch, UINT64 token, const struct NovaWmCaptureDecision *decision);
UINT64 WmClickNotice(UINT32 session, UINT64 epoch);
bool WmClickGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmClickState *state);
bool WmClickApplyDecision(UINT32 session, UINT64 epoch, UINT64 token, const NovaWmClickDecision *decision);
UINT64 WmShowDesktopNotice(UINT32 session, UINT64 epoch);
bool WmShowDesktopGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmShowDesktopState *state);
bool WmShowDesktopApplyDecision(UINT32 session, UINT64 epoch, UINT64 token,
                                const NovaWmShowDesktopDecision *decision);
UINT64 WmModalNotice(UINT32 session, UINT64 epoch);
bool WmModalGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmModalState *state);
bool WmModalApplyDecision(UINT32 session, UINT64 epoch, UINT64 token, const NovaWmModalDecision *decision);
#else
static inline void WmGeometryFence(const WND *window) { (void)window; }
static inline void WmGeometryMaintain(void) {}
static inline void WmFocusFence(void) {}
#endif

/* Client area in screen coordinates. */
GdiRect WmClientRect(const WND *w);

/* Nothing is drawn over @r (screen, logical): @w shows, and no window
 * above it (nor its shadow) reaches into @r, and no window is being
 * dragged.  Desktop lock. */
bool WmRectUncovered(const WND *w, GdiRect r);

/* Fast user switching (wm/logon.c): show the windows of @rid's sign-in
 * and put every other sign-in's away (hidden, their programs running),
 * giving the focus back to the window that had it when @rid's was put
 * away.  A window belongs to the sign-in of the program that made it
 * (built-in apps: the screen's). */
void WmSetSession(UINT32 rid);
UINT32 WmSession(void);
/* Sign-out: close the built-in apps' windows of @rid's sign-in (its
 * programs' go as they are ended, UmEndSession) */
void WmCloseSession(UINT32 rid);

/* Topmost window belonging to app `app`, or NULL (not one put away). */
WND *WmFindApp(int app);
int  WmWindowCount(void);
/* Windows (minimized ones too), topmost first; returns how many (<= max). */
int  WmListWindows(WND **out, int max);
/* Visible windows in paint order, including popups. Desktop lock held. */
int  WmListPaintOrder(WND *order[WM_MAX_WINDOWS]);
/* Under the desktop lock. The export functions also need the big kernel
 * lock for icon resolution. A failed export must be discarded entirely. */
bool WmCanExportSceneFrames(UINT32 session);
bool WmCanExportSurfaceFrames(UINT32 session);
bool WmExportSceneFrames(UINT32 session, NovaWmSceneFrame frames[WM_MAX_WINDOWS], UINT32 *count);
bool WmExportSceneFrameIcon(UINT32 session, const NovaWmSurfaceDesc *surface,
                            UINT32 scale, void *pixels, size_t bytes);


/* Tile a window: WM_SNAP_LEFT/RIGHT (half the work area), WM_SNAP_MAX,
 * or WM_SNAP_RESTORE (back to its normal size and place). */
void WmSnap(WND *w, int where);
void WmSnapKey(WND *w, unsigned scan);
GdiRect WmSnapPreview(void);
/* Win+D: minimize every window, or bring back the ones it minimized. */
/* Shell actions post their policy transaction while holding the desktop lock. */
void WmShellActivate(WND *w);
void WmShellMinimize(WND *w);
void WmShowDesktopToggle(void);
/* The topmost shown window at (x, y), or NULL; *caption tells whether the
 * point is on its title bar (may be NULL). */
WND *WmWindowAt(int x, int y, bool *caption);
/* A window by id (NULL if it is gone). */
WND *WmWindowById(int id);

/* A live slot and its WM ID. Borrowed windows are valid under DesktopLock. */
typedef struct { unsigned slot; int id; } WmWindowRef;
WmWindowRef WmReferenceWindow(const WND *w);
WND *WmResolveWindow(WmWindowRef ref);
/* For ordinary Present: the caller holds the GUI lock pinning this binding's
 * lifetime. Copy the best-effort damage geometry without taking DesktopLock. */
bool WmPresentClientRect(WmWindowRef ref, GdiRect *rect);

/* Draws a window's icon in its title bar (set by the app layer); returns
 * false if the window has none, and it then shows a dot in its accent
 * colour. */
typedef bool (*WmIconFn)(const WND *w, int x, int y, int size);
/* Return a NOVA_WM_SCENE_ICON_* kind or WM_ICON_UNSUPPORTED. NULL pixels
 * queries the representation; otherwise pixels must fit the device icon. */
enum { WM_ICON_UNSUPPORTED = -1 };
typedef int (*WmExportIconFn)(const WND *w, int scale, UINT32 *pixels, GdiColor *tint);
void WmSetIconPainter(WmIconFn fn, WmExportIconFn export_fn);

/* Area windows may occupy on the primary monitor (the screen minus the
 * dock). */
void WmSetWorkArea(GdiRect r);
bool WmAppBarPosition(WND *w, GdiRect proposed, UINT32 edge, bool commit, GdiRect *result);
bool WmAppBarRemove(WND *w);
GdiRect WmWorkArea(void);
/* The work area of monitor @i (gdi.h; the others have no dock: the whole
 * monitor), and of the monitor a rectangle is on (most of it, or nearest).
 * Maximizing, snapping and keeping windows on screen use the window's. */
GdiRect WmMonitorWork(int i);
GdiRect WmWorkAreaFor(GdiRect r);

/* -----------------------------------------------------------------------
 * Input routing (called by the desktop event loop)
 * ----------------------------------------------------------------------- */

/* Mouse press/release/double-click at screen (x, y).  Returns true if a
 * window took it (the desktop should then ignore it). */
bool WmMouseButton(int x, int y, WmMouseMsg msg, bool delegate);
/* Mouse moved to (x, y): drags, hover highlights, captured client moves. */
void WmMouseMove(int x, int y);
/* Ordinary hardware movement. Only a pure left-button motion record can
 * opt into asynchronous drag or resize geometry. */
void WmMouseMovePhysical(int x, int y, bool delegate_geometry);
/* Right/middle/side button or wheel (@msg: WM_MOUSE_R*, M*, X* with @dz
 * the side button, WHEEL or HWHEEL with @dz notches) for a window that
 * takes them; false if none did (the desktop's own menus then). */
bool WmMouseOther(int x, int y, WmMouseMsg msg, int dz);
bool WmMouseRightPress(int x, int y, bool delegate);
int  WmWheelDelta(void);
/* The buttons held (bit 0 left, 1 right, 2 middle, 3 back, 4 forward), kept by the desktop */
void   WmSetButtons(UINT32 b);
UINT32 WmButtons(void);
/* Run every window's on_tick hook (called by the desktop loop). */
void WmTick(void);
/* True while a window drag or client capture is in progress. */
bool WmMouseCaptured(void);
/* Deliver a key press to the focused window.  Alt+F4 closes it.
 * Returns true if a window took it. */
bool WmKey(const KeyEvent *k);

/* -----------------------------------------------------------------------
 * Composition
 * ----------------------------------------------------------------------- */

/* The desktop shell draws the background (wallpaper, icons: cached
 * between frames) and the overlay (dock, Start menu: always on top). */
void WmSetDesktop(WmLayerFn background, WmLayerFn overlay, WmLayerFn secure_overlay);

/* Mark the scene as needing a redraw / the background as changed. */
void WmInvalidate(void);
void WmInvalidateRect(GdiRect r);       /* only that part (logical) changed */
void WmInvalidateBackground(void);
UINT64 WmBackdropGeneration(void);
bool WmNeedsRedraw(void);
#ifdef NOVA_WM_SURFACES_ONLY
bool WmOrdinaryDesktop(void);
bool WmKernelCompositionAllowed(void);
#endif

/* Render one full frame into the back buffer and present it. */
void WmComposite(void);
#ifdef NOVA_WM_SCENE_TEST
UINT32 WmSceneDamage(bool full, GdiRect *damage);
typedef enum { WM_SCENE_RETRY, WM_SCENE_DISPLAY_FAILED, WM_SCENE_PRESENTED, WM_SCENE_STAGED } WmScenePresentation;
void WmSceneCommit(UINT32 generation);
bool WmDrawRecoveryScreen(void);
WmScenePresentation WmPresentScene(UINT32 gen, bool partial,
                                   const struct VgpuSceneOutput *output);
#endif

/* -----------------------------------------------------------------------
 * Software mouse cursor (drawn directly to the screen with save-under, so
 * moving it does not require recompositing the scene).  Coordinates are
 * logical pixels.
 * ----------------------------------------------------------------------- */
void WmCursorShow(int x, int y);
void WmCursorHide(void);
void WmCursorMove(int x, int y);
/* Move by a relative mouse delta (one count = one logical pixel). */
void WmCursorMoveBy(int dx, int dy);
/* Move to a position given as 0-65535 across and down the screen (tablets) */
void WmCursorMoveAbs(int nx, int ny);
/* Re-show the cursor after a new frame was presented. */
void WmCursorReshow(void);
/* ClipCursor: keep the pointer inside @r (logical pixels; NULL: anywhere
 * on the desktop again), moving it inside now.  Desktop lock. */
void WmCursorClip(const GdiRect *r);
/* The rectangle the pointer is kept in; false if it is not confined */
bool WmCursorClipRect(GdiRect *r);
/* A window's cursor shape changed (or was freed): redraw the pointer at
 * the next tick.  Under the desktop lock. */
void WmCursorShapeChanged(void);
/* The pointer's current frame and step: shape (NULL = the arrow), step */
const GdiCursorShape *WmCursorCurrent(int *step);
/* The system pointer shown: its OCR_* number, minus that if it is a
 * SetSystemCursor replacement, 0 for a program's own shape */
int  WmCursorSysCurrent(void);
/* Replaces system pointer @id (NULL: back to NovaOS's own); returns the
 * shape to free (the old one, or @c if there is no room).  Desktop lock. */
GdiCursorShape *WmSetSystemCursor(int id, GdiCursorShape *c);

/* The display mode changed (GdiDisplayChanged done, work area set): refit
 * the windows and the pointer.  @old_w/@old_h/@old_s: the old logical
 * size and scale. */
void WmDisplayChanged(int old_w, int old_h, int old_s);
int  WmCursorX(void);
int  WmCursorY(void);
