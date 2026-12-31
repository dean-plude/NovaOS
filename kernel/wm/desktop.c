/*
 * desktop.c — the desktop loop (see desktop.h)
 *
 * What is here must be the kernel's: the keyboard, the mouse, touch and
 * pens and which program gets them, the keys the desktop takes for itself
 * (Win, Win+arrows, Alt+Tab), display modes, power, and drawing the frames
 * (wm.c).  What the user sees around the windows is novashell.exe's
 * (shell.h), and the sign-in screen and UAC's prompt are logonui.exe's
 * (logon.h).
 */

#include "../um/um.h"
#include "desktop.h"
#include "logon.h"
#include "shell.h"
#include "../hal/display.h"
#include "../fs/ramfs.h"
#include "../fs/setup.h"
#include "../fs/update.h"
#include "wm.h"
#include "input.h"
#include "kbdlayout.h"
#include "tablet.h"
#include "../gdi/gdi.h"
#include "../ke/printf.h"
#include "../ke/scheduler.h"
#include "../ke/smp.h"
#include "../lib/string.h"
#include "../hal/ps2.h"
#include "../ke/timezone.h"
#include "../hal/acpi.h"
#include "../hal/aml.h"
#include "../ke/sleep.h"
#include "../arch/x86_64/cpu.h"
#include "../arch/x86_64/apic.h"
#include "../net/net.h"
#include "../drivers/audio.h"
#include "../drivers/virtio_input.h"
#include "../drivers/gamepad.h"
#include "../../userland/include/novalogon.h"
#include "../../userland/include/novashell.h"

static bool g_ready;

/* -----------------------------------------------------------------------
 * Power: the power button and NtShutdownSystem/ExitWindowsEx
 * all end up here, on the desktop thread, which owns the screen and drive C:
 * ----------------------------------------------------------------------- */
static volatile UINT64 g_desktop_beat;             /* the desktop loop's last pass */
static volatile int    g_power_req;                /* POWER_* from another thread */
static volatile UINT32 g_sleeps;                   /* sleep requests carried out */
static volatile bool   g_slept;                    /* ... and whether the last one slept */
static volatile bool   g_sleeping;                 /* (the watchdog's clock jumps meanwhile) */

/* The machine is going: logonui.exe says so on the screen, and then, or
 * when it has not for LEAVE_TICKS, it goes (leave_poll) */
#define LEAVE_TICKS 300
static struct { int what; UINT64 until, shown; bool stayed; } g_leaving;

static void power_now(int what)
{
    NetShutdown();                                  /* (a DHCPv6 Release to the server) */
    UmSaveAll();
    if (what == POWER_RESTART) AcpiReset();
    AcpiPowerOff();
    kprintf("[SHELL] The machine didn't power off\n");
}

static void halt(void)
{
    cli();
    for (;;) hlt();
}

static void power_leave(int what)
{
    if (g_leaving.what) return;                     /* (it is going already) */
    kprintf(what == POWER_RESTART ? "[SHELL] Restarting\n" : "[SHELL] Shutting down\n");
    if (!g_desktop_beat || !g_ready) { power_now(what); halt(); }
    g_leaving.what = what;
    g_leaving.until = sched_ticks() + LEAVE_TICKS;
    WmCursorOff();
    LogonLeave(what == POWER_RESTART ? LOGON_RESTARTING : LOGON_SHUTTING_DOWN);
}

static void leave_poll(void)
{
    UINT64 now = sched_ticks();
    if (!g_leaving.shown && LogonLeaveShown()) g_leaving.shown = now;    /* (this pass of the loop draws it) */
    if (now < g_leaving.until && !(g_leaving.shown && now - g_leaving.shown >= 5)) return;
    if (g_leaving.stayed) halt();
    power_now(g_leaving.what);
    g_leaving.stayed = true;                        /* (that is the last thing it says) */
    g_leaving.until = sched_ticks() + LEAVE_TICKS;
    g_leaving.shown = 0;
    LogonLeave(LOGON_OFF);
}

/* Sleep (S3): drive C: is saved first, in case the machine never wakes */
static bool power_sleep(void)
{
    kprintf("[SHELL] Sleeping\n");
    UmSaveAll();
    g_sleeping = true;
    bool ok = SleepEnter();
    sched_sleep_tick();                           /* the tick count catches up */
    g_desktop_beat = sched_ticks();
    g_sleeping = false;
    if (ok) {
        WmCursorHide();
        WmInvalidateBackground();
        WmInvalidate();
        WmCursorShow(WmCursorX(), WmCursorY());
    } else {
        kprintf("[SHELL] Sleep failed\n");
    }
    return ok;
}

bool DesktopPowerRequest(int what)
{
    if (!g_desktop_beat) {                        /* no desktop loop: do it here */
        DesktopLock();
        if (what == POWER_SLEEP) { bool ok = power_sleep(); DesktopUnlock(); return ok; }
        power_leave(what);
    }
    UINT32 n = g_sleeps;
    __atomic_store_n(&g_power_req, what, __ATOMIC_RELEASE);
    if (what != POWER_SLEEP) return true;
    while (g_sleeps == n) sched_sleep_tick();     /* until the machine is awake again */
    return g_slept;
}

