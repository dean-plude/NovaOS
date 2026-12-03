/*
 * wm.c — NovaOS Window Manager implementation
 *
 * Windows live in a fixed static pool.  Each frame the compositor restores
 * the cached desktop background, draws visible windows in ascending
 * z-order (each client clipped to its client area), draws the shell
 * overlay (dock, Start menu), then presents the back buffer.
 *
 * Frames follow Windows 11 dark mode: rounded corners, a soft shadow that
 * is stronger on the focused window, and 46x32 caption buttons with hover
 * highlights (red for close).
 */

#include "../ke/spinlock.h"
#include "wm.h"
#include "../../include/nova_wm_scene.h"
#include "../../include/nova_gui_appbar.h"
#include "frame.h"
#include "platform.h"
#include "stack_policy.h"
#include "desktop.h"
#include "../um/um.h"
#include "../um/um_scanout_turn.h"
#include "../apps/apps.h"
#include "../apps/calendar_snapshot.h"
#include "../apps/notepad_snapshot.h"
#include "../apps/terminal_snapshot.h"
#include "../apps/explorer_snapshot.h"
#include "../apps/settings_snapshot.h"
#include "../apps/photos_snapshot.h"
#include "../apps/welcome_snapshot.h"
#include "../apps/store_snapshot.h"
#include "../gdi/gdi.h"
#include "../gdi/syscursor.h"
#include "../lib/string.h"
#include "../ke/printf.h"

#ifdef NOVA_WM_SCENE_TEST
#include "geometry_txn.h"
#include "focus_txn.h"
#include "position_txn.h"
#include "activation_txn.h"
#include "visibility_txn.h"
#include "modal_txn.h"
#include "../../include/nova_wm_capture.h"
#include "../ke/waitq.h"
#include "logon.h"
#include "consent.h"
#include "../fs/setup.h"
#include "../fs/recovery.h"
#endif

/* -----------------------------------------------------------------------
 * State
 * ----------------------------------------------------------------------- */
static WND        g_windows[WM_MAX_WINDOWS];
static bool       g_used[WM_MAX_WINDOWS];
static int        g_next_id = 1;
static int        g_next_z  = 1;
static WmLayerFn  g_background;
static WmLayerFn  g_overlay, g_secure_overlay;
static bool       g_ready;
/* Redraw needed while the two differ: invalidations bump g_dirty_gen (from
 * any thread, even while a frame is being drawn: that frame may predate
 * them), a finished frame records the generation it started from */
static volatile UINT32 g_dirty_gen = 1, g_drawn_gen;
/* ... and what changed since that frame: a rectangle (logical) or, after
 * any invalidation that names none, everything */
static KSpinLock  g_damage_lock = KSPINLOCK_INIT;
static GdiRect    g_damage;
static bool       g_damage_all = true;
static inline void mark_dirty(void)
{
    IrqState st = spin_lock_irqsave(&g_damage_lock);
    g_damage_all = true;
    __atomic_add_fetch(&g_dirty_gen, 1, __ATOMIC_RELEASE);
    spin_unlock_irqrestore(&g_damage_lock, st);
#ifdef NOVA_WM_SCENE_TEST
    /* Wake a registered Ring 3 compositor after publishing the generation. */
    UmWmGeometrySignal();
#endif
}
static GdiRect    g_work;
static UINT64     g_appbar_order;
static WmIconFn   g_icon_fn;
static WmExportIconFn g_export_icon;

static WND *g_drag;                 /* window being dragged by its title */
static int  g_drag_dx, g_drag_dy;   /* cursor offset from frame origin */
static int  g_snap_zone;            /* WM_SNAP_* the drag would tile to (0: none) */
static GdiRect g_snap_work;         /* ... in this work area */
static WND *g_resize;               /* window being resized by an edge */
static int  g_resize_edges;
static GdiRect g_resize_start;
static int  g_resize_x, g_resize_y;
static int  g_hit_edges;            /* edges under the pointer (set by hit) */
static WND *g_capture;              /* client that received the press */
static WND *g_press;                /* caption button being pressed */
static int  g_press_part;
#ifdef NOVA_WM_SCENE_TEST
static bool g_close_arm_physical;   /* close was armed by a plain physical left press */
#endif
static WND *g_hover;                /* caption button under the pointer */
static int  g_hover_part;
static WND *g_grab;                 /* explicit capture (WmSetCapture) */
#ifdef NOVA_WM_SCENE_TEST
typedef struct { bool done; } CaptureCompletion;
static CaptureCompletion *g_capture_waiter;
static UINT32 g_click_source;
static void complete_capture(const NovaWmCaptureDecision *decision);
static void complete_click(const NovaWmClickDecision *decision);
static bool g_show_desktop_pending;
static void complete_show_desktop(const NovaWmShowDesktopDecision *decision);
static bool show_desktop_current(NovaWmShowDesktopState *state);
#endif
static WND *g_rcapture;             /* client that received a right/middle press */
static WND *g_hover_client;         /* hover window the pointer is over */
static UINT32 g_session;             /* the sign-in on the screen (an account's RID; 0: not yet) */
static int  g_wheel;
static UINT32 g_buttons;

static bool pt_in(GdiRect r, int x, int y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

void WmInitialize(void)
{
    memset(g_windows, 0, sizeof(g_windows));
    memset(g_used,    0, sizeof(g_used));
    g_next_id = 1;
    g_next_z  = 1;
    g_background = NULL;
    g_overlay    = NULL;
    g_secure_overlay = NULL;
    g_work  = RECT(0, 0, GdiScreenW(), GdiScreenH());
    g_ready = true;
    mark_dirty();
    kprintf("[WM] Window manager initialized (%d window slots)\n",
            WM_MAX_WINDOWS);
}

void WmSetIconPainter(WmIconFn fn, WmExportIconFn export_fn)
{
    g_icon_fn = fn;
    g_export_icon = export_fn;
}
void WmSetWorkArea(GdiRect r) { g_work = r; }
static GdiRect monitor_work(int i, UINT64 before)
{
    GdiRect monitor = GdiMonitorRect(i), work = i == 0 ? g_work : monitor;
    for (int j = 0; j < WM_MAX_WINDOWS; ++j) {
        const WND *w = &g_windows[j];
        if (!g_used[j] || w->away || w->session != g_session || !w->appbar_order ||
            (before && w->appbar_order >= before) ||
            memcmp(&w->appbar_monitor, &monitor, sizeof(monitor)))
            continue;

        const GdiRect bar = w->appbar_rect;
        int right = work.x + work.w, bottom = work.y + work.h;
        switch (w->appbar_edge) {
        case NOVA_APPBAR_LEFT:
            if (bar.x + bar.w > work.x && bar.x + bar.w < right) work.x = bar.x + bar.w;
            break;
        case NOVA_APPBAR_TOP:
            if (bar.y + bar.h > work.y && bar.y + bar.h < bottom) work.y = bar.y + bar.h;
            break;
        case NOVA_APPBAR_RIGHT:
            if (bar.x < right && bar.x > work.x) right = bar.x;
            break;
        case NOVA_APPBAR_BOTTOM:
            if (bar.y < bottom && bar.y > work.y) bottom = bar.y;
            break;
        }
        work.w = right - work.x;
        work.h = bottom - work.y;
    }
    return work;
}

GdiRect WmMonitorWork(int i)
{
    return monitor_work(i <= 0 || i >= GdiMonitorCount() ? 0 : i, 0);
}

GdiRect WmWorkArea(void) { return WmMonitorWork(0); }

bool WmAppBarPosition(WND *w, GdiRect proposed, UINT32 edge, bool commit, GdiRect *result)
{
    bool vertical = edge == NOVA_APPBAR_LEFT || edge == NOVA_APPBAR_RIGHT;
    int i = GdiMonitorNearest(proposed);
    GdiRect bar = monitor_work(i, w->appbar_order);
    int thickness = vertical ? proposed.w : proposed.h;
    if (thickness <= 0 || thickness >= (vertical ? bar.w : bar.h))
        return false;
    if (vertical) {
        if (edge == NOVA_APPBAR_RIGHT) bar.x += bar.w - thickness;
        bar.w = thickness;
    } else {
        if (edge == NOVA_APPBAR_BOTTOM) bar.y += bar.h - thickness;
        bar.h = thickness;
    }

    *result = bar;
    if (commit) {
        WmGeometryFence(NULL);
        if (!w->appbar_order) w->appbar_order = ++g_appbar_order;
        w->appbar_monitor = GdiMonitorRect(i);
        w->appbar_rect = bar;
        w->appbar_edge = edge;
    }
    return true;
}

bool WmAppBarRemove(WND *w)
{
    if (!w->appbar_order) return false;
    WmGeometryFence(NULL);
    w->appbar_order = 0;
    return true;
}

GdiRect WmWorkAreaFor(GdiRect r) { return WmMonitorWork(GdiMonitorNearest(r)); }

static GdiRect work_at(int x, int y) { return WmWorkAreaFor(RECT(x, y, 1, 1)); }

void WmInvalidate(void)           { mark_dirty(); }

/* Only @r (logical) changed: the next frame redraws that part */
void WmInvalidateRect(GdiRect r)
{
    if (r.w <= 0 || r.h <= 0) return;
    IrqState st = spin_lock_irqsave(&g_damage_lock);
    if (g_damage.w <= 0 || g_damage.h <= 0) g_damage = r;
    else {
        int x0 = r.x < g_damage.x ? r.x : g_damage.x, y0 = r.y < g_damage.y ? r.y : g_damage.y;
        int x1 = r.x + r.w > g_damage.x + g_damage.w ? r.x + r.w : g_damage.x + g_damage.w;
        int y1 = r.y + r.h > g_damage.y + g_damage.h ? r.y + r.h : g_damage.y + g_damage.h;
        g_damage = RECT(x0, y0, x1 - x0, y1 - y0);
    }
    __atomic_add_fetch(&g_dirty_gen, 1, __ATOMIC_RELEASE);
    spin_unlock_irqrestore(&g_damage_lock, st);
#ifdef NOVA_WM_SCENE_TEST
    UmWmGeometrySignal();
#endif
}
/* A window's frame with room for its drop shadow (draw_window) */
static GdiRect painted_rect(const WND *w)
{
    GdiRect f = w->frame;
    return RECT(f.x - 24, f.y - 24, f.w + 48, f.h + 48);
}

/* What a built-in app's painter draws changed (its input, its tick):
 * only its window is redrawn */
static void dirty_window(const WND *w) { WmInvalidateRect(painted_rect(w)); }

static void dirty_motion(const WND *w, GdiRect old_frame, GdiRect old_preview)
{
    GdiRect frame = painted_rect(w);
    if (memcmp(&old_frame, &frame, sizeof(frame))) {
        WmInvalidateRect(old_frame);
        WmInvalidateRect(frame);
    }
    GdiRect preview = WmSnapPreview();
    if (memcmp(&old_preview, &preview, sizeof(preview))) {
        WmInvalidateRect(old_preview);
        WmInvalidateRect(preview);
    }
}

static UINT64 g_backdrop_generation;

void WmInvalidateBackground(void)
{
    GdiCacheInvalidate();
    __atomic_add_fetch(&g_backdrop_generation, 1, __ATOMIC_RELEASE);
    mark_dirty();
}

UINT64 WmBackdropGeneration(void)
{
    return __atomic_load_n(&g_backdrop_generation, __ATOMIC_ACQUIRE);
}

bool WmNeedsRedraw(void)          { return __atomic_load_n(&g_dirty_gen, __ATOMIC_ACQUIRE) != g_drawn_gen; }

/* -----------------------------------------------------------------------
 * Window list
 * ----------------------------------------------------------------------- */
static bool shown(const WND *w)
{
    int i = (int)(w - g_windows);
    return g_used[i] && w->visible && !w->minimized;
}

/* Stacking: popups above every normal window, then by z */
static INT64 zkey(const WND *w)
{
    return w->desktop_surface ? INT64_MIN : WmStackKey(w->popup, w->z);
}

bool WmRectUncovered(const WND *w, GdiRect r)
{
    if (!shown(w) || g_drag) return false;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        const WND *o = &g_windows[i];
        if (o == w || !shown(o) || zkey(o) < zkey(w)) continue;
        GdiRect p = painted_rect(o);
        if (p.x < r.x + r.w && r.x < p.x + p.w && p.y < r.y + r.h && r.y < p.y + p.h) return false;
    }
    return true;
}

typedef enum { NATIVE_SCENE_NONE, NATIVE_SCENE_APP, NATIVE_SCENE_SETTINGS, NATIVE_SCENE_PROMPT } NativeSceneKind;

static NativeSceneKind native_scene_kind(const WND *w, UINT32 session)
{
    if (w->session != session || w->popup) return NATIVE_SCENE_NONE;
    if (CalendarIsWindow(w) || NotepadIsWindow(w) || TerminalIsWindow(w) ||
        WelcomeIsWindow(w) || StoreIsWindow(w) || ExplorerIsWindow(w) || PhotosIsWindow(w))
        return NATIVE_SCENE_APP;
    if (SettingsIsWindow(w) && SettingsScenePaintOperation(w)) return NATIVE_SCENE_SETTINGS;
    if (PlaceholderIsWindow(w) || NetworkPromptIsWindow(w)) return NATIVE_SCENE_PROMPT;
    return NATIVE_SCENE_NONE;
}

static void stack_snapshot(WmStackSlot slots[WM_MAX_WINDOWS])
{
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        const WND *w = &g_windows[i];
        slots[i] = (WmStackSlot){
            .id = w->id, .owner = w->owner, .z = w->z,
            .flags = (g_used[i] && !w->desktop_surface ? WM_STACK_USED : 0) |
                     (w->visible ? WM_STACK_VISIBLE : 0) |
                     (w->minimized ? WM_STACK_MINIMIZED : 0) |
                     (w->popup ? WM_STACK_POPUP : 0) |
                     (w->no_activate ? WM_STACK_NO_ACTIVATE : 0) |
                     (w->disabled ? WM_STACK_DISABLED : 0),
        };
    }
}

static WND *stack_window(int slot)
{
    return slot < 0 ? NULL : &g_windows[slot];
}

static WND *topmost(void)
{
    WmStackSlot slots[WM_MAX_WINDOWS];
    stack_snapshot(slots);
    return stack_window(WmStackTop(slots, WM_MAX_WINDOWS));
}

static WND *focus_after_removal(const WND *gone, int owner)
{
    WmStackSlot slots[WM_MAX_WINDOWS];
    stack_snapshot(slots);
    int removed = gone ? (int)(gone - g_windows) : -1;
    return stack_window(WmStackFocusAfterRemoval(slots, WM_MAX_WINDOWS, removed, owner));
}

WND *WmCreateWindow(const char *title, GdiRect frame, UINT32 style,
                    GdiColor client_bg, GdiColor accent,
                    WndPaintFn on_paint, void *user)
{
    return WmCreateWindowEx(title, frame, style, client_bg, accent, on_paint, user, true);
}

