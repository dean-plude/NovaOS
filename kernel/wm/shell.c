/*
 * shell.c — the kernel's half of the desktop's programs (see shell.h)
 */

#include "shell.h"
#include "desktop.h"
#include "logon.h"
#include "wm.h"
#include "../fs/persist.h"
#include "../fs/volumes.h"
#include "../fs/ramfs.h"
#include "../fs/recovery.h"
#include "../fs/setup.h"
#include "../ke/printf.h"
#include "../ke/probe.h"
#include "../ke/scheduler.h"
#include "../ke/sleep.h"
#include "../ke/spinlock.h"
#include "../ke/waitq.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../um/um_internal.h"
#include "../../userland/include/novashell.h"

/* Typing waits this long for Start (ticks): from the key, and once more
 * while there is no shell yet (the PC has just started) */
#define WAIT_TICKS  300
#define START_TICKS 1500

static NovaShellState g_now;               /* what the shell on the screen is told (under g_lock) */
static KSpinLock g_lock = KSPINLOCK_INIT;
static WaitQueue g_waitq = WAITQ_INIT;
static UINT32 g_ask;                       /* asked for, and not told yet */
static int    g_menu[3];
static UINT64 g_wait_until;                /* what is typed is Start's until then */
static bool   g_first_told;

/* What programs and keys asked to have opened */
#define OPEN_QUEUE 8
static char *g_open[OPEN_QUEUE];
static int   g_nopen;
static UINT32 g_opens;                     /* how many there have been */

static struct { int n; NovaShellPlace p[SHELL_TRAY_MAX]; } g_places;
static struct { int n, sel, id[SHELL_WINDOWS_MAX]; } g_switch;

/* -----------------------------------------------------------------------
 * What the desktop loop says
 * ----------------------------------------------------------------------- */
void ShellAsk(UINT32 what)
{
    /* (twice the Windows key is once more nothing) */
    if (what == SHELL_ASK_START) g_ask ^= SHELL_ASK_START;
    else g_ask |= what;
    bool opens = what == SHELL_ASK_SEARCH || (what == SHELL_ASK_START && (g_ask & SHELL_ASK_START));
    if (opens && !WmShellActive()) g_wait_until = sched_ticks() + (um_shell_pid(um_session_rid()) ? WAIT_TICKS : START_TICKS);
    else if (!opens) g_wait_until = 0;
}

bool ShellWaiting(void)
{
    if (g_wait_until && (WmShellActive() || sched_ticks() >= g_wait_until)) g_wait_until = 0;
    return g_wait_until != 0;
}

void ShellMenu(int id, int x, int y)
{
    g_menu[0] = id;
    g_menu[1] = x;
    g_menu[2] = y;
    g_ask |= SHELL_ASK_MENU;
}

void ShellSwitcher(const int *ids, int n, int sel)
{
    g_switch.n = n < SHELL_WINDOWS_MAX ? n : SHELL_WINDOWS_MAX;
    g_switch.sel = sel;
    for (int i = 0; i < g_switch.n; i++) g_switch.id[i] = ids[i];
}

bool ShellOpen(const char *path)
{
    bool named = !strncmp(path, "ms-settings:", 12) || !strncmp(path, "nova-app:", 9);
    size_t n = strlen(path) + 1;
    FsLock();
    RamNode *f = named || n > SHELL_PATH ? NULL : RamfsResolve(NULL, path);
    FsUnlock();
    if ((!named && !f) || g_nopen == OPEN_QUEUE) return false;
    char *copy = kmalloc(n);
    if (!copy) return false;
    memcpy(copy, path, n);
    g_open[g_nopen++] = copy;
    g_opens++;
    return true;
}

bool ShellTrayRect(int slot, GdiRect *r)
{
    for (int i = 0; i < g_places.n; i++) {
        const NovaShellRect *p = &g_places.p[i].r;
        if (g_places.p[i].slot == slot) { *r = RECT(p->x, p->y, p->w, p->h); return true; }
    }
    return false;
}