/* The desktop loop: a pending request, the power button (which shuts
 * down, as Windows does by default), closing the lid (which sleeps) or a
 * thermal zone that got too hot (sleep at _HOT, shut down at _CRT) */
static void power_poll(void)
{
    if (g_leaving.what) { leave_poll(); return; }
    if (AcpiPowerButtonPressed()) {
        kprintf("[SHELL] Power button pressed\n");
        power_leave(POWER_SHUTDOWN);
    }
    int heat = AmlThermalRequest();
    if (heat == AML_THERMAL_SHUTDOWN) power_leave(POWER_SHUTDOWN);
    if (AmlLidClosedEvent() && SleepSupported()) {
        kprintf("[SHELL] Lid closed: sleeping\n");
        g_slept = power_sleep();
    } else if (heat == AML_THERMAL_SLEEP && SleepSupported()) {
        g_slept = power_sleep();
    }
    int req = __atomic_exchange_n(&g_power_req, POWER_NONE, __ATOMIC_ACQ_REL);
    if (req == POWER_RESTART || req == POWER_SHUTDOWN) power_leave(req);
    else if (req == POWER_SLEEP) {
        g_slept = power_sleep();
        __atomic_fetch_add(&g_sleeps, 1, __ATOMIC_RELEASE);
    }
}

/* -----------------------------------------------------------------------
 * Alt+Tab (novashell.exe shows it)
 * ----------------------------------------------------------------------- */
static struct { bool on; int n, sel; int ids[WM_MAX_WINDOWS]; } g_switch;

static void switch_show(void) { ShellSwitcher(g_switch.ids, g_switch.on ? g_switch.n : 0, g_switch.sel); }

static void switch_begin(bool backwards)
{
    WND *wins[WM_MAX_WINDOWS];
    int n = WmListWindows(wins, WM_MAX_WINDOWS);
    if (!n) return;
    g_switch.n = n;
    for (int i = 0; i < n; i++) g_switch.ids[i] = wins[i]->id;
    g_switch.sel = n > 1 ? (backwards ? n - 1 : 1) : 0;
    g_switch.on = true;
    switch_show();
}

static void switch_step(bool backwards)
{
    if (!g_switch.n) return;
    g_switch.sel = (g_switch.sel + (backwards ? g_switch.n - 1 : 1)) % g_switch.n;
    switch_show();
}

static void switch_end(bool commit)
{
    if (!g_switch.on) return;
    g_switch.on = false;
    switch_show();
    if (commit) {
        WND *w = WmWindowById(g_switch.ids[g_switch.sel]);
        if (w) WmSetActive(w);
    }
}

/* -----------------------------------------------------------------------
 * Public API
 * ----------------------------------------------------------------------- */
/* The primary monitor without the room the dock has */
static GdiRect work_area(void) { return RECT(0, 0, GdiScreenW(), GdiScreenH() - SHELL_DOCK); }

void DesktopInitialize(void)
{
    if (GdiScreenW() <= 0 || GdiScreenH() <= 0) {
        g_ready = false;
        kprintf("[SHELL] No framebuffer; desktop shell disabled\n");
        return;
    }
    g_ready = true;
    WmSetWorkArea(work_area());
}

bool DesktopAvailable(void) { return g_ready; }

static UINT8 g_secure_keys[32];                 /* keys pressed while the sign-in screen or a prompt showed, by scancode (+128: E0) */
static UINT8 g_secure_stale[32];                /* of those, the ones held when the one now showing opened */
static UINT32 g_secure_seen;                    /* (the one showing at the last key: LogonSerial) */

/* Where Windows keeps each display's settings: ...\Video\{GUID}\0000 for the
 * first, 0001 for the second, ... (DefaultSettings.* and, for the others,
 * Attach.RelativeX/Y: the position next to the primary) */
#define VIDEO_KEY "Machine\\SYSTEM\\CurrentControlSet\\Control\\Video\\{NovaOS-Display}\\000"

static void video_key(int head, char *out, int n)
{
    ksnprintf(out, n, "%s%d", VIDEO_KEY, head);
}

void DesktopSaveHeadMode(int head, int w, int h)
{
    char key[96];
    video_key(head, key, sizeof(key));
    DisplayHeadSetDefaultMode(head, w, h);
    um_registry_set_dword(key, "DefaultSettings.XResolution", (UINT32)w);
    um_registry_set_dword(key, "DefaultSettings.YResolution", (UINT32)h);
    um_registry_set_dword(key, "DefaultSettings.BitsPerPel", 32);
}

void DesktopSaveDisplayMode(int w, int h) { DesktopSaveHeadMode(0, w, h); }