WND *WmCreateWindowEx(const char *title, GdiRect frame, UINT32 style,
                      GdiColor client_bg, GdiColor accent,
                      WndPaintFn on_paint, void *user, bool activate)
{
    if (!g_ready) return NULL;
    WmFocusFence();
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        if (g_used[i]) continue;
        WND *w = &g_windows[i];
        memset(w, 0, sizeof(*w));
        w->id        = g_next_id++;
        w->frame     = frame;
        w->restore   = frame;
        w->style     = style;
        w->client_bg = client_bg;
        w->accent    = accent;
        w->visible   = true;
        w->app       = -1;
        w->on_paint  = on_paint;
        w->user      = user;
        w->session   = UmCurrentSession();
        WmSetTitle(w, title);
        g_used[i] = true;
        if (w->session && g_session && w->session != g_session) {   /* (a program of a sign-in switched away from) */
            w->away = w->away_shown = true;
            w->visible = false;
            activate = false;
        }
        if (activate) WmSetActive(w);
        else { w->z = g_next_z++; mark_dirty(); }
        return w;
    }
    kprintf("[WM] WARNING: window pool exhausted\n");
    return NULL;
}

void WmSetTitle(WND *w, const char *title)
{
    if (!w) return;
    w->title[0] = '\0';
    if (title) {
        strncpy(w->title, title, WM_TITLE_MAX - 1);
        w->title[WM_TITLE_MAX - 1] = '\0';
    }
    mark_dirty();
}

/* The active window (@gone) closed or hid: its owner takes the focus (a
 * closed dialog gives it back), or else the topmost other window */
static void activate_next(const WND *gone, int owner)
{
    WND *next = focus_after_removal(gone, owner);
    if (next) WmSetActive(next);
}

void WmDestroyWindow(WND *w)
{
    if (!w) return;
    int i = (int)(w - g_windows);
    if (i < 0 || i >= WM_MAX_WINDOWS || !g_used[i]) return;
    WmGeometryFence(w);
    bool was_active = w->active;
    int owner = w->owner;
    if (w->on_close) w->on_close(w);
    if (g_drag == w)    g_drag = NULL;
    if (g_resize == w)  g_resize = NULL;
    if (g_capture == w) g_capture = NULL;
    if (g_press == w)   g_press = NULL;
    if (g_hover == w)   g_hover = NULL;
    if (g_grab == w)    g_grab = NULL;
    if (g_rcapture == w) g_rcapture = NULL;
    if (g_hover_client == w) g_hover_client = NULL;
    g_used[i] = false;
    memset(w, 0, sizeof(*w));
    if (was_active) activate_next(NULL, owner);
    mark_dirty();
}

void WmShowWindow(WND *w, bool visible)
{
    if (!w) return;
    WmGeometryFence(w);
    if (w->away) { w->away_shown = visible; return; }      /* (shows when its sign-in comes back) */
    bool hide_active = !visible && w->visible && w->active;
    w->visible = visible;
    if (hide_active) activate_next(w, w->owner);    /* as Windows does when the active window hides */
    mark_dirty();
}

/* Raise the windows @w owns (and theirs), keeping their order */
static void raise_owned(const WND *w, int depth)
{
    if (depth > 8) return;
    for (;;) {
        WND *low = NULL;                    /* the lowest owned one not yet above @w */
        for (int j = 0; j < WM_MAX_WINDOWS; j++) {
            WND *o = &g_windows[j];
            if (!g_used[j] || o->owner != w->id || o == w || o->z > w->z) continue;
            if (!low || o->z < low->z) low = o;
        }
        if (!low) return;
        low->z = g_next_z++;
        raise_owned(low, depth + 1);
    }
}

static WND *by_id(int id)
{
    for (int i = 0; i < WM_MAX_WINDOWS; i++) if (g_used[i] && g_windows[i].id == id) return &g_windows[i];
    return NULL;
}

void WmSetDesktopSurface(WND *w)
{
    if (w->desktop_surface) return;
    WmGeometryFence(NULL);
    bool was_active = w->active;
    w->desktop_surface = true;
    w->no_activate = true;
    w->active = false;
    if (was_active) WmSetActive(focus_after_removal(w, 0));
    mark_dirty();
}

void WmSetActive(WND *w)
{
    if (!w || w->away || w->desktop_surface) return;
    WmGeometryFence(NULL);
    if (w->popup) { w->z = g_next_z++; mark_dirty(); return; }   /* popups never take the focus */
    for (int j = 0; j < WM_MAX_WINDOWS; j++)
        if (g_used[j]) g_windows[j].active = false;
    /* an owned window comes up with its owner(s) under it */
    WND *chain[8];
    int nc = 0;
    for (WND *o = w->owner ? by_id(w->owner) : NULL; o && nc < 8; o = o->owner ? by_id(o->owner) : NULL) chain[nc++] = o;
    while (nc) { WND *o = chain[--nc]; o->minimized = false; o->visible = true; o->z = g_next_z++; }
    w->minimized = false;
    w->visible   = true;
    w->active    = true;
    w->z = g_next_z++;
    raise_owned(w, 0);
    mark_dirty();
}

void WmKeepAbove(WND *w, const WND *owner)
{
    if (!w || !owner) return;
    WmFocusFence();
    if (w->z > owner->z) return;
    w->z = g_next_z++;
    raise_owned(w, 0);
    mark_dirty();
}

/* The window that takes input for @w: @w itself, or while it is disabled
 * (a modal dialog is up) the topmost enabled window it owns */
static WND *input_target(WND *w)
{
    if (!w || !w->disabled) return w;
    WmStackSlot slots[WM_MAX_WINDOWS];
    stack_snapshot(slots);
    return stack_window(WmStackModalTarget(slots, WM_MAX_WINDOWS, (int)(w - g_windows)));
}

void WmSetFrame(WND *w, GdiRect frame)
{
    if (!w) return;
    WmGeometryFence(w);
    w->frame = frame;
    if (!w->maximized && !w->snapped) w->restore = frame;
    mark_dirty();
}

void WmSetCapture(WND *w)
{
#ifdef NOVA_WM_SCENE_TEST
    if (g_show_desktop_pending) complete_show_desktop(NULL);
    if (g_click_source) complete_click(NULL);
    if (g_capture_waiter) complete_capture(NULL);
#endif
    g_grab = w;
}
WND *WmGetCapture(void)   { return g_grab; }
int  WmWheelDelta(void)   { return g_wheel; }
void WmSetButtons(UINT32 b) { g_buttons = b; }
UINT32 WmButtons(void)    { return g_buttons; }

WND *WmActiveWindow(void)
{
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        if (g_used[i] && g_windows[i].active && shown(&g_windows[i]))
            return &g_windows[i];
    return NULL;
}

void WmRequestClose(WND *w)
{
    if (!w) return;
    WmGeometryFence(w);
    if (w->on_close_request) { w->on_close_request(w); mark_dirty(); }
    else WmDestroyWindow(w);
}

static void minimize_with_focus(WND *w, WND *next)
{
    w->minimized = true;
    w->active = false;
    if (next) WmSetActive(next);
    mark_dirty();
}

void WmMinimize(WND *w)
{
    if (!w || w->desktop_surface) return;
    WmGeometryFence(w);
    /* The selector excludes the window being minimized by slot. */
    minimize_with_focus(w, focus_after_removal(w, 0));
}

static bool tileable(const WND *w)
{
    return w && (w->style & WS_MINMAXBTN) && !w->fixed_size;
}

static void clamp_to_work(WND *w);

static void snap_in(WND *w, int where, GdiRect a);

void WmSnap(WND *w, int where)
{
    if (!tileable(w)) return;
    WmGeometryFence(w);
    snap_in(w, where, WmWorkAreaFor(w->frame));
}

/* Tile in work area @a (the monitor the window is on, or the one a drag
 * ends on) */
static void snap_in(WND *w, int where, GdiRect a)
{
    bool tiled = w->maximized || w->snapped;
    if (where == WM_SNAP_RESTORE) {
        if (tiled) w->frame = w->restore;
        w->maximized = w->snapped = false;
        clamp_to_work(w);
        mark_dirty();
        return;
    }
    if (!tiled) w->restore = w->frame;
    w->frame = WmGeometrySnapTarget(a, where);
    w->maximized = where == WM_SNAP_MAX;
    w->snapped = !w->maximized;
    mark_dirty();
}

void WmToggleMaximize(WND *w)
{
    if (!tileable(w)) return;
    WmGeometryFence(w);
    WmSnap(w, w->maximized ? WM_SNAP_RESTORE : WM_SNAP_MAX);
}

#ifdef NOVA_WM_SCENE_TEST
static WmGeometryTxn g_geometry;
static bool g_motion_peer_logged, g_motion_fallback_logged;
static bool g_focus_pending;
static NovaWmFocusState g_focus;
static struct UmGuiPositionCall *g_position_call;
static NovaWmPositionState g_position;
typedef enum { ACTIVATE_SHOWN, ACTIVATE_FIRST_SHOW, ACTIVATE_SHELL_SHOWN, ACTIVATE_SHELL_RESTORE } ActivationKind;
typedef struct { bool done; ActivationKind kind; } ActivationCompletion;
static ActivationCompletion *g_activation_waiter;
static NovaWmActivationState g_activation;
static WaitQueue g_activation_done = WAITQ_INIT;
typedef struct { bool done, allow_native; } VisibilityCompletion;
static VisibilityCompletion *g_visibility_waiter;
static NovaWmVisibilityState g_visibility;
static WaitQueue g_visibility_done = WAITQ_INIT;
static NovaWmModalState g_modal;
static NovaWmCaptureState g_capture_state;
static NovaWmClickState g_click;
static void client_press(WND *w, WmMouseMsg msg, int x, int y);
static void client_other_press(WND *w, WmMouseMsg msg, int x, int y);
static WND *hit(int x, int y, int *part);
static WaitQueue g_capture_done = WAITQ_INIT;

_Static_assert(NOVA_WM_FOCUS_MAX_SLOTS == WM_MAX_WINDOWS, "Focus snapshot slot count");

static void clear_authority(void)
{
    WmGeometryTxnClear(&g_geometry);
    g_focus_pending = false;
    g_position_call = NULL;
    g_activation_waiter = NULL;
    g_visibility_waiter = NULL;
    g_modal.source = 0;
    g_capture_waiter = NULL;
    g_click_source = 0;
    g_show_desktop_pending = false;
}


static bool ordinary_geometry(void)
{
    return !LogonActive() && !ConsentActive() && !SetupIsLive() && !RecoverySafeMode();
}

/* Native callbacks still supply the frame lifecycle. Only admitted ordinary
 * scene roots can use the peer's geometry or focus plan. */
static bool native_policy_window(const WND *w)
{
    if (w->away || w->owner || w->disabled || w->no_activate || !(w->style & WS_TITLEBAR) ||
        UmScanoutProtecting())
        return false;
    NativeSceneKind kind = native_scene_kind(w, g_session);
    if (kind != NATIVE_SCENE_APP && kind != NATIVE_SCENE_SETTINGS) return false;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        const WND *other = &g_windows[i];
        if (!g_used[i] || other == w) continue;
        if (other->owner == w->id) return false;
        if (shown(other) && (other->popup || other->disabled ||
            (kind == NATIVE_SCENE_SETTINGS && SettingsIsWindow(other))))
            return false;
    }
    return true;
}

static bool capture_state(const WND *w, bool acquire, NovaWmCaptureState *state)
{
    if (!w || !shown(w) || w->session != g_session || w->popup || w->owner || w->disabled ||
        !UmGuiWmSurfaceEligible(w, g_session))
        return false;
    *state = (NovaWmCaptureState){
        .source = (UINT32)w->id, .previous = g_grab ? (UINT32)g_grab->id : 0, .acquire = acquire,
    };
    return true;
}

static bool capture_current(void)
{
    NovaWmCaptureState state;
    return g_capture_waiter && g_session == g_geometry.session && ordinary_geometry() &&
           capture_state(by_id((int)g_capture_state.source), g_capture_state.acquire, &state) &&
           !memcmp(&state, &g_capture_state, sizeof(state));
}

static void complete_capture(const NovaWmCaptureDecision *decision)
{
    CaptureCompletion *waiter = g_capture_waiter;
    WND *source = by_id((int)g_capture_state.source);
    bool current_session = g_session == g_geometry.session && ordinary_geometry();
    UINT64 token = g_geometry.token;
    clear_authority();
    if (current_session && source) {
        if (decision)
            g_grab = decision->target ? by_id((int)decision->target) : NULL;
        else if (g_capture_state.acquire)
            g_grab = source;
        else if (g_grab == source)
            g_grab = NULL;
        kprintf("[WM CAPTURE] %s transaction %llu source %u target %u\n",
                decision ? "peer applied" : "native fallback", (unsigned long long)token,
                (UINT32)source->id, g_grab ? (UINT32)g_grab->id : 0);
    }
    waiter->done = true;
    waitq_wake(&g_capture_done);
}

bool WmTryClientCapture(WND *w, bool acquire)
{
    WmGeometryFence(NULL);
    if (!ordinary_geometry()) return false;
    UINT64 epoch = UmWmGeometryRoleEpoch(g_session);
    if (!epoch || !capture_state(w, acquire, &g_capture_state) ||
        !WmGeometryTxnBegin(&g_geometry, g_session, epoch, WmAnimationTicks(), WM_GEOMETRY_TIMEOUT_TICKS))
        return false;

    CaptureCompletion waiter = {0};
    g_capture_waiter = &waiter;
    UINT64 deadline = g_geometry.deadline;
    UmWmGeometrySignal();
    while (!waiter.done) {
        UINT32 wake = waitq_gen(&g_capture_done);
        UINT64 now = WmAnimationTicks();
        if (now >= deadline) {
            complete_capture(NULL);
            break;
        }
        DesktopUnlock();
        waitq_wait(&g_capture_done, wake, deadline - now);
        DesktopLock();
    }
    return true;
}

bool WmCaptureGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmCaptureState *state)
{
    if (token != g_geometry.token || !WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) ||
        !capture_current())
        return false;
    *state = g_capture_state;
    return true;
}

UINT64 WmCaptureNotice(UINT32 session, UINT64 epoch)
{
    NovaWmCaptureState state;
    return !g_geometry.notified && WmCaptureGetIntent(session, epoch, g_geometry.token, &state)
         ? g_geometry.token : 0;
}

bool WmCaptureApplyDecision(UINT32 session, UINT64 epoch, UINT64 token, const NovaWmCaptureDecision *decision)
{
    NovaWmCaptureState state;
    NovaWmCaptureDecision expected;
    if (!WmCaptureGetIntent(session, epoch, token, &state) || !WmCaptureDecide(&state, &expected) ||
        decision->source != expected.source || decision->target != expected.target)
        return false;
    complete_capture(decision);
    return true;
}

static bool click_describe(int x, int y, UINT32 action, UINT32 source, NovaWmClickState *state)
{
    WND *windows[WM_MAX_WINDOWS];
    _Static_assert(NOVA_WM_HIT_MAX_WINDOWS == WM_MAX_WINDOWS, "click snapshot capacity");
    int count = WmListPaintOrder(windows);
    *state = (NovaWmClickState){ .x = x, .y = y, .count = count, .action = action };
    for (int i = 0; i < count; ++i) {
        const WND *w = windows[i];
        if (w->away || w->session != g_session || w->popup) return false;
        GdiRect f = w->frame;
        state->windows[i] = (NovaWmHitWindow){
            .frame = { f.x, f.y, f.w, f.h }, .id = (UINT32)w->id, .style = w->style,
            .flags = (w->fixed_size ? NOVA_WM_HIT_FIXED : 0) | (w->maximized ? NOVA_WM_HIT_MAXIMIZED : 0),
        };
        if (action == NOVA_WM_CLICK_RIGHT && w->rbutton)
            state->windows[i].flags |= NOVA_WM_HIT_RIGHT_ENABLED;
        if (action == NOVA_WM_CLICK_CLOSE_RELEASE && (UINT32)w->id == source)
            state->windows[i].flags |= NOVA_WM_HIT_CLOSE_ARMED;
    }
    return count > 0;
}