/* -----------------------------------------------------------------------
 * What changed
 * ----------------------------------------------------------------------- */
static UINT32 mix(UINT32 h, const void *p, size_t n)
{
    const UINT8 *b = p;
    while (n--) h = (h ^ *b++) * 16777619u;
    return h;
}

static bool title_waits(const WND *w)
{
    return (w->style & WS_TITLEBAR) && w->title[0] && (!w->drawn.px || w->drawn.seq != w->title_seq || w->drawn.scale != GdiScale());
}

static UINT32 window_flags(const WND *w)
{
    bool can_min = (w->style & WS_MINMAXBTN) != 0;
    return (w->active ? SHELL_W_ACTIVE : 0) | (w->minimized ? SHELL_W_MINIMIZED : 0) | (w->maximized ? SHELL_W_MAXIMIZED : 0) |
           (w->snapped ? SHELL_W_SNAPPED : 0) | (can_min ? SHELL_W_CAN_MIN : 0) |
           (can_min && !w->fixed_size ? SHELL_W_CAN_TILE : 0) | (w->attention ? SHELL_W_ATTENTION : 0) |
           (w->badge ? SHELL_W_BADGE : 0) | (w->owner ? SHELL_W_OWNED : 0) | (!w->icon && (w->style & WS_TITLEBAR) ? SHELL_W_NO_ICON : 0) |
           (title_waits(w) ? SHELL_W_NO_TITLE : 0);
}

static void describe(const WND *w, NovaShellWindow *o)
{
    memset(o, 0, sizeof(*o));
    o->id = w->id;
    o->flags = window_flags(w);
    o->progress_state = w->progress_state;
    o->progress = w->progress;
    o->title_seq = w->title_seq;
    ksnprintf(o->title, sizeof(o->title), "%s", w->title);
    ksnprintf(o->program, sizeof(o->program), "%s", w->program);
}

/* (what a title bar waits for is no news by itself: it comes with a new
 * window or title, and what the shell cannot draw yet it remembers) */
static UINT32 windows_now(void)
{
    WND *w[WM_MAX_WINDOWS];
    int n = WmListTitled(w, WM_MAX_WINDOWS);
    UINT32 h = 2166136261u;
    for (int i = 0; i < n; i++) {
        UINT32 f[4] = { (UINT32)w[i]->id, window_flags(w[i]) & ~(UINT32)(SHELL_W_NO_ICON | SHELL_W_NO_TITLE), w[i]->progress_state, w[i]->progress };
        h = mix(h, f, sizeof(f));
        h = mix(h, w[i]->title, strlen(w[i]->title) + 1);
        if (w[i]->badge) h = mix(h, w[i]->badge_px, sizeof(w[i]->badge_px));
    }
    return h;
}

static UINT32 tray_now(void)
{
    UmTrayView v[SHELL_TRAY_MAX];
    int n = UmTrayList(v, SHELL_TRAY_MAX);
    UINT32 h = 2166136261u;
    for (int i = 0; i < n; i++) {
        UINT32 f[2] = { (UINT32)v[i].slot, v[i].gen };
        h = mix(h, f, sizeof(f));
        h = mix(h, v[i].tip, strlen(v[i].tip) + 1);
    }
    return h;
}

/* The first-boot setup opens by itself on an installed system nobody has
 * finished it on, and the installer on the installation media.  Disks
 * NovaOS was not installed on (the QEMU images) open neither. */
static bool first_start(void)
{
    UINT32 done = 0;
    if (SetupIsLive()) return true;
    if (um_registry_get_dword(UM_SETUP_KEY, "FirstBootDone", &done) && done) return false;
    /* NovaOS was installed on the disk drive C: is kept on: Setup's two
     * partitions, NOVA_EFI and NOVADATA (fs/setup.h) */
    BlockDev *d = PersistDevice();
    char labels[64];
    bool blank;
    return d && DiskLabels(d, labels, sizeof(labels), &blank) >= 2 &&
           strstr(labels, "NOVA_EFI") && strstr(labels, "NOVADATA");
}