void DesktopRestoreDisplayMode(void)
{
    for (int head = 0; head < DisplayHeadCount(); head++) {
        char key[96];
        UINT32 w, h, x, y;
        video_key(head, key, sizeof(key));
        UINT32 dpi;
        if (um_registry_get_dword(key, "LogPixels", &dpi) && dpi != 96) {
            GdiSetMonitorDpi(head, (int)dpi);
            kprintf("[DISPLAY] Display %d: %u DPI for DPI-aware programs\n", head + 1, dpi);
        }
        if (head > 0 && um_registry_get_dword(key, "Attach.RelativeX", &x) &&
            um_registry_get_dword(key, "Attach.RelativeY", &y)) {
            GdiSetMonitorOrigin(head, (int)x, (int)y);
            kprintf("[DISPLAY] Display %d goes at (%d, %d)\n", head + 1, (int)x, (int)y);
        }
        if (!um_registry_get_dword(key, "DefaultSettings.XResolution", &w) ||
            !um_registry_get_dword(key, "DefaultSettings.YResolution", &h))
            continue;
        DisplayMode cur = DisplayHeadMode(head);
        if (cur.w == (int)w && cur.h == (int)h) { DisplayHeadSetDefaultMode(head, cur.w, cur.h); continue; }
        if (!DisplayHeadModeSupported(head, (int)w, (int)h)) {
            kprintf("[DISPLAY] The saved mode %ux%u is not available on display %d\n", w, h, head + 1);
            continue;
        }
        if (DisplayHeadSetMode(head, (int)w, (int)h)) {
            DisplayHeadSetDefaultMode(head, (int)w, (int)h);
            if (head == 0) kprintf("[DISPLAY] Restored the saved mode %ux%u\n", w, h);
            else kprintf("[DISPLAY] Restored the saved mode %ux%u on display %d\n", w, h, head + 1);
        }
    }
}

/* After a mode or layout change (under the desktop lock): the GDI reads
 * the screens again and the windows are laid out anew (the shell hears of it).
 * @ow, @oh, @os: the primary's logical size and the scale before. */
static void relayout(int ow, int oh, int os)
{
    GdiDisplayChanged();
    WmSetWorkArea(work_area());
    WmDisplayChanged(ow, oh, os);
    WmInvalidateBackground();
}

bool DesktopSetHeadMode(int head, int w, int h)
{
    if (!g_ready) return false;
    DesktopLock();
    DisplayMode cur = DisplayHeadMode(head);
    if (cur.w == w && cur.h == h) { DesktopUnlock(); return true; }
    int ow = GdiScreenW(), oh = GdiScreenH(), os = GdiScale();
    WmCursorHide();
    bool ok = DisplayHeadSetMode(head, w, h);
    relayout(ow, oh, os);                     /* on failure the old mode is back */
    DesktopUnlock();
    if (ok) {
        DisplayMode m = DisplayCurrentMode();
        UmGuiDisplayChanged(m.w, m.h);        /* WM_DISPLAYCHANGE to programs */
    }
    kprintf("[SHELL] Display %d mode %dx%d %s (desktop %dx%d)\n", head + 1, w, h, ok ? "set" : "refused",
            GdiScreenW(), GdiScreenH());
    return ok;
}

bool DesktopSetDisplayMode(int w, int h) { return DesktopSetHeadMode(0, w, h); }

/* Desktop loop (under the desktop lock): monitors plugged in or unplugged
 * (a virtio GPU's outputs).  The desktop is laid out again: a new monitor
 * goes to the right of the others, the windows on one that went move to
 * the nearest one left (WmDisplayChanged keeps every window on a
 * monitor), and programs get WM_DISPLAYCHANGE. */
static void monitors_poll(void)
{
    UINT32 gone;
    int ow = GdiScreenW(), oh = GdiScreenH(), os = GdiScale(), before = GdiMonitorCount();
    if (!DisplayPoll(&gone)) return;
    GdiCursorForget();                        /* (the screen it was on may be gone) */
    for (int i = GDI_MAX_MONITORS - 1; i > 0; i--)
        if (gone & (1u << i)) GdiForgetMonitor(i);
    WmCursorHide();
    relayout(ow, oh, os);
    DisplayMode m = DisplayCurrentMode();
    UmGuiDisplayChanged(m.w, m.h);            /* WM_DISPLAYCHANGE to programs */
    kprintf("[SHELL] Monitors: %d (were %d)\n", GdiMonitorCount(), before);
}

bool DesktopSetMonitorOrigin(int i, int x, int y, bool save)
{
    if (!g_ready || i <= 0 || i >= GdiMonitorCount()) return false;
    DesktopLock();
    int ow = GdiScreenW(), oh = GdiScreenH(), os = GdiScale();
    WmCursorHide();
    GdiSetMonitorOrigin(i, x, y);
    relayout(ow, oh, os);
    GdiRect r = GdiMonitorRect(i);
    DesktopUnlock();
    if (save) {
        char key[96];
        video_key(i, key, sizeof(key));
        um_registry_set_dword(key, "Attach.RelativeX", (UINT32)r.x);
        um_registry_set_dword(key, "Attach.RelativeY", (UINT32)r.y);
        um_registry_set_dword(key, "Attach.ToDesktop", 1);
    }
    DisplayMode m = DisplayCurrentMode();
    UmGuiDisplayChanged(m.w, m.h);
    kprintf("[SHELL] Display %d at (%d, %d)%s\n", i + 1, r.x, r.y, r.x == x && r.y == y ? "" : " (moved to touch the others)");
    return r.x == x && r.y == y;
}

void DesktopSetMonitorDpi(int head, int dpi, bool save)
{
    DesktopLock();
    GdiSetMonitorDpi(head, dpi);
    int now = GdiMonitorDpi(head);
    DesktopUnlock();
    if (save) {
        char key[96];
        video_key(head, key, sizeof(key));
        um_registry_set_dword(key, "LogPixels", (UINT32)(dpi >= 144 ? 192 : 96));
    }
    UmGuiDpiChanged();
    kprintf("[SHELL] Display %d: %d DPI for DPI-aware programs (asked for %d)\n", head + 1, now, dpi);
}