static bool click_eligible(const WND *w, UINT32 action)
{
    if (!w || !shown(w) || w->session != g_session || w->away || w->disabled ||
        w->popup || w->owner || !w->on_mouse || !UmGuiWmSurfaceEligible(w, g_session))
        return false;
    if (action == NOVA_WM_CLICK_LEFT) return true;
    if (w->no_activate) return false;
    if (action == NOVA_WM_CLICK_RIGHT && !w->rbutton) return false;
    if (action == NOVA_WM_CLICK_CLOSE_RELEASE &&
        (UmScanoutProtecting() || !w->on_close_request ||
         !WmFrameHasButton(w->style, w->fixed_size, HT_CLOSE)))
        return false;
    /* Owned windows may have their own activation and close policy. */
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        if (g_used[i] && g_windows[i].owner == w->id) return false;
    return true;
}

static bool click_current(NovaWmClickState *state)
{
    return g_click_source && g_session == g_geometry.session && ordinary_geometry() && !WmMouseCaptured() &&
           click_eligible(by_id((int)g_click_source), g_click.action) &&
           click_describe(g_click.x, g_click.y, g_click.action, g_click_source, state) &&
           !memcmp(state, &g_click, sizeof(*state));
}

static bool offer_click(WND *w, int x, int y, UINT32 action)
{
    if (!ordinary_geometry() || g_geometry.token || WmMouseCaptured() || !click_eligible(w, action))
        return false;
    UINT64 epoch = UmWmGeometryRoleEpoch(g_session);
    if (!epoch || !click_describe(x, y, action, (UINT32)w->id, &g_click) ||
        !WmGeometryTxnBegin(&g_geometry, g_session, epoch, WmAnimationTicks(), WM_GEOMETRY_TIMEOUT_TICKS))
        return false;
    g_click_source = (UINT32)w->id;
    UmWmGeometrySignal();
    return true;
}

static void complete_click(const NovaWmClickDecision *decision)
{
    WND *w = g_session == g_geometry.session && ordinary_geometry() ? by_id((int)g_click_source) : NULL;
    UINT64 token = g_geometry.token;
    clear_authority();
    if (click_eligible(w, g_click.action) && !WmMouseCaptured()) {
        UINT32 target = (UINT32)w->id;
        const char *result = decision ? "peer applied" : "native fallback";
        if (g_click.action == NOVA_WM_CLICK_CLOSE_RELEASE) {
            int part;
            bool close = decision ? decision->target != 0 :
                         hit(g_click.x, g_click.y, &part) == w && part == HT_CLOSE;
            if (close) WmRequestClose(w);
            kprintf("[WM CLOSE] %s transaction %llu armed %u target %u\n", result,
                    (unsigned long long)token, target, close ? target : 0);
        } else if (g_click.action == NOVA_WM_CLICK_RIGHT) {
            client_other_press(w, WM_MOUSE_RDOWN, g_click.x, g_click.y);
            kprintf("[WM RIGHT CLICK] %s transaction %llu target %u\n", result,
                    (unsigned long long)token, target);
        } else {
            client_press(w, WM_MOUSE_DOWN, g_click.x, g_click.y);
            kprintf("[WM CLICK] %s transaction %llu target %u\n", result,
                    (unsigned long long)token, target);
        }
    }
}

bool WmClickGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmClickState *state)
{
    return token == g_geometry.token &&
           WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) && click_current(state);
}

UINT64 WmClickNotice(UINT32 session, UINT64 epoch)
{
    NovaWmClickState state;
    return !g_geometry.notified && WmClickGetIntent(session, epoch, g_geometry.token, &state)
         ? g_geometry.token : 0;
}

bool WmClickApplyDecision(UINT32 session, UINT64 epoch, UINT64 token, const NovaWmClickDecision *d)
{
    NovaWmClickState state;
    NovaWmClickDecision expected;
    if (!WmClickGetIntent(session, epoch, token, &state) ||
        !WmDecideClientClick(&state, &expected) || d->action != expected.action ||
        d->target != expected.target || (d->target && d->target != g_click_source))
        return false;
    complete_click(d);
    return true;
}

static WND *modal_source(UINT32 id)
{
    WND *w = by_id((int)id);
    return w && shown(w) && w->disabled && !w->away && w->session == g_session ? w : NULL;
}

static bool modal_descendant(const WND *w, const WND *root)
{
    for (int depth = 0; w && depth < WM_MAX_WINDOWS; depth++) {
        if (w == root) return true;
        w = w->owner ? by_id(w->owner) : NULL;
    }
    return false;
}

static bool modal_state(const WND *source, NovaWmModalState *state)
{
    if (!source || source->owner || source->popup || WmMouseCaptured() ||
        !UmGuiWmSurfaceEligible(source, g_session))
        return false;

    *state = (NovaWmModalState){ .source = (UINT32)source->id, .count = WM_MAX_WINDOWS };
    WmStackSlot slots[WM_MAX_WINDOWS];
    stack_snapshot(slots);
    bool have_owned = false;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        const WND *w = &g_windows[i];
        if (!g_used[i] || !modal_descendant(w, source)) continue;
        if (w->session != g_session || w->away || w->popup || w->no_activate) return false;
        if (w != source && shown(w)) {
            if (!UmGuiWmSurfaceEligible(w, g_session)) return false;
            have_owned = true;
        }
        state->slots[i] = slots[i];
    }
    return have_owned;
}

static bool modal_snapshot(NovaWmModalState *state)
{
    return g_modal.source && ordinary_geometry() && g_session == g_geometry.session &&
           modal_state(modal_source(g_modal.source), state);
}

static bool modal_current(NovaWmModalState *state)
{
    return modal_snapshot(state) && !memcmp(state, &g_modal, sizeof(*state));
}

static bool offer_modal_press(WND *w)
{
    if (!ordinary_geometry() || g_geometry.token) return false;
    UINT64 epoch = UmWmGeometryRoleEpoch(g_session);
    NovaWmModalState state;
    if (!epoch || !modal_state(modal_source((UINT32)w->id), &state) ||
        !WmGeometryTxnBegin(&g_geometry, g_session, epoch, WmAnimationTicks(), WM_GEOMETRY_TIMEOUT_TICKS))
        return false;
    g_modal = state;
    UmWmGeometrySignal();
    return true;
}

static void modal_fence(void)
{
    WND *source = ordinary_geometry() && g_session == g_geometry.session ? modal_source(g_modal.source) : NULL;
    UINT64 token = g_geometry.token;
    clear_authority();
    if (source) {
        WND *target = input_target(source);
        if (target) WmSetActive(target);
        mark_dirty();
        kprintf("[WM MODAL] native fallback transaction %llu source %u target %u\n",
                (unsigned long long)token, (UINT32)source->id, target ? (UINT32)target->id : 0);
    }
}

bool WmModalGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmModalState *state)
{
    return token == g_geometry.token &&
           WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) && modal_current(state);
}

UINT64 WmModalNotice(UINT32 session, UINT64 epoch)
{
    NovaWmModalState state;
    return !g_geometry.notified && WmModalGetIntent(session, epoch, g_geometry.token, &state) ?
           g_geometry.token : 0;
}

bool WmModalApplyDecision(UINT32 session, UINT64 epoch, UINT64 token, const NovaWmModalDecision *decision)
{
    NovaWmModalState current;
    if (!modal_snapshot(&current) ||
        !WmModalTxnAccept(&g_geometry, session, epoch, token, WmAnimationTicks(), &g_modal, &current, decision))
        return false;

    g_modal.source = 0;
    WND *target = decision->target ? by_id((int)decision->target) : NULL;
    if (target) WmSetActive(target);
    mark_dirty();
    kprintf("[WM MODAL] peer applied transaction %llu source %u target %u\n",
            (unsigned long long)token, decision->source, decision->target);
    return true;
}

static bool activation_state(const WND *w, ActivationKind kind, NovaWmActivationState *s)
{
    if (!w || w->session != g_session || w->away || w->popup || w->no_activate ||
        w->disabled || WmMouseCaptured())
        return false;
    if ((kind == ACTIVATE_FIRST_SHOW || kind == ACTIVATE_SHELL_RESTORE) &&
        (w->owner || w->active || !(w->style & WS_TITLEBAR)))
        return false;
    if (kind == ACTIVATE_FIRST_SHOW) {
        if (!UmGuiWmFirstShowEligible(w, g_session)) return false;
    } else if (kind == ACTIVATE_SHELL_RESTORE) {
        if (!w->visible || !w->minimized ||
            (!UmGuiWmRestoreEligible(w, g_session) && !native_policy_window(w)))
            return false;
    } else if (!shown(w) || (!UmGuiWmSurfaceEligible(w, g_session) &&
                            (kind != ACTIVATE_SHELL_SHOWN || !native_policy_window(w)))) {
        return false;
    }
    const WND *active = WmActiveWindow();
    if (active && active->session != g_session) return false;
    *s = (NovaWmActivationState){
        .target = (UINT32)w->id, .active = active ? (UINT32)active->id : 0,
        .next_z = g_next_z, .count = WM_MAX_WINDOWS,
    };
    stack_snapshot(s->slots);
    if (kind == ACTIVATE_FIRST_SHOW)
        s->slots[w - g_windows].flags |= NOVA_WM_ACTIVATION_HIDDEN_TARGET;
    else if (kind == ACTIVATE_SHELL_RESTORE)
        s->slots[w - g_windows].flags |= NOVA_WM_ACTIVATION_RESTORE_TARGET;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        const WND *other = &g_windows[i];
        if (!g_used[i]) continue;
        if (other->session != g_session) {
            const WND *owner = other->owner ? by_id(other->owner) : NULL;
            if (owner && owner->session == g_session) return false;
            s->slots[i] = (NovaWmFocusSlot){0};
        } else if (shown(other) && (other->disabled || other->popup)) {
            return false;
        }
    }
    return true;
}

static bool activation_current(void)
{
    NovaWmActivationState state;
    return g_activation_waiter && g_geometry.token && ordinary_geometry() &&
           g_session == g_geometry.session &&
           activation_state(by_id((int)g_activation.target), g_activation_waiter->kind, &state) &&
           !memcmp(&state, &g_activation, sizeof(state));
}

static void complete_activation(const NovaWmActivationDecision *d)
{
    ActivationCompletion *waiter = g_activation_waiter;
    UINT64 token = g_geometry.token;
    WND *w = by_id((int)g_activation.target);
    bool same_session = g_session == g_geometry.session;
    bool first_show = waiter->kind == ACTIVATE_FIRST_SHOW;
    const char *tag = first_show ? "FIRST SHOW" :
                      waiter->kind == ACTIVATE_SHELL_RESTORE ? "SHELL RESTORE" : "ACTIVATION";
    clear_authority();
    if (w && same_session && d) {
        for (int i = 0; i < WM_MAX_WINDOWS; i++)
            if (g_used[i]) g_windows[i].active = false;
        for (UINT32 i = 0; i < d->count; i++) {
            const NovaWmActivationRaise *step = &d->raises[i];
            WND *raised = by_id((int)step->window);
            if (step->flags & NOVA_WM_ACTIVATION_SHOW) {
                raised->minimized = false;
                raised->visible = true;
            }
            raised->z = g_next_z++;
        }
        w->active = true;
        mark_dirty();
        kprintf("[WM %s] peer applied transaction %llu window %u raises %u\n",
                tag, (unsigned long long)token, d->target, d->count);
    } else if (w && same_session && !w->away) {
        if (first_show) WmShowWindow(w, true);
        if (!first_show || !w->no_activate) WmSetActive(w);
        kprintf("[WM %s] native fallback transaction %llu window %u\n",
                tag, (unsigned long long)token, (UINT32)w->id);
    }
    waiter->done = true;
    waitq_wake(&g_activation_done);
}

static bool offer_activation(WND *w, ActivationKind kind, ActivationCompletion *waiter)
{
    /* Explicit activation is an ordered observation of the whole stack. */
    WmGeometryFence(NULL);
    if (!ordinary_geometry()) return false;
    UINT64 epoch = UmWmGeometryRoleEpoch(g_session);
    if (!epoch || !activation_state(w, kind, &g_activation) || !WmActivationCanOffer(&g_activation) ||
        !WmGeometryTxnBegin(&g_geometry, g_session, epoch, WmAnimationTicks(), WM_ACTIVATION_TIMEOUT_TICKS))
        return false;

    *waiter = (ActivationCompletion){ .kind = kind };
    g_activation_waiter = waiter;
    UmWmGeometrySignal();
    return true;
}

bool WmTryClientActivation(WND *w, bool first_show)
{
    ActivationCompletion waiter;
    if (!offer_activation(w, first_show ? ACTIVATE_FIRST_SHOW : ACTIVATE_SHOWN, &waiter)) return false;
    UINT64 deadline = g_geometry.deadline;
    while (!waiter.done) {
        UINT32 wake = waitq_gen(&g_activation_done);
        UINT64 now = WmAnimationTicks();
        if (now >= deadline) {
            complete_activation(NULL);
            break;
        }
        DesktopUnlock();
        waitq_wait(&g_activation_done, wake, deadline - now);
        DesktopLock();
    }
    return true;
}

bool WmTryClientFocusActivation(WND *w)
{
    if (!w || w->owner || !(w->style & WS_TITLEBAR)) return false;
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        if (g_used[i] && g_windows[i].owner == w->id) return false;
    return WmTryClientActivation(w, false);
}

UINT64 WmActivationNotice(UINT32 session, UINT64 epoch)
{
    return !g_geometry.notified && WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) &&
           activation_current() ? g_geometry.token : 0;
}

bool WmActivationGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmActivationState *s)
{
    if (g_geometry.token != token || !WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) ||
        !activation_current())
        return false;
    *s = g_activation;
    return true;
}

bool WmActivationApplyDecision(UINT32 session, UINT64 epoch, UINT64 token, const NovaWmActivationDecision *d)
{
    if (g_geometry.token != token || !WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) ||
        !activation_current() || !WmActivationVerifyDecision(&g_activation, d))
        return false;
    complete_activation(d);
    return true;
}

static bool focus_source(const WND *w, bool requires_minimize, bool allow_native)
{
    return w && shown(w) && w->session == g_session && !w->away && !w->no_activate &&
           !w->popup && !w->owner && !w->disabled && WmActiveWindow() == w &&
           (!requires_minimize || WmFrameHasButton(w->style, w->fixed_size, HT_MIN)) &&
           (UmGuiWmSurfaceEligible(w, g_session) ||
            (allow_native && !WmMouseCaptured() && native_policy_window(w)));
}