static void look(NovaShellState *s)
{
    memset(s, 0, sizeof(*s));
    s->flags = (SetupIsLive() ? SHELL_IS_LIVE : 0) | (RecoverySafeMode() ? SHELL_IS_SAFE : 0) | (SleepSupported() ? SHELL_CAN_SLEEP : 0) |
               (WmFullScreen() || WmSecure() ? SHELL_COVERED : 0);
    s->windows = windows_now();
    s->tray = tray_now();
    UmBalloonView b;
    s->balloon = UmTrayBalloon(&b) ? b.seq : 0;
    s->opens = g_opens;
    s->scale = (unsigned)GdiScale();
    s->monitors = (unsigned)GdiMonitorCount();
    if (s->monitors > SHELL_MONITORS) s->monitors = SHELL_MONITORS;
    for (unsigned i = 0; i < s->monitors; i++) {
        GdiRect r = GdiMonitorRect((int)i);
        s->monitor[i] = (NovaShellRect){ r.x, r.y, r.w, r.h };
    }
    s->switch_n = g_switch.n;
    s->switch_sel = g_switch.sel;
    for (int i = 0; i < g_switch.n; i++) s->switch_id[i] = g_switch.id[i];
}

void ShellPoll(bool signed_in)
{
    static NovaShellState now;
    UINT32 rid = um_session_rid();
    if (signed_in && um_shell_wanted(rid)) {
        static UINT32 last;                    /* (one of a sign-in is started once, or it ended) */
        if (rid == last) kprintf("[SHELL] novashell.exe ended: starting it again\n");
        last = rid;
        RamNode *exe = RamfsResolve(NULL, "\\Windows\\System32\\novashell.exe");
        if (!exe || !UmSpawnShell(rid, exe, "novashell", exe->parent))
            kprintf("[SHELL] Cannot start novashell.exe: %s\n", exe ? "out of memory" : "not installed");
    }
    look(&now);
    IrqState st = spin_lock_irqsave(&g_lock);
    now.seq = g_now.seq;
    now.ask = g_now.ask;                       /* (kept until it is told: take) */
    now.menu = g_now.menu; now.menu_x = g_now.menu_x; now.menu_y = g_now.menu_y;
    bool news = memcmp(&now, &g_now, sizeof(now)) || g_ask;
    if (news) {
        now.ask ^= g_ask & SHELL_ASK_START;
        now.ask |= g_ask & ~(UINT32)SHELL_ASK_START;
        if (g_ask & SHELL_ASK_MENU) { now.menu = g_menu[0]; now.menu_x = g_menu[1]; now.menu_y = g_menu[2]; }
        g_ask = 0;
        now.seq++;
        g_now = now;
    }
    spin_unlock_irqrestore(&g_lock, st);
    if (news) waitq_wake(&g_waitq);
}

/* -----------------------------------------------------------------------
 * What the shell asks
 * ----------------------------------------------------------------------- */
static bool give(UINT64 ptr, const void *data, size_t n) { return NT_SUCCESS(CopyToUser((void *)(uintptr_t)ptr, data, n)); }
static bool get(void *data, UINT64 ptr, size_t n)        { return NT_SUCCESS(CopyFromUser(data, (const void *)(uintptr_t)ptr, n)); }

/* A shell whose sign-in is switched away from hears that once, and then
 * nothing until it is back */