/* ---- keyboard ---- */
static bool g_win_down, g_win_used;

/* ---- Touch screens ----
 *
 * The drivers post each contact that changed (INPUT_TOUCH, in slots) and
 * then the frame's end.  A contact belongs to the window it touched down
 * on: in a program's client area (WND.on_touch) the program gets it
 * (WM_POINTER* or WM_TOUCH, user32 decides); anywhere else the primary
 * contact (the first one down) works the mouse, its left button held
 * while it touches, so the dock and menus work by touch. */
static struct { bool changed, down; INT32 rx, ry; } g_tnew[TOUCH_MAX];
typedef struct { bool down, primary, prog; int win; int x, y; INT32 rx, ry; } TouchContact;
static TouchContact g_tc[TOUCH_MAX];

static void touch_frame(void)
{
    WmTouch out[TOUCH_MAX];
    int wins[TOUCH_MAX], n = 0;
    bool any_down = false;
    for (int s = 0; s < TOUCH_MAX; s++) if (g_tc[s].down) any_down = true;
    int sw = GdiScreenW(), sh = GdiScreenH();
    for (int s = 0; s < TOUCH_MAX; s++) {
        if (!g_tnew[s].changed) continue;
        g_tnew[s].changed = false;
        TouchContact *c = &g_tc[s];
        bool down = g_tnew[s].down;
        UINT8 flags;
        if (down) {
            c->rx = g_tnew[s].rx; c->ry = g_tnew[s].ry;
            c->x = (int)((INT64)c->rx * (sw - 1) / 65535);
            c->y = (int)((INT64)c->ry * (sh - 1) / 65535);
        }
        if (down && !c->down) {
            bool caption;
            WND *w = WmWindowAt(c->x, c->y, &caption);
            c->primary = !any_down;
            any_down = true;
            c->prog = w && !caption && w->on_touch && !w->disabled;
            c->win = c->prog ? w->id : 0;
            if (c->prog && !w->no_activate && (!w->active || !w->visible)) WmSetActive(w);
            flags = WM_TOUCH_DOWN;
        } else if (down) {
            flags = WM_TOUCH_MOVE;
        } else if (c->down) {
            flags = WM_TOUCH_UP;
        } else {
            continue;
        }
        c->down = down;
        if (c->primary) flags |= WM_TOUCH_PRIMARY;
        if (c->prog) {
            out[n].id = (UINT8)s; out[n].flags = flags; out[n].x = c->x; out[n].y = c->y;
            wins[n++] = c->win;
        } else if (c->primary) {                 /* the mouse, where it is */
            InputEvent m;
            memset(&m, 0, sizeof(m));
            m.type = INPUT_MOUSE;
            m.absolute = 1;
            m.dx = c->rx; m.dy = c->ry;
            m.buttons = down ? MOUSE_LEFT : 0;
            InputPost(&m);
        }
    }
    /* Each window gets its own contacts, in one call */
    for (int i = 0; i < n; i++) {
        if (!wins[i]) continue;
        WmTouch mine[TOUCH_MAX];
        int k = 0, win = wins[i];
        for (int j = i; j < n; j++) if (wins[j] == win) { mine[k++] = out[j]; wins[j] = 0; }
        WND *w = WmWindowById(win);
        if (w && w->on_touch) w->on_touch(w, mine, k);
    }
}

static void touch_event(const InputEvent *ev)
{
    if (ev->contact == TOUCH_FRAME) { touch_frame(); return; }
    if (ev->contact >= TOUCH_MAX) return;
    g_tnew[ev->contact].changed = true;
    g_tnew[ev->contact].down = ev->pressed != 0;
    if (ev->pressed) { g_tnew[ev->contact].rx = ev->dx; g_tnew[ev->contact].ry = ev->dy; }
}

/* Volume and power keys (USB consumer and system control, or PS/2 E0
 * codes) act system-wide, as Windows' shell makes them; the volume keys
 * still reach the focused program too (VK_VOLUME_*, WM_APPCOMMAND) */
static void system_key(const KeyEvent *k)
{
    if (!k->pressed || !k->extended) return;
    UINT32 l, r;
    bool mute;
    switch (k->scancode) {
    case KEY_VOL_UP: case KEY_VOL_DOWN: {
        AudioGetMaster(0, 0, &l, &r, &mute);
        INT32 v = (INT32)(l > r ? l : r) + (k->scancode == KEY_VOL_UP ? 1311 : -1311);   /* 2% a press */
        if (v < 0) v = 0;
        if (v > 65536) v = 65536;
        AudioSetMaster(0, 0, (UINT32)v, (UINT32)v, false);
        kprintf("[SHELL] Volume %d%%\n", (int)((v * 100 + 32768) / 65536));
        break;
    }
    case KEY_MUTE:
        AudioGetMaster(0, 0, &l, &r, &mute);
        AudioSetMaster(0, 0, l, r, !mute);
        kprintf("[SHELL] Volume %s\n", mute ? "unmuted" : "muted");
        break;
    case KEY_SLEEP:
        if (SleepSupported()) __atomic_store_n(&g_power_req, POWER_SLEEP, __ATOMIC_RELEASE);
        break;
    case KEY_POWER:
        kprintf("[SHELL] Power key pressed\n");
        __atomic_store_n(&g_power_req, POWER_SHUTDOWN, __ATOMIC_RELEASE);
        break;
    }
}