static bool focus_state(const WND *source, bool requires_minimize, bool allow_native, NovaWmFocusState *s)
{
    if (!focus_source(source, requires_minimize, allow_native)) return false;
    *s = (NovaWmFocusState){ .source = (UINT32)source->id, .count = WM_MAX_WINDOWS };
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        const WND *w = &g_windows[i];
        if (!shown(w)) continue;
        /* Modal/owned and other-session windows keep native routing. */
        if (w->session != g_session || w->away || w->popup || w->owner || w->disabled ||
            (w->presents && !UmGuiWmSurfaceEligible(w, g_session)))
            return false;
        s->slots[i] = (NovaWmFocusSlot){
            .id = w->id, .z = w->z,
            .flags = WM_STACK_USED | WM_STACK_VISIBLE | (w->no_activate ? WM_STACK_NO_ACTIVATE : 0),
        };
    }
    return true;
}

static bool visibility_state(const WND *w, UINT32 action, bool allow_native, NovaWmVisibilityState *s)
{
    if (WmMouseCaptured()) return false;
    *s = (NovaWmVisibilityState){ .action = action };
    return focus_state(w, action != NOVA_WM_VISIBILITY_DESTROY_HIDE, allow_native, &s->focus);
}

static bool visibility_current(void)
{
    NovaWmVisibilityState state;
    return g_visibility_waiter && g_geometry.token && ordinary_geometry() &&
           g_session == g_geometry.session &&
           visibility_state(by_id((int)g_visibility.focus.source), g_visibility.action,
                            g_visibility_waiter->allow_native, &state) &&
           !memcmp(&state, &g_visibility, sizeof(state));
}

static void complete_visibility(const NovaWmVisibilityDecision *d)
{
    VisibilityCompletion *waiter = g_visibility_waiter;
    UINT64 token = g_geometry.token;
    WND *w = by_id((int)g_visibility.focus.source);
    UINT32 action = g_visibility.action;
    bool hide = action != NOVA_WM_VISIBILITY_MINIMIZE;
    bool same_session = g_session == g_geometry.session;
    clear_authority();
    if (w && same_session) {
        if (d) {
            WND *next = d->target ? by_id((int)d->target) : NULL;
            if (hide) {
                w->visible = false;
                if (next) WmSetActive(next);
                mark_dirty();
            } else {
                minimize_with_focus(w, next);
            }
        } else if (hide) {
            WmShowWindow(w, false);
        } else {
            WmMinimize(w);
        }
        if (hide && WmGetCapture() == w)
            WmSetCapture(NULL);
        kprintf("[WM VISIBILITY] %s transaction %llu window %u action %u\n",
                d ? "peer applied" : "native fallback", (unsigned long long)token, (UINT32)w->id, action);
    }
    waiter->done = true;
    waitq_wake(&g_visibility_done);
}

static bool offer_visibility(WND *w, UINT32 action, bool allow_native, VisibilityCompletion *waiter)
{
    WmGeometryFence(NULL);
    if (!ordinary_geometry() || !WmVisibilityActionValid(action))
        return false;
    UINT64 epoch = UmWmGeometryRoleEpoch(g_session);
    if (!epoch || !visibility_state(w, action, allow_native, &g_visibility) ||
        !WmGeometryTxnBegin(&g_geometry, g_session, epoch, WmAnimationTicks(), WM_VISIBILITY_TIMEOUT_TICKS))
        return false;

    *waiter = (VisibilityCompletion){ .allow_native = allow_native };
    g_visibility_waiter = waiter;
    UmWmGeometrySignal();
    return true;
}

bool WmTryClientVisibility(WND *w, UINT32 action)
{
    VisibilityCompletion waiter;
    if (!offer_visibility(w, action, false, &waiter)) return false;
    UINT64 deadline = g_geometry.deadline;
    while (!waiter.done) {
        UINT32 wake = waitq_gen(&g_visibility_done);
        UINT64 now = WmAnimationTicks();
        if (now >= deadline) {
            complete_visibility(NULL);
            break;
        }
        DesktopUnlock();
        waitq_wait(&g_visibility_done, wake, deadline - now);
        DesktopLock();
    }
    return true;
}

UINT64 WmVisibilityNotice(UINT32 session, UINT64 epoch)
{
    return !g_geometry.notified && WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) &&
           visibility_current() ? g_geometry.token : 0;
}

bool WmVisibilityGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmVisibilityState *s)
{
    if (g_geometry.token != token || !WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) ||
        !visibility_current())
        return false;
    *s = g_visibility;
    return true;
}

bool WmVisibilityApplyDecision(UINT32 session, UINT64 epoch, UINT64 token, const NovaWmVisibilityDecision *d)
{
    if (g_geometry.token != token || !WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) ||
        !visibility_current() || !WmVisibilityVerifyDecision(&g_visibility, d))
        return false;
    complete_visibility(d);
    return true;
}

static WND *pending_focus_source(void)
{
    if (!g_focus_pending || !g_geometry.token || !ordinary_geometry() || g_session != g_geometry.session)
        return NULL;
    WND *w = by_id((int)g_focus.source);
    return focus_source(w, true, true) ? w : NULL;
}

static bool focus_current(void)
{
    NovaWmFocusState state;
    return focus_state(pending_focus_source(), true, true, &state) && !memcmp(&state, &g_focus, sizeof(state));
}

static bool offer_focus(WND *w)
{
    if (!ordinary_geometry()) return false;
    UINT64 epoch = UmWmGeometryRoleEpoch(g_session);
    if (!epoch || g_geometry.token || !focus_state(w, true, true, &g_focus) ||
        !WmGeometryTxnBegin(&g_geometry, g_session, epoch, WmAnimationTicks(), WM_GEOMETRY_TIMEOUT_TICKS))
        return false;
    g_focus_pending = true;
    UmWmGeometrySignal();
    return true;
}

static void focus_fence(void)
{
    WND *w = pending_focus_source();
    UINT64 token = g_geometry.token;
    clear_authority();
    if (!w) return;
    WmMinimize(w);
    kprintf("[WM FOCUS] native fallback transaction %llu source %u\n",
            (unsigned long long)token, (UINT32)w->id);
}

void WmFocusFence(void)
{
    if (g_show_desktop_pending) complete_show_desktop(NULL);
    else if (g_click_source) complete_click(NULL);
    else if (g_capture_waiter) complete_capture(NULL);
    else if (g_visibility_waiter) complete_visibility(NULL);
    else if (g_activation_waiter) complete_activation(NULL);
    else if (g_focus_pending) focus_fence();
    else if (g_modal.source) modal_fence();
}

bool WmFocusGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmFocusState *state)
{
    if (!g_focus_pending || g_geometry.token != token ||
        !WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) || !focus_current())
        return false;
    *state = g_focus;
    return true;
}

UINT64 WmFocusNotice(UINT32 session, UINT64 epoch)
{
    if (!g_focus_pending || g_geometry.notified ||
        !WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) || !focus_current())
        return 0;
    return g_geometry.token;
}

bool WmFocusApplyDecision(UINT32 session, UINT64 epoch, UINT64 token, const NovaWmFocusDecision *d)
{
    if (!g_focus_pending || g_geometry.token != token ||
        !WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) ||
        !focus_current() || !WmFocusVerifyDecision(&g_focus, d))
        return false;
    WND *w = by_id((int)d->source), *next = d->target ? by_id((int)d->target) : NULL;
    clear_authority();
    minimize_with_focus(w, next);
    kprintf("[WM FOCUS] peer applied transaction %llu source %u target %u\n",
            (unsigned long long)token, d->source, d->target);
    return true;
}

bool WmPositionEligibleWindow(const WND *w)
{
    if (!w || !shown(w) || w->session != g_session || w->away || w->owner || w->popup || w->disabled ||
        w->maximized || w->snapped || WmMouseCaptured())
        return false;
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        if (shown(&g_windows[i]) && g_windows[i].owner == w->id) return false;
    return true;
}

static bool position_current(void)
{
    return g_position_call && g_geometry.token && ordinary_geometry() &&
           g_session == g_geometry.session && UmGuiWmPositionMatches(g_position_call, &g_position);
}

static bool complete_position(const NovaWmPositionDecision *d)
{
    struct UmGuiPositionCall *call = g_position_call;
    UINT64 token = g_geometry.token;
    UINT32 id = g_position.window;
    clear_authority();
    bool ok = UmGuiWmFinishPosition(call, d);
    if (ok)
        kprintf("[WM POSITION] %s transaction %llu window %u\n",
                d ? "peer applied" : "native fallback", (unsigned long long)token, id);
    return ok;
}

bool WmPositionOffer(struct UmGuiPositionCall *call, const NovaWmPositionState *s, UINT64 *deadline)
{
    if (g_geometry.token || !ordinary_geometry() || !WmPositionCanOffer(s)) return false;
    UINT64 epoch = UmWmGeometryRoleEpoch(g_session);
    if (!WmGeometryTxnBegin(&g_geometry, g_session, epoch, WmAnimationTicks(), WM_POSITION_TIMEOUT_TICKS))
        return false;
    g_position_call = call;
    g_position = *s;
    *deadline = g_geometry.deadline;
    UmWmGeometrySignal();
    return true;
}

bool WmPositionResolve(struct UmGuiPositionCall *call)
{
    if (!call || g_position_call != call) return false;
    complete_position(NULL);
    return true;
}

bool WmPositionGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmPositionState *s)
{
    if (g_geometry.token != token || !WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) ||
        !position_current())
        return false;
    *s = g_position;
    return true;
}

UINT64 WmPositionNotice(UINT32 session, UINT64 epoch)
{
    if (!g_position_call || g_geometry.notified ||
        !WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) || !position_current())
        return 0;
    return g_geometry.token;
}

bool WmPositionApplyDecision(UINT32 session, UINT64 epoch, UINT64 token, const NovaWmPositionDecision *d)
{
    if (g_geometry.token != token || !WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) ||
        !position_current() || !WmPositionVerifyDecision(&g_position, d))
        return false;
    return complete_position(d);
}

static NovaWmGeometryRect geometry_rect(GdiRect r)
{
    return (NovaWmGeometryRect){ r.x, r.y, r.w, r.h };
}

static bool geometry_state(const WND *w, UINT32 kind, int x, int y, NovaWmGeometryState *s)
{
    if (g_click_source || g_capture_waiter || !w || w->away || w->popup || w->disabled || w->no_activate || !w->active ||
        !tileable(w) || !(w->style & WS_TITLEBAR))
        return false;
    if (!UmGuiWmSurfaceEligible(w, g_session)) {
        bool motion = kind == NOVA_WM_GEOMETRY_DRAG_SAMPLE || kind == NOVA_WM_GEOMETRY_RESIZE_SAMPLE;
        if (!shown(w) || !native_policy_window(w) ||
            (motion ? g_grab || g_capture || g_rcapture || g_press : WmMouseCaptured()))
            return false;
    }
    *s = (NovaWmGeometryState){
        .window = (UINT32)w->id, .kind = kind,
        .flags = (w->maximized ? NOVA_WM_GEOMETRY_MAXIMIZED : 0) |
                 (w->snapped ? NOVA_WM_GEOMETRY_SNAPPED : 0),
        .frame = geometry_rect(w->frame), .restore = geometry_rect(w->restore),
        .x = x, .y = y,
    };
    GdiRect basis = w->frame;
    if (kind == NOVA_WM_GEOMETRY_DRAG_SAMPLE) {
        if (g_drag != w) return false;
        basis = RECT(x, y, 1, 1);
        s->anchor_x = g_drag_dx;
        s->anchor_y = g_drag_dy;
    } else if (kind == NOVA_WM_GEOMETRY_RESIZE_SAMPLE) {
        if (g_resize != w) return false;
        basis = g_resize_start;
        s->start = geometry_rect(basis);
        s->edges = g_resize_edges;
        s->anchor_x = g_resize_x;
        s->anchor_y = g_resize_y;
    } else if (kind >= NOVA_WM_GEOMETRY_SNAP_LEFT && kind <= NOVA_WM_GEOMETRY_SNAP_DOWN) {
        GdiRect r = w->restore;
        s->start = geometry_rect(WmWorkAreaFor(RECT(r.x, r.y, r.w, WmFrameCaptionHeight())));
    } else if (w->maximized) {
        basis = RECT(w->restore.x, w->restore.y, w->restore.w, WmFrameCaptionHeight());
    }
    s->work = geometry_rect(WmWorkAreaFor(basis));
    return true;
}

static WND *geometry_current(void)
{
    if (!g_geometry.token || !ordinary_geometry() || g_session != g_geometry.session) return NULL;
    WND *w = by_id((int)g_geometry.state.window);
    const NovaWmGeometryState *old = &g_geometry.state;
    NovaWmGeometryState state;
    return geometry_state(w, old->kind, old->x, old->y, &state) &&
           WmGeometryTxnSameState(&g_geometry, g_session, &state) ? w : NULL;
}

static void commit_geometry(WND *w, const NovaWmGeometryDecision *d, NovaWmGeometryRect work)
{
    bool motion = d->action == NOVA_WM_GEOMETRY_MOVE || d->action == NOVA_WM_GEOMETRY_RESIZE;
    GdiRect old_frame = painted_rect(w), old_preview = WmSnapPreview();
    if (d->action == NOVA_WM_GEOMETRY_MOVE) {
        g_snap_work = RECT(work.x, work.y, work.w, work.h);
        g_snap_zone = d->snap;
    } else if (d->action != NOVA_WM_GEOMETRY_RESIZE) {
        if (!w->maximized && !w->snapped) w->restore = w->frame;
        w->maximized = d->action == NOVA_WM_GEOMETRY_MAXIMIZE;
        w->snapped = d->action == NOVA_WM_GEOMETRY_TILE;
    }
    w->frame = RECT(d->frame.x, d->frame.y, d->frame.w, d->frame.h);
    if (motion) dirty_motion(w, old_frame, old_preview);
    else mark_dirty();
}

void WmGeometryFence(const WND *only)
{
    if (g_show_desktop_pending) {
        complete_show_desktop(NULL);
        return;
    }
    if (g_click_source) {
        complete_click(NULL);
        return;
    }
    if (g_capture_waiter) {
        complete_capture(NULL);
        return;
    }
    if (g_visibility_waiter) {
        complete_visibility(NULL);
        return;
    }
    if (g_activation_waiter) {
        complete_activation(NULL);
        return;
    }
    if (g_position_call) {
        if (!only || (UINT32)only->id == g_position.window) complete_position(NULL);
        return;
    }
    if (g_focus_pending) {
        focus_fence();
        return;
    }
    if (g_modal.source) {
        modal_fence();
        return;
    }
    if (!g_geometry.token || (only && (UINT32)only->id != g_geometry.state.window)) return;
    WND *w = geometry_current();
    UINT64 token = g_geometry.token;
    NovaWmGeometryState state = g_geometry.state;
    clear_authority();
    if (!w) return;
    if (state.kind == NOVA_WM_GEOMETRY_CAPTION) {
        WmToggleMaximize(w);
        kprintf("[WM GEOMETRY] native fallback transaction %llu window %u\n",
                (unsigned long long)token, (UINT32)w->id);
        return;
    }
    NovaWmGeometryDecision d;
    if (WmGeometryDecide(&state, &d)) {
        commit_geometry(w, &d, state.work);
        if (!g_motion_fallback_logged) {
            g_motion_fallback_logged = true;
            kprintf("[WM GEOMETRY] native motion fallback transaction %llu window %u action %u\n",
                    (unsigned long long)token, d.window, d.action);
        }
    }
}