static UINT64 wait_news(UINT64 ptr)
{
    UINT32 seq, mine = UmCurrentSession();
    if (!get(&seq, ptr, sizeof(seq))) return 0;
    NovaShellState *s = kmalloc(sizeof(*s));
    if (!s) return 0;
    bool news = false;
    while (!news && !um_stopping()) {
        UINT32 gen = waitq_gen(&g_waitq);
        bool here = um_session_rid() == mine;
        IrqState st = spin_lock_irqsave(&g_lock);
        news = g_now.seq && (here ? g_now.seq != seq : seq != 0);
        if (news) {
            *s = g_now;
            if (here) g_now.ask = 0;
        }
        spin_unlock_irqrestore(&g_lock, st);
        if (news && here) {
            s->flags |= SHELL_ON_SCREEN;
            if (!g_first_told && first_start()) s->flags |= SHELL_FIRST_START;
            g_first_told = true;
        } else if (news) s->seq = s->ask = 0;
        if (!news) waitq_wait(&g_waitq, gen, 100);
    }
    bool ok = news && give(ptr, s, sizeof(*s));
    kfree(s);
    return ok;
}

static UINT64 give_windows(UINT64 ptr)
{
    NovaShellWindow *o = kmalloc(SHELL_WINDOWS_MAX * sizeof(*o));
    WND *w[WM_MAX_WINDOWS];
    if (!o) return 0;
    DesktopLock();
    int n = WmListTitled(w, WM_MAX_WINDOWS);
    if (n > SHELL_WINDOWS_MAX) n = SHELL_WINDOWS_MAX;
    for (int i = 0; i < n; i++) describe(w[i], &o[i]);
    DesktopUnlock();
    bool ok = give(ptr, o, (size_t)n * sizeof(*o));
    kfree(o);
    return ok ? (UINT64)n : 0;
}

static UINT64 give_badge(int id, UINT64 ptr)
{
    UINT32 px[16 * 16];
    DesktopLock();
    const WND *w = WmWindowById(id);
    bool ok = w && w->badge;
    if (ok) memcpy(px, w->badge_px, sizeof(px));
    DesktopUnlock();
    return ok && give(ptr, px, sizeof(px));
}

static UINT64 take_icon(int id, UINT64 ptr)
{
    size_t bytes = WM_ICON_PX * WM_ICON_PX * sizeof(UINT32);
    UINT32 *px = kmalloc(bytes), *old = NULL;
    bool ok = px && get(px, ptr, bytes);
    DesktopLock();
    WND *w = ok ? WmWindowById(id) : NULL;
    if (w) { old = w->icon; w->icon = px; px = NULL; WmInvalidate(); }
    DesktopUnlock();
    kfree(px);
    kfree(old);
    return w != NULL;
}

/* A window's title, drawn.  It may have another one by now: then this one
 * shows until that one is drawn too */
static UINT64 take_title(int id, UINT64 ptr)
{
    NovaShellTitle t;
    if (!get(&t, ptr, sizeof(t)) || t.scale < 1 || t.scale > GDI_MAX_SCALE || t.w < 1 || t.w > SHELL_TITLE_W * t.scale) return 0;
    size_t bytes = (size_t)t.w * t.scale * SHELL_TITLE_H;
    UINT8 *px = kmalloc(bytes), *old = NULL;
    bool ok = px && get(px, t.pixels, bytes);
    DesktopLock();
    WND *w = ok ? WmWindowById(id) : NULL;
    if (w) {
        old = w->drawn.px;
        w->drawn.px = px;
        w->drawn.w = (int)t.w;
        w->drawn.h = (int)(t.scale * SHELL_TITLE_H);
        w->drawn.scale = (int)t.scale;
        w->drawn.seq = t.seq;
        px = NULL;
        WmInvalidateRect(RECT(w->frame.x, w->frame.y, w->frame.w, WM_TITLEBAR_H));
    }
    DesktopUnlock();
    kfree(px);
    kfree(old);
    return w != NULL;
}

static UINT64 window_do(int id, UINT64 what)
{
    DesktopLock();
    WND *w = WmWindowById(id);
    bool ok = w && !w->look.layer;
    if (ok && what >= SHELL_DO_MAXIMIZE) WmSetActive(w);
    if (ok) switch (what) {
    case SHELL_DO_ACTIVATE: WmSetActive(w); break;
    case SHELL_DO_MINIMIZE: WmMinimize(w); break;
    case SHELL_DO_CLOSE:    WmRequestClose(w); break;
    case SHELL_DO_MAXIMIZE: WmSnap(w, WM_SNAP_MAX); break;
    case SHELL_DO_RESTORE:  WmSnap(w, WM_SNAP_RESTORE); break;
    case SHELL_DO_LEFT:     WmSnap(w, WM_SNAP_LEFT); break;
    case SHELL_DO_RIGHT:    WmSnap(w, WM_SNAP_RIGHT); break;
    }
    DesktopUnlock();
    return ok;
}