static void desktop_key(const KeyEvent *k)
{
    static bool held[256];                      /* (auto-repeat, for MOD_NOREPEAT hot keys) */
    int ki = (k->scancode & 0x7F) | (k->extended ? 0x80 : 0);
    bool repeat = k->pressed && held[ki];
    held[ki] = k->pressed;
    system_key(k);
    bool win_key = k->extended && k->scancode == KEY_LWIN;

    if (!k->pressed) {
        if (win_key) {
            g_win_down = false;
            if (!g_win_used) ShellAsk(SHELL_ASK_START);
            return;
        }
        if (k->scancode == KEY_ALT && g_switch.on) { switch_end(true); return; }
        WmKey(k);                               /* releases: to windows that want them */
        return;
    }

    if (win_key) { g_win_down = true; g_win_used = false; return; }

    /* Alt+Tab (Shift reverses), Esc cancels */
    if (k->alt && k->scancode == KEY_TAB && !k->extended) {
        if (!g_switch.on) { ShellAsk(SHELL_ASK_CLOSE); switch_begin(k->shift); }
        else switch_step(k->shift);
        return;
    }
    if (g_switch.on) {
        if (k->scancode == KEY_ESC) switch_end(false);
        return;
    }

    /* Ctrl+Shift+Esc: Task Manager, as on Windows (open already: to the front) */
    if (k->ctrl && k->shift && !k->alt && k->scancode == KEY_ESC && !k->extended) {
        kprintf("[APPS] Ctrl+Shift+Esc: Task Manager\n");
        ShellAsk(SHELL_ASK_CLOSE);
        ShellOpen("nova-app:taskmgr");
        return;
    }

    /* Ctrl+K: search, as the Aurora theme's search box says */
    if (WmAcrylic() && k->ctrl && !k->alt && !k->altgr && (k->ch == 'k' || k->ch == 'K')) {
        ShellAsk(SHELL_ASK_SEARCH);
        return;
    }

    /* A program's RegisterHotKey combination (ShareX's Print Screen) */
    if (k->pressed && UmGuiHotkey(k->scancode, k->extended,
                    (k->alt ? 1u : 0) | (k->ctrl ? 2u : 0) | (k->shift ? 4u : 0) | (g_win_down ? 8u : 0), repeat)) {
        if (g_win_down) g_win_used = true;
        return;
    }

    /* Win+key shortcuts */
    if (g_win_down) {
        g_win_used = true;
        WND *a = WmShellActive() ? NULL : WmActiveWindow();
        if (k->extended) {
            if (a && k->scancode == KEY_LEFT)  WmSnap(a, a->snapped && a->frame.x > WmWorkAreaFor(a->frame).x ? WM_SNAP_RESTORE : WM_SNAP_LEFT);
            if (a && k->scancode == KEY_RIGHT) WmSnap(a, a->snapped && a->frame.x == WmWorkAreaFor(a->frame).x ? WM_SNAP_RESTORE : WM_SNAP_RIGHT);
            if (a && k->scancode == KEY_UP)    WmSnap(a, WM_SNAP_MAX);
            if (a && k->scancode == KEY_DOWN) {
                if (a->maximized || a->snapped) WmSnap(a, WM_SNAP_RESTORE);
                else if (a->style & WS_MINMAXBTN) WmMinimize(a);
            }
            return;
        }
        switch (k->ch | 0x20) {
        case 'e': ShellAsk(SHELL_ASK_CLOSE); ShellOpen("nova-app:explorer"); break;
        case 'd': ShellAsk(SHELL_ASK_CLOSE); WmShowDesktopToggle(); break;
        case 's': ShellAsk(SHELL_ASK_SEARCH); break;
        case 'l': ShellAsk(SHELL_ASK_CLOSE); LogonLock(); break;       /* lock the screen */
        }
        return;
    }
    WmKey(k);
}

/* The window that a program has the keyboard for while Start is on its
 * way (ShellWaiting) does not get what is typed: that waits here */
#define HELD_MAX 128
static InputEvent g_held[HELD_MAX];
static int g_nheld;

/* Window-manager event loop (runs as the 'desktop' kernel thread).
 * Polls PS/2, moves the cursor with save-under, routes input, and
 * recomposites whenever something changed (or once per minute for the
 * clock). */
/* Raw Input (gamepad.h's PAD_RAW_MOUSE and PAD_RAW_KEYBOARD): each mouse
 * event as Windows' RAWMOUSE, with the buttons that went down or up as
 * RI_MOUSE_* flags and a wheel's turn; a turn of the horizontal wheel is
 * a block of its own (the two share usButtonData) */