void WmGeometryMaintain(void)
{
    if (!g_geometry.token) return;
    UINT64 epoch = UmWmGeometryRoleEpoch(g_session);
    if (g_show_desktop_pending) {
        NovaWmShowDesktopState state;
        if (!WmGeometryTxnLive(&g_geometry, g_session, epoch, WmAnimationTicks()) ||
            !show_desktop_current(&state))
            complete_show_desktop(NULL);
        return;
    }
    if (g_click_source) {
        NovaWmClickState state;
        if (!click_current(&state) || !WmGeometryTxnLive(&g_geometry, g_session, epoch, WmAnimationTicks()))
            complete_click(NULL);
        return;
    }
    if (g_capture_waiter) {
        if (!capture_current() || !WmGeometryTxnLive(&g_geometry, g_session, epoch, WmAnimationTicks()))
            complete_capture(NULL);
        return;
    }
    if (g_visibility_waiter && !visibility_current()) {
        complete_visibility(NULL);
        return;
    }
    if (g_activation_waiter && !activation_current()) {
        complete_activation(NULL);
        return;
    }
    if (g_position_call && !position_current()) {
        complete_position(NULL);
        return;
    }
    if (g_modal.source) {
        NovaWmModalState state;
        if (!WmGeometryTxnLive(&g_geometry, g_session, epoch, WmAnimationTicks()) || !modal_current(&state))
            modal_fence();
        return;
    }
    if (!g_visibility_waiter && !g_activation_waiter && !g_position_call &&
        (g_focus_pending ? !focus_current() : !geometry_current())) {
        if (g_focus_pending) focus_fence();
        else clear_authority();
        return;
    }
    if (!WmGeometryTxnLive(&g_geometry, g_session, epoch, WmAnimationTicks()))
        WmGeometryFence(NULL);
}

static bool offer_geometry(WND *w, UINT32 kind, int x, int y)
{
    if (!ordinary_geometry()) return false;
    UINT64 epoch = UmWmGeometryRoleEpoch(g_session);
    if (!epoch) return false;
    NovaWmGeometryState state;
    if (!geometry_state(w, kind, x, y, &state) ||
        !WmGeometryTxnOffer(&g_geometry, &state, g_session, epoch, WmAnimationTicks()))
        return false;
    UmWmGeometrySignal();
    return true;
}

bool WmGeometryGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmGeometryState *s)
{
    if (g_focus_pending || g_position_call || g_activation_waiter || g_visibility_waiter || g_modal.source ||
        g_show_desktop_pending || g_geometry.token != token || !WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) ||
        !geometry_current())
        return false;
    *s = g_geometry.state;
    return true;
}

UINT64 WmGeometryNotice(UINT32 session, UINT64 epoch)
{
    NovaWmGeometryState state;
    return !g_geometry.notified && WmGeometryGetIntent(session, epoch, g_geometry.token, &state) ?
           g_geometry.token : 0;
}

void WmGeometryMarkNotice(UINT64 token)
{
    if (token && g_geometry.token == token) g_geometry.notified = true;
}

bool WmGeometryApplyDecision(UINT32 session, UINT64 epoch, UINT64 token,
                             const NovaWmGeometryDecision *d)
{
    if (g_focus_pending || g_position_call || g_activation_waiter || g_visibility_waiter || g_modal.source ||
        g_show_desktop_pending || g_geometry.token != token || !WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()))
        return false;
    WND *w = geometry_current();
    if (!w || !WmGeometryVerifyDecision(&g_geometry.state, d)) return false;

    NovaWmGeometryState state = g_geometry.state;
    clear_authority();
    commit_geometry(w, d, state.work);
    bool discrete = state.kind == NOVA_WM_GEOMETRY_CAPTION ||
                    (state.kind >= NOVA_WM_GEOMETRY_SNAP_LEFT && state.kind <= NOVA_WM_GEOMETRY_SNAP_DOWN);
    if (discrete || !g_motion_peer_logged) {
        if (!discrete) g_motion_peer_logged = true;
        kprintf("[WM GEOMETRY] peer applied transaction %llu window %u action %u\n",
                (unsigned long long)token, d->window, d->action);
    }
    return true;
}
#endif

void WmSnapKey(WND *w, unsigned scan)
{
    if (!w) return;
#ifdef NOVA_WM_SCENE_TEST
    WmGeometryFence(NULL);
    UINT32 kind;
    switch (scan) {
        case KEY_LEFT: kind = NOVA_WM_GEOMETRY_SNAP_LEFT; break;
        case KEY_RIGHT: kind = NOVA_WM_GEOMETRY_SNAP_RIGHT; break;
        case KEY_UP: kind = NOVA_WM_GEOMETRY_SNAP_UP; break;
        case KEY_DOWN: kind = NOVA_WM_GEOMETRY_SNAP_DOWN; break;
        default: return;
    }
    if ((scan != KEY_DOWN || w->maximized || w->snapped) && offer_geometry(w, kind, 0, 0))
        return;
#endif
    switch (scan) {
        case KEY_LEFT:
            WmSnap(w, w->snapped && w->frame.x > WmWorkAreaFor(w->frame).x ? WM_SNAP_RESTORE : WM_SNAP_LEFT);
            break;
        case KEY_RIGHT:
            WmSnap(w, w->snapped && w->frame.x == WmWorkAreaFor(w->frame).x ? WM_SNAP_RESTORE : WM_SNAP_RIGHT);
            break;
        case KEY_UP:
            WmSnap(w, WM_SNAP_MAX);
            break;
        case KEY_DOWN:
            if (w->maximized || w->snapped) WmSnap(w, WM_SNAP_RESTORE);
            else if (w->style & WS_MINMAXBTN) {
#ifdef NOVA_WM_SCENE_TEST
                if (native_policy_window(w)) WmShellMinimize(w);
                else
#endif
                    WmMinimize(w);
            }
            break;
    }
}

static void caption_maximize(WND *w)
{
#ifdef NOVA_WM_SCENE_TEST
    if (offer_geometry(w, NOVA_WM_GEOMETRY_CAPTION, 0, 0)) return;
#endif
    WmToggleMaximize(w);
}

#ifdef NOVA_WM_SCENE_TEST
static bool can_delegate_caption_double_click(const WND *w)
{
    if (w->owner || WmMouseCaptured()) return false;
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        if (g_used[i] && g_windows[i].owner == w->id) return false;
    return true;
}
#endif

static void caption_minimize(WND *w)
{
#ifdef NOVA_WM_SCENE_TEST
    if (offer_focus(w)) return;
#endif
    WmMinimize(w);
}

int WmListWindows(WND **out, int max)
{
    WND *all[WM_MAX_WINDOWS];
    int n = 0;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        WND *w = &g_windows[i];
        if (!g_used[i] || !w->visible || w->popup || w->owner || w->desktop_surface) continue;   /* the dock and Alt+Tab list top windows */
        int j = n++;
        while (j > 0 && all[j - 1]->z < w->z) { all[j] = all[j - 1]; j--; }
        all[j] = w;
    }
    if (n > max) n = max;
    for (int i = 0; i < n; i++) out[i] = all[i];
    return n;
}

/* Win+D: windows minimized by the last "show desktop", by id */
static int g_desk_ids[WM_MAX_WINDOWS];
static int g_desk_n;
#ifdef NOVA_WM_SCENE_TEST
static UINT32 g_desk_history_session;
static NovaWmShowDesktopState g_show_desktop;
#endif

void WmShellActivate(WND *w)
{
#ifdef NOVA_WM_SCENE_TEST
    static ActivationCompletion completion;
    ActivationKind kind = w && w->minimized ? ACTIVATE_SHELL_RESTORE : ACTIVATE_SHELL_SHOWN;
    if (offer_activation(w, kind, &completion)) return;
#endif
    WmSetActive(w);
}

void WmShellMinimize(WND *w)
{
#ifdef NOVA_WM_SCENE_TEST
    static VisibilityCompletion completion;
    if (offer_visibility(w, NOVA_WM_VISIBILITY_MINIMIZE, true, &completion)) return;
#endif
    WmMinimize(w);
}

static void show_desktop_native(void)
{
#ifdef NOVA_WM_SCENE_TEST
    g_desk_history_session = 0;
#endif
    bool any = false;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) if (!g_windows[i].desktop_surface && shown(&g_windows[i])) any = true;
    if (any) {
        WND *order[WM_MAX_WINDOWS];
        int n = WmListWindows(order, WM_MAX_WINDOWS);
        g_desk_n = 0;
        for (int i = n - 1; i >= 0; i--) {      /* bottom first, so restore keeps the order */
            if (!shown(order[i])) continue;
            g_desk_ids[g_desk_n++] = order[i]->id;
            order[i]->minimized = true;
            order[i]->active = false;
        }
    } else {
        for (int k = 0; k < g_desk_n; k++)
            for (int i = 0; i < WM_MAX_WINDOWS; i++)
                if (g_used[i] && g_windows[i].id == g_desk_ids[k]) WmSetActive(&g_windows[i]);
        g_desk_n = 0;
    }
    mark_dirty();
}

#ifdef NOVA_WM_SCENE_TEST
_Static_assert(WM_MAX_WINDOWS <= 64, "Show desktop live history mask");

static bool show_desktop_window(const WND *w)
{
    if (w->session != g_session || w->away || w->popup || w->owner || w->disabled || w->no_activate)
        return false;
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        if (g_used[i] && g_windows[i].owner == w->id) return false;
    return true;
}

static bool show_desktop_state(NovaWmShowDesktopState *s)
{
    if (!ordinary_geometry() || UmScanoutProtecting() || WmMouseCaptured() || !WmCanExportSceneFrames(g_session))
        return false;
    *s = (NovaWmShowDesktopState){0};
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        const WND *w = &g_windows[i];
        if (!shown(w) || w->desktop_surface) continue;
        if (!show_desktop_window(w)) return false;
        s->shown[s->shown_count++] = (NovaWmDesktopWindow){ (UINT32)w->id, w->z };
    }
    if (s->shown_count) return true;
    if (!g_desk_n || g_desk_history_session != g_session) return false;

    s->saved_count = (UINT32)g_desk_n;
    for (int i = 0; i < g_desk_n; i++) {
        s->saved[i] = (UINT32)g_desk_ids[i];
        const WND *w = by_id(g_desk_ids[i]);
        if (!w) continue;
        if (!show_desktop_window(w) || !w->visible || !w->minimized) return false;
        s->live_saved |= UINT64_C(1) << i;
    }
    return true;
}

static bool show_desktop_current(NovaWmShowDesktopState *state)
{
    return g_show_desktop_pending && g_session == g_geometry.session && show_desktop_state(state) &&
           !memcmp(state, &g_show_desktop, sizeof(*state));
}

static void complete_show_desktop(const NovaWmShowDesktopDecision *d)
{
    bool ordinary = g_session == g_geometry.session && ordinary_geometry() && !UmScanoutProtecting();
    UINT64 token = g_geometry.token;
    clear_authority();
    if (!ordinary) return;
    if (!d) {
        show_desktop_native();
        kprintf("[WM SHOW DESKTOP] native fallback transaction %llu\n", (unsigned long long)token);
        return;
    }

    g_desk_n = 0;
    g_desk_history_session = 0;
    if (d->action == NOVA_WM_SHOW_DESKTOP_HIDE) {
        g_desk_history_session = g_session;
        for (unsigned i = 0; i < d->count; i++) {
            WND *w = by_id((int)d->ids[i]);
            g_desk_ids[g_desk_n++] = w->id;
            w->minimized = true;
            w->active = false;
        }
    } else {
        for (unsigned i = 0; i < d->count; i++)
            WmSetActive(by_id((int)d->ids[i]));
    }
    mark_dirty();
    kprintf("[WM SHOW DESKTOP] peer applied transaction %llu action %u windows %u\n",
            (unsigned long long)token, d->action, d->count);
}

bool WmShowDesktopGetIntent(UINT32 session, UINT64 epoch, UINT64 token, NovaWmShowDesktopState *state)
{
    return token == g_geometry.token &&
           WmGeometryTxnLive(&g_geometry, session, epoch, WmAnimationTicks()) && show_desktop_current(state);
}

UINT64 WmShowDesktopNotice(UINT32 session, UINT64 epoch)
{
    NovaWmShowDesktopState state;
    return !g_geometry.notified && WmShowDesktopGetIntent(session, epoch, g_geometry.token, &state)
         ? g_geometry.token : 0;
}

bool WmShowDesktopApplyDecision(UINT32 session, UINT64 epoch, UINT64 token,
                                const NovaWmShowDesktopDecision *decision)
{
    NovaWmShowDesktopState state;
    NovaWmShowDesktopDecision expected;
    if (!WmShowDesktopGetIntent(session, epoch, token, &state) ||
        !WmShowDesktopDecide(&state, &expected) || memcmp(decision, &expected, sizeof(expected)))
        return false;
    complete_show_desktop(decision);
    return true;
}
#endif

void WmShowDesktopToggle(void)
{
    WmGeometryFence(NULL);
#ifdef NOVA_WM_SCENE_TEST
    UINT64 epoch = UmWmGeometryRoleEpoch(g_session);
    if (epoch && !g_geometry.token && show_desktop_state(&g_show_desktop) &&
        WmGeometryTxnBegin(&g_geometry, g_session, epoch, WmAnimationTicks(), WM_GEOMETRY_TIMEOUT_TICKS)) {
        g_show_desktop_pending = true;
        UmWmGeometrySignal();
        return;
    }
#endif
    show_desktop_native();
}

GdiRect WmClientRect(const WND *w)
{
    GdiRect r = w->frame;
    int top = (w->style & WS_TITLEBAR) ? WmFrameCaptionHeight() : 0;
    int b   = (w->style & WS_BORDER) && !w->maximized ? 1 : 0;
    return RECT(r.x + b, r.y + top, r.w - 2 * b, r.h - top - b);
}

WND *WmFindApp(int app)
{
    WND *best = NULL;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        WND *w = &g_windows[i];
        if (!g_used[i] || w->app != app || w->away) continue;
        if (!best || w->z > best->z) best = w;
    }
    return best;
}

/* -----------------------------------------------------------------------
 * Sign-ins (fast user switching)
 * ----------------------------------------------------------------------- */
#define SESSION_SLOTS 8
static struct { UINT32 rid; int active; } g_sess_focus[SESSION_SLOTS];   /* the focus each had when put away */

UINT32 WmSession(void) { return g_session; }