static UINT64 give_tray(UINT64 ptr)
{
    NovaShellTray *o = kzalloc(SHELL_TRAY_MAX * sizeof(*o));
    UmTrayView v[SHELL_TRAY_MAX];
    if (!o) return 0;
    DesktopLock();
    int n = UmTrayList(v, SHELL_TRAY_MAX);
    for (int i = 0; i < n; i++) {
        o[i].slot = v[i].slot;
        o[i].pixels = v[i].gen;
        ksnprintf(o[i].tip, sizeof(o[i].tip), "%s", v[i].tip);
    }
    DesktopUnlock();
    bool ok = give(ptr, o, (size_t)n * sizeof(*o));
    kfree(o);
    return ok ? (UINT64)n : 0;
}

static UINT64 give_tray_pixels(int slot, UINT64 ptr)
{
    size_t bytes = SHELL_ICON_PX * SHELL_ICON_PX * sizeof(UINT32);
    UINT32 *px = kmalloc(bytes);
    if (!px) return 0;
    DesktopLock();
    bool ok = UmTrayPixels(slot, px);
    DesktopUnlock();
    ok = ok && give(ptr, px, bytes);
    kfree(px);
    return ok;
}

static UINT64 give_balloon(UINT64 ptr)
{
    NovaShellBalloon o;
    UmBalloonView v;
    memset(&o, 0, sizeof(o));
    DesktopLock();
    bool ok = UmTrayBalloon(&v);
    if (ok) {
        o.slot = v.slot;
        o.seq = v.seq;
        o.flags = v.flags;
        o.toast = v.toast;
        o.pixels = v.px != NULL;
        ksnprintf(o.title, sizeof(o.title), "%s", v.title);
        ksnprintf(o.text, sizeof(o.text), "%s", v.text);
    }
    DesktopUnlock();
    return ok && give(ptr, &o, sizeof(o));
}

static UINT64 give_tasks(int id, UINT64 ptr)
{
    NovaShellTasks *o = kzalloc(sizeof(*o));
    if (!o) return 0;
    DesktopLock();
    WND *w = WmWindowById(id);
    if (w) {
        UINT32 ids[SHELL_THUMB_MAX];
        const char *tips[SHELL_THUMB_MAX];
        UmJumpView v[SHELL_JUMP_MAX];
        o->nthumb = UmThumbButtons(w, ids, tips, SHELL_THUMB_MAX);
        for (int i = 0; i < o->nthumb; i++) {
            o->thumb[i].id = ids[i];
            ksnprintf(o->thumb[i].tip, sizeof(o->thumb[i].tip), "%s", tips[i]);
        }
        o->njump = UmJumpTasks(w, v, SHELL_JUMP_MAX);
        for (int i = 0; i < o->njump; i++) {
            ksnprintf(o->jump[i].title, sizeof(o->jump[i].title), "%s", v[i].title);
            ksnprintf(o->jump[i].path, sizeof(o->jump[i].path), "%s", v[i].path);
            ksnprintf(o->jump[i].args, sizeof(o->jump[i].args), "%s", v[i].args);
        }
    }
    DesktopUnlock();
    bool ok = w && give(ptr, o, sizeof(*o));
    kfree(o);
    return ok;
}

static UINT64 next_open(UINT64 ptr)
{
    DesktopLock();
    char *path = g_nopen ? g_open[0] : NULL;
    if (path) memmove(g_open, g_open + 1, (size_t)--g_nopen * sizeof(g_open[0]));
    DesktopUnlock();
    bool ok = path && give(ptr, path, strlen(path) + 1);
    kfree(path);
    return ok;
}