static void raw_mouse(const InputEvent *ev)
{
    static UINT8 held;
    PadRawMouse m;
    memset(&m, 0, sizeof(m));
    m.flags = ev->absolute ? 1 : 0;                 /* MOUSE_MOVE_ABSOLUTE */
    m.x = ev->dx;
    m.y = ev->dy;
    UINT8 now = ev->buttons & 0x1F, changed = now ^ held;
    for (int b = 0; b < 5; b++)                     /* left, right, middle, back, forward: down 1, up 2 */
        if (changed & (1u << b)) m.button_flags |= (UINT16)((now & (1u << b) ? 1u : 2u) << (2 * b));
    held = now;
    m.raw_buttons = now;
    if (ev->dz) { m.button_flags |= 0x0400; m.button_data = (INT16)(ev->dz * 120); }   /* RI_MOUSE_WHEEL */
    if (m.flags || m.x || m.y || m.button_flags) PadRawInput(PAD_RAW_MOUSE, &m, sizeof(m));
    if (ev->dw) {
        memset(&m, 0, sizeof(m));
        m.button_flags = 0x0800;                    /* RI_MOUSE_HWHEEL */
        m.button_data = (INT16)(ev->dw * 120);
        m.raw_buttons = now;
        PadRawInput(PAD_RAW_MOUSE, &m, sizeof(m));
    }
}

/* ... and each key as RAWKEYBOARD, with the message a program's window
 * gets for it (um_gui.c's gui_key) */
static void raw_key(const InputEvent *ev, const KeyEvent *k)
{
    PadRawKey r;
    memset(&r, 0, sizeof(r));
    r.make = ev->scancode;
    r.flags = (UINT16)((ev->pressed ? 0 : 1) | (ev->extended ? 2 : 0));   /* RI_KEY_BREAK, RI_KEY_E0 */
    r.vkey = (UINT16)(UmScancodeToVk(ev->scancode, ev->extended) & 0xFF);
    bool sys = k && !k->altgr && ((k->alt && !k->ctrl) || r.vkey == 0x12 || r.vkey == 0x79);
    r.message = ev->pressed ? (sys ? 0x0104 : 0x0100) : (sys ? 0x0105 : 0x0101);
    PadRawInput(PAD_RAW_KEYBOARD, &r, sizeof(r));
}

/* Watchdog (called from the timer tick): when the desktop loop has not come
 * round for 3 seconds, log where its thread is, once per stall. */
static Thread *volatile g_desktop_kt;

void DesktopWatchdog(UINT64 now)
{
    static UINT64 reported;
    Thread *kt = g_desktop_kt;
    if (!kt || g_sleeping || now - g_desktop_beat < 300 || reported == g_desktop_beat) return;
    reported = g_desktop_beat;
    bkl_stall_check();
    extern char __text_end[];
    Thread *who[2] = { kt, DesktopLockOwner() };
    for (int i = 0; i < 2; i++) {
        Thread *th = who[i];
        if (!th || (i && th == kt)) continue;
        kprintf("[WATCHDOG] %s: '%s' (TID %llu, state %d); kernel return addresses:\n",
                i ? "the desktop lock is held by" : "the desktop has not responded for 3 s", th->name,
                (unsigned long long)th->tid, th->state);
        if (th->state == THREAD_WAITING && th->in_sleepers) {
            /* A timed sleep that did not end: whose timer, and when it was
             * due (a Hyper-V host showed the desktop asleep for 3 s) */
            UINT64 tsc = rdtsc(), armed = sched_timer_armed(th->sleep_cpu);
            kprintf("[WATCHDOG]   asleep on CPU %u (tick %s) until tick %llu, now %llu; its timer is armed %lld ms from now\n",
                    th->sleep_cpu, sched_tick_stopped(th->sleep_cpu) ? "stopped" : "running",
                    (unsigned long long)th->wake_tick, (unsigned long long)now,
                    g_tsc_per_tick ? (long long)(armed - tsc) / (long long)(g_tsc_per_tick / 10) : 0);
        }
        UINT64 *sp = (UINT64 *)(uintptr_t)th->context.rsp;
        UINT64 *top = (UINT64 *)((uintptr_t)th->kernel_stack + th->stack_size);
        for (int n = 0; sp < top && n < 24; sp++)
            if (*sp >= 0xffffffff80000000ull && *sp < (UINT64)(uintptr_t)__text_end) { kprintf("  %llx\n", *sp); n++; }
    }
}

/* What a program may have changed in the registry: the time zone (Welcome, tzutil) */
static void follow_settings(void)
{
    static UINT32 seen;
    static int zone = -1;
    UINT32 gen = um_registry_generation();
    if (gen == seen) return;
    seen = gen;
    int z = TzCurrent();
    if (z != zone && zone >= 0) kprintf("[TZ] Time zone %s (bias %d)\n", TzAt(z)->key, (int)TzAt(z)->bias);
    zone = z;
}

/* A right press no window took: a title bar's shows its window's menu */
static void right_press(int x, int y)
{
    bool caption;
    WND *w = WmWindowAt(x, y, &caption);
    if (!w || w->look.layer) return;
    WmSetActive(w);
    if (caption) ShellMenu(w->id, x, y);
}

/* The next event: what waited for Start first */
static bool next_input(InputEvent *ev)
{
    if (WmSecure()) g_nheld = 0;
    if (g_nheld && !ShellWaiting()) {
        *ev = g_held[0];
        memmove(g_held, g_held + 1, (size_t)--g_nheld * sizeof(g_held[0]));
        return true;
    }
    while (InputPoll(ev)) {
        if (ev->type != INPUT_KEY || WmSecure() || !(g_nheld || ShellWaiting())) return true;
        if (g_nheld < HELD_MAX) g_held[g_nheld++] = *ev;
    }
    return false;
}