void WmSetSession(UINT32 rid)
{
    if (!rid) return;
    UINT32 old = g_session;
    if (old == rid) return;
#ifdef NOVA_WM_SCENE_TEST
    if (g_show_desktop_pending) clear_authority();
    else if (g_click_source) complete_click(NULL);
    else if (g_capture_waiter) complete_capture(NULL);
    else if (g_visibility_waiter) complete_visibility(NULL);
    else if (g_activation_waiter) complete_activation(NULL);
    else if (g_position_call) complete_position(NULL);
    else clear_authority();
#endif
    if (!old) {                             /* the first sign-in: what is up already is its */
        g_session = rid;
        for (int i = 0; i < WM_MAX_WINDOWS; i++) if (g_used[i] && g_windows[i].session) g_windows[i].session = rid;
        return;
    }
    WND *act = WmActiveWindow();
    if (old) {
        int slot = -1;
        for (int i = 0; i < SESSION_SLOTS && slot < 0; i++) if (g_sess_focus[i].rid == old) slot = i;
        for (int i = 0; i < SESSION_SLOTS && slot < 0; i++) if (!g_sess_focus[i].rid) slot = i;
        if (slot >= 0) { g_sess_focus[slot].rid = old; g_sess_focus[slot].active = act ? act->id : 0; }
    }
    g_session = rid;
    g_drag = g_resize = g_capture = g_press = g_hover = g_grab = g_rcapture = g_hover_client = NULL;
    int shown_n = 0, away_n = 0, focus = 0;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        WND *w = &g_windows[i];
        if (!g_used[i] || !w->session) continue;
        if (w->session != rid && !w->away) {
            w->away = true;
            w->away_shown = w->visible;
            w->visible = false;
            w->active = false;
            away_n++;
        } else if (w->session == rid && w->away) {
            w->away = false;
            w->visible = w->away_shown;
            shown_n++;
        }
    }
    for (int i = 0; i < SESSION_SLOTS; i++)
        if (g_sess_focus[i].rid == rid) { focus = g_sess_focus[i].active; g_sess_focus[i].rid = 0; }
    WmStackSlot slots[WM_MAX_WINDOWS];
    stack_snapshot(slots);
    WND *f = stack_window(WmStackRestoreFocus(slots, WM_MAX_WINDOWS, focus));
    if (f) WmSetActive(f);
    else for (int i = 0; i < WM_MAX_WINDOWS; i++) if (g_used[i]) g_windows[i].active = false;
    if (old) kprintf("[WM] Sign-in %u on the screen: %d windows back, %d put away\n", rid, shown_n, away_n);
    mark_dirty();
}

void WmCloseSession(UINT32 rid)
{
    for (int i = 0; i < WM_MAX_WINDOWS && rid; i++) {
        WND *w = &g_windows[i];
        if (g_used[i] && w->session == rid && !w->presents) WmDestroyWindow(w);   /* (programs' windows: UmEndSession) */
    }
    for (int i = 0; i < SESSION_SLOTS; i++) if (g_sess_focus[i].rid == rid) g_sess_focus[i].rid = 0;
}

int WmWindowCount(void)
{
    int n = 0;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) if (g_used[i]) n++;
    return n;
}

void WmSetDesktop(WmLayerFn background, WmLayerFn overlay, WmLayerFn secure_overlay)
{
    g_background = background;
    g_overlay    = overlay;
    g_secure_overlay = secure_overlay;
    WmInvalidateBackground();
}

/* -----------------------------------------------------------------------
 * Hit testing
 * ----------------------------------------------------------------------- */
static WND *hit(int x, int y, int *part)
{
    WND *best = NULL;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        WND *w = &g_windows[i];
        if (!shown(w)) continue;
        GdiRect bounds = WmFrameHitBounds(w->frame, w->style, w->fixed_size, w->maximized);
        if (!pt_in(bounds, x, y)) continue;
        if (!best || zkey(w) > zkey(best)) best = w;
    }
    *part = HT_NONE;
    g_hit_edges = 0;
    if (best) {
        WmFrameMetrics metrics = WmFrameGetMetrics();
        *part = WmFrameHitPartWithMetrics(best->frame, best->style, best->fixed_size,
                                          best->maximized, x, y, &g_hit_edges, &metrics);
    }
    return best;
}

WND *WmWindowAt(int x, int y, bool *caption)
{
    int part;
    WND *w = hit(x, y, &part);
    if (caption) *caption = w && part != HT_CLIENT && part != HT_RESIZE;
    return w;
}

WND *WmWindowById(int id)
{
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        if (g_used[i] && g_windows[i].id == id) return &g_windows[i];
    return NULL;
}

WmWindowRef WmReferenceWindow(const WND *w)
{
    return (WmWindowRef){ .slot = (unsigned)(w - g_windows), .id = w->id };
}

WND *WmResolveWindow(WmWindowRef ref)
{
    if (ref.slot >= WM_MAX_WINDOWS || !ref.id || !g_used[ref.slot] ||
        g_windows[ref.slot].id != ref.id)
        return NULL;
    return &g_windows[ref.slot];
}

bool WmPresentClientRect(WmWindowRef ref, GdiRect *rect)
{
    const WND *w = WmResolveWindow(ref);
    if (!w) return false;
    *rect = WmClientRect(w);
    return true;
}

/* -----------------------------------------------------------------------
 * Input routing
 * ----------------------------------------------------------------------- */
static void to_client(WND *w, WmMouseMsg msg, int x, int y)
{
    if (!w->on_mouse) return;
    GdiRect c = WmClientRect(w);
    w->on_mouse(w, msg, x - c.x, y - c.y);
    if (!w->presents) dirty_window(w);
}

static void client_press(WND *w, WmMouseMsg msg, int x, int y)
{
    if (!w->no_activate && (!w->active || topmost() != w)) WmSetActive(w);
    g_capture = w;
    to_client(w, msg, x, y);
    mark_dirty();
}

/* Clamp to the work area of the monitor the title bar is on. */
static void clamp_to_work(WND *w)
{
    GdiRect f = w->frame;
    GdiRect work = WmWorkAreaFor(RECT(f.x, f.y, f.w, WmFrameCaptionHeight()));
    w->frame = WmGeometryClampTitleForHeight(f, work, WmFrameCaptionHeight());
}

bool WmMouseButton(int x, int y, WmMouseMsg msg, bool delegate)
{
    WmGeometryFence(NULL);
#ifndef NOVA_WM_SCENE_TEST
    (void)delegate;
#endif
    if (g_grab) {                               /* everything to the capturing window */
        to_client(g_grab, msg, x, y);
        return true;
    }
    if (msg == WM_MOUSE_UP) {
        if (g_drag) {
            if (g_snap_zone && tileable(g_drag)) snap_in(g_drag, g_snap_zone, g_snap_work);
            g_drag = NULL;
            g_snap_zone = 0;
            mark_dirty();
            return true;
        }
        if (g_resize) { g_resize = NULL; return true; }
        if (g_press) {
            WND *p = g_press;
            int pp = g_press_part;
            g_press = NULL;
            mark_dirty();
#ifdef NOVA_WM_SCENE_TEST
            if (pp == HT_CLOSE && delegate && g_close_arm_physical &&
                offer_click(p, x, y, NOVA_WM_CLICK_CLOSE_RELEASE))
                return true;
#endif
            int part;
            WND *w = hit(x, y, &part);
            if (w == p && part == pp) {
                if (pp == HT_CLOSE)      WmRequestClose(p);
                else if (pp == HT_MAX)   caption_maximize(p);
                else if (pp == HT_MIN)   caption_minimize(p);
            }
            return true;
        }
        if (g_capture) {
            WND *c = g_capture;
            g_capture = NULL;
            to_client(c, WM_MOUSE_UP, x, y);
            return true;
        }
        int part;
        return hit(x, y, &part) != NULL;
    }

    /* Press or double-click */
    int part;
    WND *w = hit(x, y, &part);
    if (!w) return false;
    if (w->disabled) {                          /* a modal dialog is up: bring it forward */
#ifdef NOVA_WM_SCENE_TEST
        if (delegate && msg == WM_MOUSE_DOWN && offer_modal_press(w)) return true;
#endif
        WND *t = input_target(w);
        if (t) WmSetActive(t);
        mark_dirty();
        return true;
    }
    if (part == HT_CLIENT) {
#ifdef NOVA_WM_SCENE_TEST
        if (delegate && msg == WM_MOUSE_DOWN && offer_click(w, x, y, NOVA_WM_CLICK_LEFT)) return true;
#endif
        client_press(w, msg, x, y);
        return true;
    }
    if (!w->no_activate && (!w->active || topmost() != w)) WmSetActive(w);

    switch (part) {
    case HT_CAPTION:
        if (msg == WM_MOUSE_DBLCLK && tileable(w)) {
#ifdef NOVA_WM_SCENE_TEST
            if (delegate && can_delegate_caption_double_click(w)) caption_maximize(w);
            else
#endif
                WmToggleMaximize(w);
            break;
        }
        if (w->maximized || w->snapped) {
            w->maximized = w->snapped = false;
            w->frame = WmGeometryRestoreDrag(w->frame, w->restore, x);
        }
#ifdef NOVA_WM_SCENE_TEST
        g_motion_peer_logged = g_motion_fallback_logged = false;
#endif
        g_drag    = w;
        g_drag_dx = x - w->frame.x;
        g_drag_dy = y - w->frame.y;
        g_snap_zone = 0;
        break;
    case HT_RESIZE:
#ifdef NOVA_WM_SCENE_TEST
        g_motion_peer_logged = g_motion_fallback_logged = false;
#endif
        g_resize = w;
        g_resize_edges = g_hit_edges;
        g_resize_start = w->frame;
        g_resize_x = x;
        g_resize_y = y;
        w->snapped = false;                 /* a resized tile is a normal window */
        break;
    case HT_MIN: case HT_MAX: case HT_CLOSE:
        g_press = w;
        g_press_part = part;
#ifdef NOVA_WM_SCENE_TEST
        g_close_arm_physical = delegate && msg == WM_MOUSE_DOWN && part == HT_CLOSE;
#endif
        break;
    }
    mark_dirty();
    return true;
}

static void mouse_move(int x, int y, bool delegate)
{
    WmGeometryFence(NULL);
#ifndef NOVA_WM_SCENE_TEST
    (void)delegate;
#endif
    if (g_drag) {
#ifdef NOVA_WM_SCENE_TEST
        if (delegate && offer_geometry(g_drag, NOVA_WM_GEOMETRY_DRAG_SAMPLE, x, y)) return;
#endif
        /* The window goes with the pointer onto whichever monitor it is on */
        GdiRect a = work_at(x, y);
        WmDragGeometry drag = WmGeometryDragForHeight(g_drag->frame, a, x, y,
                                             g_drag_dx, g_drag_dy, tileable(g_drag), WmFrameCaptionHeight());
        GdiRect old_frame = painted_rect(g_drag), old_preview = WmSnapPreview();
        g_drag->frame = drag.frame;
        g_snap_work = a;
        g_snap_zone = drag.snap;
        dirty_motion(g_drag, old_frame, old_preview);
        return;
    }
    if (g_resize) {
#ifdef NOVA_WM_SCENE_TEST
        if (delegate && offer_geometry(g_resize, NOVA_WM_GEOMETRY_RESIZE_SAMPLE, x, y)) return;
#endif
        GdiRect work = WmWorkAreaFor(g_resize_start);
        GdiRect old_frame = painted_rect(g_resize);
        g_resize->frame = WmGeometryResize(g_resize_start, work, g_resize_edges,
                                           x - g_resize_x, y - g_resize_y);
        dirty_motion(g_resize, old_frame, RECT(0, 0, 0, 0));
        return;
    }
    if (g_grab) { to_client(g_grab, WM_MOUSE_MOVE, x, y); return; }
    if (g_capture) to_client(g_capture, WM_MOUSE_MOVE, x, y);
    else if (g_rcapture) to_client(g_rcapture, WM_MOUSE_MOVE, x, y);

    /* Caption-button hover highlight */
    int part;
    WND *w = hit(x, y, &part);
    /* windows that follow the pointer (buttons light up, menus track) */
    WND *hc = w && part == HT_CLIENT && w->hover && !w->disabled ? w : NULL;
    if (hc != g_hover_client) {
        if (g_hover_client && g_hover_client->on_mouse && !g_capture) g_hover_client->on_mouse(g_hover_client, WM_MOUSE_LEAVE, 0, 0);
        g_hover_client = hc;
    }
    if (hc && !g_capture && !g_rcapture) to_client(hc, WM_MOUSE_MOVE, x, y);
    if (part != HT_MIN && part != HT_MAX && part != HT_CLOSE) { w = NULL; part = HT_NONE; }
    if (w != g_hover || part != g_hover_part) {
        g_hover = w;
        g_hover_part = part;
        mark_dirty();
    }
}

void WmMouseMove(int x, int y) { mouse_move(x, y, false); }

void WmMouseMovePhysical(int x, int y, bool delegate_geometry)
{
    mouse_move(x, y, delegate_geometry);
}

bool WmMouseCaptured(void) { return g_drag || g_resize || g_capture || g_press || g_grab || g_rcapture; }

static void client_other_press(WND *w, WmMouseMsg msg, int x, int y)
{
    if (!w->no_activate && (!w->active || topmost() != w)) WmSetActive(w);
    g_rcapture = w;
    to_client(w, msg, x, y);
}

static bool mouse_other(int x, int y, WmMouseMsg msg, int dz, bool delegate_right)
{
    WmGeometryFence(NULL);
#ifndef NOVA_WM_SCENE_TEST
    (void)delegate_right;
#endif
    g_wheel = dz;
    if (g_grab) { to_client(g_grab, msg, x, y); return true; }
    if ((msg == WM_MOUSE_RUP || msg == WM_MOUSE_MUP) && g_rcapture) {
        WND *c = g_rcapture;
        g_rcapture = NULL;
        to_client(c, msg, x, y);
        return true;
    }
    int part;
    WND *w = hit(x, y, &part);
    if (!w || part != HT_CLIENT || !w->rbutton) return false;
    if (w->disabled) {
        if (msg != WM_MOUSE_WHEEL && msg != WM_MOUSE_HWHEEL) { WND *t = input_target(w); if (t) WmSetActive(t); }
        return true;
    }
    if (msg == WM_MOUSE_RDOWN || msg == WM_MOUSE_MDOWN) {
#ifdef NOVA_WM_SCENE_TEST
        if (delegate_right && msg == WM_MOUSE_RDOWN &&
            offer_click(w, x, y, NOVA_WM_CLICK_RIGHT))
            return true;
#endif
        client_other_press(w, msg, x, y);
    } else {
        to_client(w, msg, x, y);
    }
    return true;
}

bool WmMouseOther(int x, int y, WmMouseMsg msg, int dz)
{
    return mouse_other(x, y, msg, dz, false);
}

bool WmMouseRightPress(int x, int y, bool delegate)
{
    return mouse_other(x, y, WM_MOUSE_RDOWN, 0, delegate);
}

static void cursor_animate(void);

void WmTick(void)
{
    cursor_animate();
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        WND *w = &g_windows[i];
        if (!g_used[i] || !w->on_tick) continue;
        bool files = !w->tick_lock_free;
        if (files) FsLock();
        if (w->on_tick(w)) dirty_window(w);
        if (files) FsUnlock();
    }
}

bool WmKey(const KeyEvent *k)
{
    if (!k) return false;
    WmGeometryFence(NULL);
    WND *w = WmActiveWindow();
    if (!w) return false;
    if (w->disabled) { WND *t = input_target(w); if (t && t != w) WmSetActive(t); return true; }
    if (!k->pressed) {
        /* only windows that track held keys (program windows) see releases */
        if (!w->key_releases || !w->on_key) return false;
        w->on_key(w, k);
        return true;
    }
    if (k->alt && !k->extended && k->scancode == KEY_F4) {
        WmRequestClose(w);
        return true;
    }
    if (w->on_key) {
        w->on_key(w, k);
        if (!w->presents) dirty_window(w);
    }
    return true;
}

/* -----------------------------------------------------------------------
 * Frame drawing
 * ----------------------------------------------------------------------- */
static bool draw_frame_icon(void *context, int x, int y, int size)
{
    return g_icon_fn && g_icon_fn(context, x, y, size);
}