/* NovaOS's own programs that change the PC.  The user opens them at the
 * desktop itself, so UAC does not ask: Settings and the App Store have a
 * full token where the account is an administrator's, and the installer
 * and the first-boot setup the rights of the sign-in */
static UINT64 start_own(UINT64 ptr)
{
    static const struct { const char *exe; bool (*start)(RamNode *, const char *, RamNode *); } own[] = {
        { "novasettings.exe", UmSpawnDetachedFull }, { "novastore.exe", UmSpawnDetachedFull },
        { "novasetup.exe", UmSpawnDetachedOwn }, { "welcome.exe", UmSpawnDetachedOwn },
    };
    char *cmd = kmalloc(SHELL_PATH), path[64];
    bool ok = false;
    if (!cmd || !get(cmd, ptr, SHELL_PATH)) { kfree(cmd); return 0; }
    cmd[SHELL_PATH - 1] = '\0';
    for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); i++) {
        size_t n = strlen(own[i].exe);
        if (strncmp(cmd, own[i].exe, n) || (cmd[n] && cmd[n] != ' ')) continue;
        ksnprintf(path, sizeof(path), "\\Windows\\System32\\%s", own[i].exe);
        DesktopLock();
        RamNode *exe = RamfsResolve(NULL, path);
        ok = exe && own[i].start(exe, cmd, exe->parent);
        DesktopUnlock();
    }
    kfree(cmd);
    return ok;
}

UINT64 ShellCtl(UINT64 arg, UINT64 op, UINT64 ptr)
{
    if (!um_is_shell()) return 0;
    if (op == SHELL_WAIT) return wait_news(ptr);
    if (um_session_rid() != UmCurrentSession()) return 0;       /* (switched away from: nothing here is its) */
    UINT64 rv = 1;
    INT32 hear[3];
    NovaShellPlace places[SHELL_TRAY_MAX];
    switch (op) {
    case SHELL_WINDOWS:     return give_windows(ptr);
    case SHELL_BADGE:       return give_badge((int)arg, ptr);
    case SHELL_ICON:        return take_icon((int)arg, ptr);
    case SHELL_TITLE:       return take_title((int)arg, ptr);
    case SHELL_DO:          return window_do((int)arg, ptr);
    case SHELL_TRAY:        return give_tray(ptr);
    case SHELL_TRAY_PIXELS: return give_tray_pixels((int)arg, ptr);
    case SHELL_BALLOON:     return give_balloon(ptr);
    case SHELL_TASKS:       return give_tasks((int)arg, ptr);
    case SHELL_OPEN:        return next_open(ptr);
    case SHELL_START:       return start_own(ptr);
    case SHELL_TRAY_HEAR:
        if (!get(hear, ptr, sizeof(hear))) return 0;
        break;
    case SHELL_TRAY_PLACES:
        if (arg > SHELL_TRAY_MAX || !get(places, ptr, arg * sizeof(places[0]))) return 0;
        break;
    }
    DesktopLock();
    switch (op) {
    case SHELL_TRAY_HEAR:    UmTrayEvent((int)arg, (UINT32)hear[0], hear[1], hear[2]); break;
    case SHELL_TRAY_PLACES:
        memcpy(g_places.p, places, arg * sizeof(places[0]));
        g_places.n = (int)arg;
        break;
    case SHELL_BALLOON_END:  UmTrayBalloonEnd((UINT32)arg); break;
    case SHELL_THUMB_CLICK:  UmThumbClick(WmWindowById((int)arg), (UINT32)ptr); break;
    case SHELL_THEME:        WmSetAcrylic(arg != 0); break;
    case SHELL_SWITCH_USER:  LogonSwitchTo((UINT32)arg); break;
    case SHELL_SHOW_DESKTOP: WmShowDesktopToggle(); break;
    default:                 rv = 0; break;
    }
    DesktopUnlock();
    return rv;
}