/* The programs that run as the system as long as the PC does */
static void start_system(int which, const char *name, const char *cmdline)
{
    char path[64];
    ksnprintf(path, sizeof(path), "\\Windows\\System32\\%s.exe", name);
    RamNode *exe = RamfsResolve(NULL, path);
    if (!exe || !UmSpawnSystem(which, exe, cmdline, exe->parent))
        kprintf("[SHELL] Cannot start %s.exe: %s\n", name, exe ? "out of memory" : "not installed");
}

void DesktopRun(void *arg)
{
    (void)arg;
    if (!g_ready) return;
    g_desktop_kt = sched_current();

    bool services = false;
    start_system(UM_LOGONUI, "logonui", "logonui");
    if (!SetupIsLive()) {
        /* The sign-in screen when an account must be chosen or its
         * password typed (logon.c), which lsass checks; the automatic
         * services start once an account is signed in (services.c) */
        start_system(UM_LSASS, "lsass", "lsass");
        LogonStart();
        services = true;
    }
    VirtioInputInit();                          /* touch screens (polled here) */
    WmComposite();
    WmCursorShow(GdiScreenW() / 2, GdiScreenH() / 2);

    bool   prev_left = false, prev_right = false, prev_mid = false;
    UINT8  prev_side = 0;
    UINT64 last_press = 0;
    int    last_px = -100, last_py = -100;
    UINT32 pen_serial = 0;                      /* the pen's last packet */
    bool   pen_near = false;                    /* ... said it was in range */

    UINT64 last_check = 0;
    bool   signed_in = false;                   /* the first sign-in happened */
    for (;;) {
        g_desktop_beat = sched_ticks();
        /* The window system's lock; the file system's (which program
         * threads take around file access) only for what may use files */
        DesktopLockAlone();
        LogonPoll();
        bool first = services && LogonTakeFirstSignIn();
        if (first || (signed_in && UmSystemEnded(UM_SERVICES))) {   /* (services.exe watches the services; the desktop, it) */
            signed_in = true;
            start_system(UM_SERVICES, "services", first ? "services /autostart" : "services /watch");
        }
        if (UmSystemEnded(UM_LSASS)) {
            kprintf("[SHELL] lsass.exe ended: starting it again\n");
            start_system(UM_LSASS, "lsass", "lsass");
        }
        if (UmSystemEnded(UM_LOGONUI)) {
            kprintf("[SHELL] logonui.exe ended: starting it again\n");
            start_system(UM_LOGONUI, "logonui", "logonui");
        }
        /* an update's first start counts as good once this loop answers
         * with someone signed in or the sign-in screen up (fs/update.h) */
        UpdateDesktopTurn(signed_in || LogonActive());
        ps2_poll();
        VirtioInputPoll();
        monitors_poll();
        if (DisplayTakeMoved()) {               /* (Hyper-V's video memory went elsewhere: hv_video.c) */
            WmCursorHide();
            relayout(GdiScreenW(), GdiScreenH(), GdiScale());
        }
        power_poll();
        if (g_desktop_beat - last_check >= 50) {
            last_check = g_desktop_beat;
            follow_settings();
        }
        ShellPoll(SetupIsLive() || um_session_signed_in(um_session_rid()));

        InputEvent ev;
        bool input = next_input(&ev), files = input;
        if (files) FsLock();                    /* (a click may open a file) */
        for (; input; input = next_input(&ev)) {
            if (ev.type == INPUT_MOUSE && WmSecure()) {     /* (signing in, UAC: the mouse is that screen's) */
                if (ev.absolute) WmCursorMoveAbs(ev.dx, ev.dy);
                else if (ev.dx || ev.dy) WmCursorMoveBy(ev.dx, ev.dy);
                int x = WmCursorX(), y = WmCursorY();
                WmMouseMove(x, y);
                bool left = (ev.buttons & MOUSE_LEFT) != 0;
                WmSetButtons(ev.buttons & 0x1F);
                if (left != prev_left) WmMouseButton(x, y, left ? WM_MOUSE_DOWN : WM_MOUSE_UP);
                prev_left = left;
                prev_right = (ev.buttons & MOUSE_RIGHT) != 0;
                prev_mid = (ev.buttons & MOUSE_MIDDLE) != 0;
            } else if (ev.type == INPUT_MOUSE) {
                raw_mouse(&ev);
                UmSetInputPen(ev.from_pen ? pen_serial : 0);    /* (programs get WM_POINTER* for a pen's) */
                if (ev.absolute) {
                    WmCursorMoveAbs(ev.dx, ev.dy);
                    WmMouseMove(WmCursorX(), WmCursorY());
                } else if (ev.dx || ev.dy) {
                    WmCursorMoveBy(ev.dx, ev.dy);
                    WmMouseMove(WmCursorX(), WmCursorY());
                }
                bool left = (ev.buttons & MOUSE_LEFT) != 0;
                bool right = (ev.buttons & MOUSE_RIGHT) != 0;
                bool mid = (ev.buttons & MOUSE_MIDDLE) != 0;
                int  x = WmCursorX(), y = WmCursorY();
                WmSetButtons(ev.buttons & 0x1F);
                if (ev.dz) WmMouseOther(x, y, WM_MOUSE_WHEEL, ev.dz);
                if (ev.dw) WmMouseOther(x, y, WM_MOUSE_HWHEEL, ev.dw);
                if (mid != prev_mid) WmMouseOther(x, y, mid ? WM_MOUSE_MDOWN : WM_MOUSE_MUP, 0);
                prev_mid = mid;
                UINT8 side = ev.buttons & (MOUSE_X1 | MOUSE_X2);
                for (int b = 0; b < 2; b++) {           /* back, forward */
                    UINT8 bit = b ? MOUSE_X2 : MOUSE_X1;
                    if ((side ^ prev_side) & bit) WmMouseOther(x, y, side & bit ? WM_MOUSE_XDOWN : WM_MOUSE_XUP, b + 1);
                }
                prev_side = side;
                if (left && !prev_left) {
                    UINT64 now = sched_ticks();
                    bool dbl = now - last_press <= 45 &&
                               x - last_px <= 4 && last_px - x <= 4 &&
                               y - last_py <= 4 && last_py - y <= 4;
                    last_press = dbl ? 0 : now;     /* no triple-click */
                    last_px = x; last_py = y;
                    WmMouseButton(x, y, dbl ? WM_MOUSE_DBLCLK : WM_MOUSE_DOWN);
                } else if (!left && prev_left) {
                    WmMouseButton(x, y, WM_MOUSE_UP);
                }
                if (right && !prev_right && !left && !WmMouseOther(x, y, WM_MOUSE_RDOWN, 0)) right_press(x, y);
                if (!right && prev_right) WmMouseOther(x, y, WM_MOUSE_RUP, 0);
                prev_left = left;
                prev_right = right;
                UmSetInputPen(0);
            } else if (ev.type == INPUT_TOUCH) {
                touch_event(&ev);
            } else if (ev.type == INPUT_PEN) {
                pen_serial = TabletPacketIn(&ev);
                if (!ev.pressed && pen_near) {
                    /* out of range: no pointer motion comes, so the window it
                     * was over gets one more move, tagged, for WM_POINTERLEAVE */
                    UmSetInputPen(pen_serial);
                    WmMouseMove(WmCursorX(), WmCursorY());
                    UmSetInputPen(0);
                }
                pen_near = ev.pressed != 0;
            } else if (ev.type == INPUT_KEY) {
                KeyEvent k;
                bool key = InputTranslateKey(&ev, &k);
                /* (the secure desktop: only its screen hears it, and a key
                 * pressed there is its until released, repeats too, so
                 * Alt+Y types no y once the prompt has gone and a held
                 * Alt+N or Enter does not answer the next one) */
                UINT32 kix = (UINT32)(ev.scancode & 0x7F) | (ev.extended ? 0x80u : 0);
                UINT8 bit = (UINT8)(1u << (kix % 8));
                bool held_here = (g_secure_keys[kix / 8] & bit) != 0, on = WmSecure();
                if (on && LogonSerial() != g_secure_seen) {   /* (a new one: keys held from the last one are not its) */
                    for (int i = 0; i < 32; i++) g_secure_stale[i] = g_secure_keys[i];
                    g_secure_seen = LogonSerial();
                }
                if (on || held_here) {
                    bool stale = (g_secure_stale[kix / 8] & bit) != 0;
                    if (ev.pressed) g_secure_keys[kix / 8] |= bit;
                    else { g_secure_keys[kix / 8] &= (UINT8)~bit; g_secure_stale[kix / 8] &= (UINT8)~bit; }
                    if (key && k.extended && k.scancode == KEY_LWIN && !k.pressed) g_win_down = false;   /* (Win+L's) */
                    if (key && LogonActive()) system_key(&k);
                    if (key && on && !(stale && k.pressed)) WmKey(&k);  /* (no repeats of a key pressed before it opened) */
                    continue;
                }
                raw_key(&ev, key ? &k : NULL);
                if (key) desktop_key(&k);
            }
        }
        if (files) FsUnlock();

        WmTick();                               /* (takes the file-system lock as needed) */
        UmPoll();                               /* reclaim exited programs */
        UmUpdateForeground();                   /* (the active window's process) */
        KbdCurrent();                           /* follow a program's change to the keyboard layout */

        if (WmNeedsRedraw()) {
            /* Drawing needs only the desktop lock (built-in apps' painters
             * take the big one back, see WND.paint_lock_free): the other
             * CPUs keep entering the kernel meanwhile.  What draws from
             * files (icons, the desktop's files, Start, most built-in
             * apps' painters) takes the file-system lock itself, only for
             * that: a whole redraw takes 50-100 ms in QEMU without KVM,
             * which file services would otherwise wait out */
            bkl_release();
            WmComposite();              /* redraws the pointer too */
            bkl_acquire();
        }
        DesktopUnlockAlone();
        /* Sleep until the next tick (10 ms: input is collected at the
         * tick) instead of spinning.  Sleeping in the scheduler, not
         * halting the CPU, leaves the CPU to its idle thread, which takes
         * work from busy CPUs meanwhile. */
        sched_sleep_tick();
    }
}