static WmFrame window_frame(const WND *w)
{
    return (WmFrame){
        .rect = w->frame, .title = w->title, .style = w->style,
        .accent = w->accent, .client_bg = w->client_bg,
        .active = w->active, .acrylic = w->acrylic && DesktopAurora(),
        .maximized = w->maximized, .fixed_size = w->fixed_size,
        .popup = w->popup, .hover = g_hover == w ? g_hover_part : HT_NONE,
        .caption_pressed = g_press == w && g_hover == w && g_press_part == g_hover_part,
        .metrics = WmFrameGetMetrics(),
    };
}

static void draw_window(WND *w)
{
    WmFrame frame = window_frame(w);
    WmDrawFrame(&frame, draw_frame_icon, w);

    if (w->on_paint) {
        GdiSetClip(WmClientRect(w));
        WmPaintClient(w);
        GdiResetClip();
    }
}

/* -----------------------------------------------------------------------
 * Compositor
 * ----------------------------------------------------------------------- */
static void cursor_after_present(void);

static bool compose(const GdiRect *part, UINT32 gen);

static bool meets(GdiRect a, GdiRect b)
{
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

/* @r grown until it holds all that an acrylic window it meets blurs (its
 * backdrop reads what is under the window and somewhat around it) */
static GdiRect with_backdrops(GdiRect r)
{
    if (!DesktopAurora()) return r;
    for (bool grew = true; grew; ) {
        grew = false;
        for (int i = 0; i < WM_MAX_WINDOWS; i++) {
            const WND *w = &g_windows[i];
            if (!shown(w) || !w->acrylic) continue;
            GdiRect f = w->frame, b = RECT(f.x - 40, f.y - 40, f.w + 80, f.h + 80);
            if (!meets(r, painted_rect(w)) ||
                (r.x <= b.x && r.y <= b.y && r.x + r.w >= b.x + b.w && r.y + r.h >= b.y + b.h)) continue;
            int x0 = r.x < b.x ? r.x : b.x, y0 = r.y < b.y ? r.y : b.y;
            int x1 = r.x + r.w > b.x + b.w ? r.x + r.w : b.x + b.w, y1 = r.y + r.h > b.y + b.h ? r.y + r.h : b.y + b.h;
            r = RECT(x0, y0, x1 - x0, y1 - y0);
            grew = true;
        }
    }
    return r;
}

#ifdef NOVA_WM_SCENE_TEST
UINT32 WmSceneDamage(bool full, GdiRect *damage)
{
    IrqState irq = spin_lock_irqsave(&g_damage_lock);
    UINT32 gen = __atomic_load_n(&g_dirty_gen, __ATOMIC_ACQUIRE);
    GdiRect part = g_damage;
    bool all = full || g_damage_all;
    spin_unlock_irqrestore(&g_damage_lock, irq);
    if (!full && gen == g_drawn_gen) return 0;

    GdiRect screen = GdiVirtualRect();
    if (!all) {
        part = with_backdrops(part);
        int x = part.x > screen.x ? part.x : screen.x;
        int y = part.y > screen.y ? part.y : screen.y;
        int right = part.x + part.w < screen.x + screen.w ? part.x + part.w : screen.x + screen.w;
        int bottom = part.y + part.h < screen.y + screen.h ? part.y + part.h : screen.y + screen.h;
        part = RECT(x, y, right - x, bottom - y);
        /* Shell damage needs a full Ring 3 scene because its overlays
         * are captured as complete layouts. Other damage keeps the last
         * overlay pixels and hit regions. */
        all = part.w <= 0 || part.h <= 0 ||
              (INT64)part.w * part.h * 2 > (INT64)screen.w * screen.h ||
              DesktopOverlayCovers(part);
    }
    *damage = all ? screen : part;
    return gen;
}

WmScenePresentation WmPresentScene(UINT32 gen, bool partial,
                                   const VgpuSceneOutput *output)
{
    if (!UmScanoutBeforeCpu()) return WM_SCENE_RETRY;
    GdiResetClip();
    if (!partial) DesktopCommitSceneOverlay();
    if (partial && GdiBoundsSpoiled()) {
        /* The next request must cover the backdrop outside this damage. */
        mark_dirty();
        return WM_SCENE_RETRY;
    }

    if (partial) WmCursorHide();
    if (!GdiPresentScene(output)) return WM_SCENE_DISPLAY_FAILED;
    cursor_after_present();
    GdiFlip();

    if (output && output->fenced) return WM_SCENE_STAGED;
    WmSceneCommit(gen);
    return WM_SCENE_PRESENTED;
}

bool WmDrawRecoveryScreen(void)
{
    if (!UmScanoutBeforeCpu() || !GdiSetBounds(NULL)) return false;
    WmCursorHide();
    GdiFillRect(GdiVirtualRect(), GDI_C(0x0B, 0x1E, 0x3A));
    GdiTextShadowCenter(0, GdiScreenH() / 2 - GDI_FONT_H / 2, GdiScreenW(),
                        "Restarting the desktop", GDI_WHITE, 0);
    GdiPresent();
    cursor_after_present();
    GdiFlip();
    return true;
}

void WmSceneCommit(UINT32 gen)
{
    IrqState irq = spin_lock_irqsave(&g_damage_lock);
    g_drawn_gen = gen;
    if (gen == __atomic_load_n(&g_dirty_gen, __ATOMIC_RELAXED)) {
        g_damage = RECT(0, 0, 0, 0);
        g_damage_all = false;
    }
    spin_unlock_irqrestore(&g_damage_lock, irq);
}
#endif

#ifdef NOVA_WM_SURFACES_ONLY
bool WmOrdinaryDesktop(void)
{
    UINT32 session = um_session_rid();
    return session && um_session_signed_in(session) && ordinary_geometry();
}

bool WmKernelCompositionAllowed(void)
{
    /* A protected scanout transition owns visibility, including the handoff
     * to the protected desktop. Do not start a legacy frame while it drains. */
    if (UmScanoutProtecting()) return false;
    if (!WmOrdinaryDesktop()) return true;
    /* Keep compatibility for modes and scenes without a verified surface
     * contract. A compatible desktop is always drawn by the Ring 3 owner. */
    return !UmWmSceneCanPresentDesktop();
}
#endif

/* Draws the frame: only what changed since the last one when that is a
 * part of the screen (most frames: a program drew in its window), so the
 * windows elsewhere, their painters and the backdrop blurs under them
 * cost nothing; the whole screen otherwise */
void WmComposite(void)
{
    if (!g_ready || UmWmDisplayActive()) return;
#ifdef NOVA_WM_SURFACES_ONLY
    if (!WmKernelCompositionAllowed()) return;
#endif
    if (!UmScanoutBeforeCpu()) return;
    IrqState st = spin_lock_irqsave(&g_damage_lock);
    UINT32 gen = __atomic_load_n(&g_dirty_gen, __ATOMIC_ACQUIRE);
    GdiRect part = g_damage;
    bool all = g_damage_all;
    g_damage = RECT(0, 0, 0, 0);
    g_damage_all = false;
    spin_unlock_irqrestore(&g_damage_lock, st);

    /* (more than half the screen: the whole of it costs about the same) */
    if (!all && (INT64)part.w * part.h * 2 > (INT64)GdiScreenW() * GdiScreenH()) all = true;
    UINT64 t0 = WmFrameStart();
    bool spoiled = false;
    if (!all) {
        part = with_backdrops(part);
        if (!compose(&part, gen)) spoiled = true;
    }
    if (all || spoiled) compose(NULL, gen);
    WmFrameProfile(t0, all, spoiled);
}

int WmListPaintOrder(WND *order[WM_MAX_WINDOWS])
{
    /* Windows, ascending z-order */
    int  n = 0;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        if (!shown(&g_windows[i])) continue;
        WND *w = &g_windows[i];
        int j = n++;
        while (j > 0 && zkey(order[j - 1]) > zkey(w)) {
            order[j] = order[j - 1];
            j--;
        }
        order[j] = w;
    }
    return n;
}

_Static_assert(NOVA_WM_SCENE_TITLE_MAX == WM_TITLE_MAX, "scene title capacity");
_Static_assert(NOVA_WM_SCENE_ICON_SIDE == WM_TITLE_ICON_SIDE, "scene icon size");

bool WmCanExportSurfaceFrames(UINT32 session)
{
    if (!session || session != g_session) return false;
    for (int i = 0; i < WM_MAX_WINDOWS; ++i) {
        const WND *w = &g_windows[i];
        if (shown(w) && !UmGuiWmSurfaceEligible(w, session)) return false;
    }
    return true;
}

bool WmCanExportSceneFrames(UINT32 session)
{
    if (!session || session != g_session) return false;
    unsigned settings = 0;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        const WND *w = &g_windows[i];
        if (!shown(w)) continue;
        NativeSceneKind kind = native_scene_kind(w, session);
        if (kind != NATIVE_SCENE_NONE) {
            if (kind == NATIVE_SCENE_SETTINGS && ++settings > 1) return false;
            continue;
        }
        if (!UmGuiWmSurfaceEligible(w, session)) return false;
    }
    return true;
}

static NovaWmSceneRect wire_rect(GdiRect r)
{
    return (NovaWmSceneRect){ r.x, r.y, r.w, r.h };
}

static int export_frame_icon(const WND *w, UINT32 scale, UINT32 *pixels, GdiColor *tint)
{
    *tint = 0;
    if (!(w->style & WS_TITLEBAR) || !g_icon_fn) return NOVA_WM_SCENE_ICON_NONE;
    return g_export_icon ? g_export_icon(w, scale, pixels, tint) : WM_ICON_UNSUPPORTED;
}

bool WmExportSceneFrames(UINT32 session, NovaWmSceneFrame frames[WM_MAX_WINDOWS], UINT32 *count)
{
    *count = 0;
    if (!WmCanExportSceneFrames(session)) return false;
    int scale = GdiScale();
    if (scale < 1 || scale > NOVA_WM_SCENE_ICON_SCALE_MAX) return false;

    WND *order[WM_MAX_WINDOWS];
    int n = WmListPaintOrder(order);
    for (int i = 0; i < n; i++) {
        const WND *w = order[i];
        bool calendar = CalendarIsWindow(w), notepad = NotepadIsWindow(w);
        bool terminal = TerminalIsWindow(w), explorer = ExplorerIsWindow(w);
        bool settings = SettingsIsWindow(w), photos = PhotosIsWindow(w), welcome = WelcomeIsWindow(w);
        bool store = StoreIsWindow(w), placeholder = PlaceholderIsWindow(w);
        bool network_prompt = NetworkPromptIsWindow(w);
        GdiColor tint;
        int icon = export_frame_icon(w, scale, NULL, &tint);
        if (icon == WM_ICON_UNSUPPORTED) return false;

        WmFrame frame = window_frame(w);
        frames[i] = (NovaWmSceneFrame){
            .frame = wire_rect(frame.rect), .client = wire_rect(WmClientRect(w)),
            .style = frame.style, .accent = frame.accent, .client_bg = frame.client_bg,
            .flags = (frame.active ? NOVA_WM_SCENE_FRAME_ACTIVE : 0) |
                     (frame.acrylic ? NOVA_WM_SCENE_FRAME_ACRYLIC : 0) |
                     (frame.maximized ? NOVA_WM_SCENE_FRAME_MAXIMIZED : 0) |
                     (frame.fixed_size ? NOVA_WM_SCENE_FRAME_FIXED_SIZE : 0) |
                     (calendar ? NOVA_WM_SCENE_FRAME_CALENDAR : 0) |
                     (notepad ? NOVA_WM_SCENE_FRAME_NOTEPAD : 0) |
                     (terminal ? NOVA_WM_SCENE_FRAME_TERMINAL : 0) |
                     (explorer ? NOVA_WM_SCENE_FRAME_EXPLORER : 0) |
                     (settings ? NOVA_WM_SCENE_FRAME_SETTINGS : 0) |
                     (photos ? NOVA_WM_SCENE_FRAME_PHOTOS : 0) |
                     (welcome ? NOVA_WM_SCENE_FRAME_WELCOME : 0) |
                     (store ? NOVA_WM_SCENE_FRAME_STORE : 0) |
                     (placeholder ? NOVA_WM_SCENE_FRAME_PLACEHOLDER : 0) |
                     (network_prompt ? NOVA_WM_SCENE_FRAME_NETWORK_PROMPT : 0) |
                     (frame.popup ? NOVA_WM_SCENE_FRAME_POPUP : 0) |
                     (frame.caption_pressed ? NOVA_WM_SCENE_FRAME_CAPTION_PRESSED : 0),
            .hover = frame.hover,
            .icon_scale = icon == NOVA_WM_SCENE_ICON_ARGB ? (UINT32)scale : 0,
            .icon_kind = icon, .icon_tint = tint,
            .caption_height = frame.metrics.caption_height,
            .button_width = frame.metrics.button_width,
            .close_button_width = frame.metrics.close_button_width,
            .button_height = frame.metrics.button_height,
            .button_gap = frame.metrics.button_gap,
            .button_inset = frame.metrics.button_inset,
            .button_side = frame.metrics.button_side,
            .title_alignment = frame.metrics.title_alignment,
            .corner_radius = frame.metrics.corner_radius,
        };
        if (calendar) {
            if (!CalendarDescribePaint(w, &frames[i].calendar.paint)) return false;
            frames[i].calendar.window = (UINT32)w->id;
        } else if (notepad || terminal || explorer || settings || photos || welcome || store || placeholder || network_prompt) {
            frames[i].native.window = (UINT32)w->id;
            if (settings) frames[i].native.paint_operation = SettingsScenePaintOperation(w);
        } else if (!UmGuiWmDescribeSurface(w, session, &frames[i].surface)) {
            return false;
        }
        strncpy(frames[i].title, frame.title, sizeof(frames[i].title) - 1);
    }
    *count = n;
    return true;
}

bool WmExportSceneFrameIcon(UINT32 session, const NovaWmSurfaceDesc *surface,
                            UINT32 scale, void *pixels, size_t bytes)
{
    if (!pixels || scale < 1 || scale > NOVA_WM_SCENE_ICON_SCALE_MAX ||
        scale != (UINT32)GdiScale() || !WmCanExportSceneFrames(session)) return false;
    size_t side = NOVA_WM_SCENE_ICON_SIDE * scale;
    if (bytes != side * side * sizeof(UINT32)) return false;
    const WND *w;
    bool calendar = surface->format == NOVA_WM_SCENE_ICON_NATIVE_CALENDAR;
    bool notepad = surface->format == NOVA_WM_SCENE_ICON_NATIVE_NOTEPAD;
    bool terminal = surface->format == NOVA_WM_SCENE_ICON_NATIVE_TERMINAL;
    bool explorer = surface->format == NOVA_WM_SCENE_ICON_NATIVE_EXPLORER;
    bool settings = surface->format == NOVA_WM_SCENE_ICON_NATIVE_SETTINGS;
    bool photos = surface->format == NOVA_WM_SCENE_ICON_NATIVE_PHOTOS;
    bool welcome = surface->format == NOVA_WM_SCENE_ICON_NATIVE_WELCOME;
    bool store = surface->format == NOVA_WM_SCENE_ICON_NATIVE_STORE;
    bool placeholder = surface->format == NOVA_WM_SCENE_ICON_NATIVE_PLACEHOLDER;
    if (calendar || notepad || terminal || explorer || settings || photos || welcome || store || placeholder) {
        NovaWmSurfaceDesc identity = {.id = surface->id, .format = surface->format};
        if (!identity.id || identity.id > INT32_MAX || memcmp(&identity, surface, sizeof(identity)))
            return false;
        w = by_id((int)identity.id);
        if (!w || !shown(w) || w->session != session) return false;
        if ((calendar && !CalendarIsWindow(w)) || (notepad && !NotepadIsWindow(w)) ||
            (terminal && !TerminalIsWindow(w)) || (explorer && !ExplorerIsWindow(w)) ||
            (settings && !SettingsIsWindow(w)) || (photos && !PhotosIsWindow(w)) ||
            (welcome && !WelcomeIsWindow(w)) || (store && !StoreIsWindow(w)) ||
            (placeholder && !PlaceholderIsWindow(w))) return false;
    } else {
        w = UmGuiWmFindSurface(session, surface);
    }
    GdiColor tint;
    return w && export_frame_icon(w, scale, pixels, &tint) == NOVA_WM_SCENE_ICON_ARGB;
}

GdiRect WmSnapPreview(void)
{
    if (!g_drag || !g_snap_zone) return RECT(0, 0, 0, 0);
    GdiRect p = WmGeometrySnapTarget(g_snap_work, g_snap_zone);
    return RECT(p.x + 8, p.y + 8, p.w - 16, p.h - 16);
}

static void draw_windows(bool partial)
{
    WND *order[WM_MAX_WINDOWS];
    int n = WmListPaintOrder(order);
    for (int i = 0; i < n; i++)
        if (!partial || GdiInClip(painted_rect(order[i]))) draw_window(order[i]);

    /* Where a window being dragged to a screen edge would be tiled */
    WmDrawSnapPreview(WmSnapPreview());
}

static void draw_overlays(void)
{
    if (g_overlay) g_overlay();
    if (g_secure_overlay) g_secure_overlay();
}

/* Draws and displays a frame. A spoiled partial redraw is retried in full
 * before presenting, so the old frame and its cursor stay on screen. */
static bool compose(const GdiRect *part, UINT32 gen)
{
    WmDrawResult result = WmDrawScene(part, g_background, draw_windows, draw_overlays);
    if (result == WM_DRAW_RETRY_FULL) return false;
    if (result == WM_DRAW_OFFSCREEN) {
        g_drawn_gen = gen;
        return true;
    }

    /* Show the finished frame, with the pointer drawn over it.  A part
     * leaves the rest of the screen as it is, so the pointer is taken off
     * it first (its save-under puts back what it covered) */
    if (part) WmCursorHide();
#ifdef NOVA_WM_SCANOUT_DIAG
    if (!part) UmScanoutDiagnosticBegin();
#endif
    GdiPresent();
    cursor_after_present();
    GdiFlip();
    g_drawn_gen = gen;
#ifdef NOVA_WM_SCANOUT_DIAG
    if (!part) UmScanoutDiagnosticEnd();
#endif
    return true;
}

/* -----------------------------------------------------------------------
 * Software mouse cursor
 *
 * The pointer is an anti-aliased vector arrow drawn by the GDI straight to
 * the screen (over the presented frame) with its own save-under, so moving
 * it never requires recompositing.  Its position is kept in DEVICE pixels
 * so it is drawn at native resolution; WmCursorX/Y report logical ones.
 * ----------------------------------------------------------------------- */
static int  g_cx, g_cy;            /* device pixels */
static bool g_clip_on;             /* ClipCursor: confined to g_clip */
static GdiRect g_clip;             /* (logical pixels) */
static bool g_cursor_shown;
static bool g_cursor_started;      /* shown once: every frame redraws it */

/* Logical from device px, rounding down (left of or above the primary
 * monitor they are negative) */
static int to_logical(int d)
{
    int s = GdiScale();
    return d >= 0 ? d / s : -((-d + s - 1) / s);
}

int WmCursorX(void) { return to_logical(g_cx); }
int WmCursorY(void) { return to_logical(g_cy); }

/* A program's own pointer (WND.cursor) replaces the arrow over its client
 * area, or anywhere while it has the mouse captured; animated ones step
 * through their frames as the ticks go by (cursor_animate). */
static const GdiCursorShape *g_shape_drawn;     /* compared, never dereferenced */
static int    g_step_drawn, g_sys_drawn;
static UINT64 g_shape_since;                    /* tick the animation started */

/* The system pointers the desktop shows itself: the arrow and, over a
 * window's resize edges and while dragging one, the resize arrows */
static const GdiCursorShape g_sys_we   = { .sys = OCR_SIZEWE };
static const GdiCursorShape g_sys_ns   = { .sys = OCR_SIZENS };
static const GdiCursorShape g_sys_nwse = { .sys = OCR_SIZENWSE };
static const GdiCursorShape g_sys_nesw = { .sys = OCR_SIZENESW };

static const GdiCursorShape *resize_shape(int e)
{
    bool h = e & (WM_EDGE_L | WM_EDGE_R), v = e & (WM_EDGE_T | WM_EDGE_B);
    if (h && v) return ((e & WM_EDGE_L) != 0) == ((e & WM_EDGE_T) != 0) ? &g_sys_nwse : &g_sys_nesw;
    return h ? &g_sys_we : v ? &g_sys_ns : NULL;
}

/* SetSystemCursor's replacements, by OCR_* number */
#define SYS_OVERRIDES 16
static struct { int id; GdiCursorShape *c; } g_sys_over[SYS_OVERRIDES];

static GdiCursorShape *sys_override(int id)
{
    for (int i = 0; i < SYS_OVERRIDES; i++)
        if (g_sys_over[i].c && g_sys_over[i].id == id) return g_sys_over[i].c;
    return NULL;
}

GdiCursorShape *WmSetSystemCursor(int id, GdiCursorShape *c)
{
    GdiCursorShape *old = NULL;
    int slot = -1;
    for (int i = 0; i < SYS_OVERRIDES; i++) {
        if (g_sys_over[i].c && g_sys_over[i].id == id) { old = g_sys_over[i].c; slot = i; break; }
        if (!g_sys_over[i].c && slot < 0) slot = i;
    }
    if (slot < 0) return c;                     /* full: the caller frees @c */
    g_sys_over[slot].id = id;
    g_sys_over[slot].c = c;
    WmCursorShapeChanged();
    return old;
}

static const GdiCursorShape *shape_at(int x, int y)
{
    if (g_drag) return NULL;
    if (g_resize) return resize_shape(g_resize_edges);
    WND *w = WmGetCapture();
    if (!w) {
        int part;
        w = hit(x, y, &part);
        if (part == HT_RESIZE) return resize_shape(g_hit_edges);
        if (!w || part != HT_CLIENT) return NULL;
    }
    return w->cursor;
}

static int step_of(const GdiCursorShape *c, UINT64 now)
{
    if (c && c->sys) {                          /* the busy ring: a turn in 1.28 s */
        GdiCursorShape *o = sys_override(SysCursorCanon(c->sys));
        if (!o) return SysCursorAnimated(c->sys) ? (int)((now - g_shape_since) / 2 % SYSCUR_PHASES) : 0;
        c = o;
    }
    if (!c || c->nsteps <= 1 || !c->total) return 0;
    UINT64 t = (now - g_shape_since) % c->total;
    for (int i = 0; i < c->nsteps; i++) {
        if (t < c->steps[i].ticks) return i;
        t -= c->steps[i].ticks;
    }
    return 0;
}

static void cursor_draw_here(void)
{
    const GdiCursorShape *c = shape_at(to_logical(g_cx), to_logical(g_cy));
    UINT64 now = WmAnimationTicks();
    if (c != g_shape_drawn) g_shape_since = now;
    int step = step_of(c, now);
    int sys = !c ? OCR_NORMAL : c->sys ? SysCursorCanon(c->sys) : 0;
    const GdiCursorShape *o = sys ? sys_override(sys) : NULL;
    if (o) GdiCursorDrawShape(g_cx, g_cy, o, o->steps[step < o->nsteps ? step : 0].frame);
    else if (sys) GdiCursorDrawSys(g_cx, g_cy, sys, step);
    else GdiCursorDrawShape(g_cx, g_cy, c, c->steps[step].frame);
    g_shape_drawn = c;
    g_step_drawn = step;
    g_sys_drawn = o ? -sys : sys;
}

const GdiCursorShape *WmCursorCurrent(int *step)
{
    if (step) *step = g_step_drawn;
    return g_shape_drawn;
}

int WmCursorSysCurrent(void) { return g_sys_drawn; }

void WmCursorShapeChanged(void)
{
    g_shape_drawn = (const GdiCursorShape *)(uintptr_t)1;    /* differs from any shape */
}

static void cursor_show_dev(int dx, int dy)
{
    /* The pointer moves freely between monitors that touch, and stops at
     * the desktop's outer edges */
    int s = GdiScale(), lx = to_logical(dx), ly = to_logical(dy), cx = lx, cy = ly;
    GdiClampToMonitors(&cx, &cy);
    if (g_clip_on) {
        if (cx < g_clip.x) cx = g_clip.x;
        if (cx > g_clip.x + g_clip.w - 1) cx = g_clip.x + g_clip.w - 1;
        if (cy < g_clip.y) cy = g_clip.y;
        if (cy > g_clip.y + g_clip.h - 1) cy = g_clip.y + g_clip.h - 1;
    }
    if (cx != lx) dx = cx * s + (cx < lx ? s - 1 : 0);
    if (cy != ly) dy = cy * s + (cy < ly ? s - 1 : 0);
    g_cx = dx;
    g_cy = dy;
    g_cursor_started = true;
    if (!UmScanoutBeforeCursor()) return;
#ifdef NOVA_WM_DISPLAY_TEST
    if (UmWmDisplayActive()) return;          /* the test grant hides the system cursor */
#endif
    cursor_draw_here();
    g_cursor_shown = true;
}

void WmCursorShow(int x, int y)
{
    int s = GdiScale();
    cursor_show_dev(x * s, y * s);
}

void WmCursorHide(void)
{
    if (!g_cursor_shown || !UmScanoutBeforeCursor()) return;
    GdiCursorErase(g_cx, g_cy);
    g_cursor_shown = false;
}

void WmCursorMove(int x, int y)
{
    WmCursorHide();
    WmCursorShow(x, y);
}

void WmCursorMoveBy(int dx, int dy)
{
    /* One mouse count moves one logical pixel, as before scaling existed */
    int s = GdiScale();
    WmCursorHide();
    cursor_show_dev(g_cx + dx * s, g_cy + dy * s);
}

void WmCursorMoveAbs(int nx, int ny)
{
    /* Across the whole desktop, every monitor, as on Windows */
    int s = GdiScale();
    GdiRect v = GdiVirtualRect();
    int w = v.w * s, h = v.h * s;
    WmCursorHide();
    cursor_show_dev(v.x * s + (int)((INT64)nx * (w - 1) / 65535), v.y * s + (int)((INT64)ny * (h - 1) / 65535));
}

void WmCursorClip(const GdiRect *r)
{
    g_clip_on = r && r->w > 0 && r->h > 0;
    if (g_clip_on) g_clip = *r;
    if (!g_clip_on || !g_cursor_started) return;
    bool shown = g_cursor_shown;
    WmCursorHide();
    cursor_show_dev(g_cx, g_cy);
    if (!shown) WmCursorHide();
}

bool WmCursorClipRect(GdiRect *r)
{
    if (g_clip_on && r) *r = g_clip;
    return g_clip_on;
}

void WmCursorReshow(void)
{
    if (!UmScanoutBeforeCursor()) return;
    /* A new frame was presented: the pointer and its save-under are gone.
     * Grab a fresh save-under and redraw at the current position. */
    g_cursor_shown = false;
    cursor_show_dev(g_cx, g_cy);
}

/* Every desktop tick: the next frame of an animated pointer, or the shape
 * under the pointer changed (a window opened or closed beneath it, a
 * program called SetCursor) */
static void cursor_animate(void)
{
    if (!g_cursor_shown) return;
    const GdiCursorShape *c = shape_at(to_logical(g_cx), to_logical(g_cy));
    if (c == g_shape_drawn && step_of(c, WmAnimationTicks()) == g_step_drawn) return;
    WmCursorHide();
    cursor_show_dev(g_cx, g_cy);
}

/* WmComposite: the frame is on the surface the pointer is drawn on (with
 * page flipping, the page about to be shown) */
static void cursor_after_present(void)
{
    if (g_cursor_started) WmCursorReshow();
}

/* -----------------------------------------------------------------------
 * Display mode changes
 * ----------------------------------------------------------------------- */
void WmDisplayChanged(int old_w, int old_h, int old_s)
{
    /* The pointer keeps its place in proportion; its save-under belonged
     * to the old surface; a ClipCursor rectangle ends, as on Windows */
    int nw = GdiScreenW(), nh = GdiScreenH(), s = GdiScale();
    g_clip_on = false;
    int ox = g_cx >= 0 ? g_cx / old_s : -1, oy = g_cy >= 0 ? g_cy / old_s : -1;
    if (old_w > 0 && old_h > 0 && old_s > 0 && ox < old_w && oy < old_h && ox >= 0 && oy >= 0) {
        g_cx = (int)((INT64)ox * nw / old_w) * s;     /* on the primary monitor */
        g_cy = (int)((INT64)oy * nh / old_h) * s;
    } else if (old_s > 0) {
        g_cx = g_cx / old_s * s;                      /* on another: the same logical spot */
        g_cy = g_cy / old_s * s;
    }
    int lx = to_logical(g_cx), ly = to_logical(g_cy);
    GdiClampToMonitors(&lx, &ly);
    if (GdiMonitorAt(to_logical(g_cx), to_logical(g_cy)) < 0) { g_cx = lx * s; g_cy = ly * s; }
    g_cursor_shown = false;

    /* Windows: maximized ones fill the new work area, tiled ones go back
     * to their own size, and everything is kept on screen.  A window an
     * earlier, smaller mode shrank or pushed aside grows back towards the
     * frame it had (unless it was moved or resized since). */
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        if (!g_used[i]) continue;
        WND *w = &g_windows[i];
        GdiRect a = WmWorkAreaFor(w->frame);           /* its monitor, in the new layout */
        if (w->maximized) { w->frame = a; continue; }
        if (w->snapped) { w->frame = w->restore; w->snapped = false; }
        if (w->wanted.w) {
            if (memcmp(&w->frame, &w->shrunk, sizeof(GdiRect))) w->wanted.w = 0;   /* moved since */
            else w->frame = w->wanted;
        }
        GdiRect before = w->frame;
        if (!w->fixed_size && !w->popup) {
            if (w->frame.w > a.w) w->frame.w = a.w;
            if (w->frame.h > a.h) w->frame.h = a.h;
        }
        if (w->frame.x + w->frame.w > a.x + a.w) w->frame.x = a.x + a.w - w->frame.w;
        if (w->frame.x < a.x) w->frame.x = a.x;
        if (!w->popup) w->frame = WmGeometryClampTitleForHeight(w->frame, a, WmFrameCaptionHeight());
        if (memcmp(&w->frame, &before, sizeof(GdiRect))) {
            if (!w->wanted.w) w->wanted = before;
            w->shrunk = w->frame;
        } else {
            w->wanted.w = 0;                  /* it has its own frame again */
        }
    }
    WmInvalidateBackground();
}
