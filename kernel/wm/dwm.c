/*
 * dwm.c — the kernel's half of drawing the desktop: what dwm.exe asks
 * (novadwm.h, userland/programs/dwm.c)
 *
 * The desktop loop starts one, and again if it ends; until the new one's
 * first frame the screen stays as it was.  wm.c knows what there is to
 * draw, and gdi.c the screens.
 */

#include "dwm.h"
#include "desktop.h"
#include "wm.h"
#include "../ke/probe.h"
#include "../ke/waitq.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../um/um_internal.h"

static WaitQueue g_waitq = WAITQ_INIT;
static volatile bool g_due;                /* something is to be drawn, as of the desktop loop's last pass */
static UINT32 g_pid;                       /* the dwm.exe that draws */

void DwmPoll(void)
{
    if (!WmNeedsRedraw()) return;
    g_due = true;
    waitq_wake(&g_waitq);
}

static bool give(UINT64 ptr, const void *p, size_t n) { return NT_SUCCESS(CopyToUser((void *)(uintptr_t)ptr, p, n)); }
static bool get(void *p, UINT64 ptr, size_t n)        { return NT_SUCCESS(CopyFromUser(p, (const void *)(uintptr_t)ptr, n)); }

/* At most one frame for each pass of the desktop loop (a tick), and the
 * next one only after a pass that begins after the last one was drawn:
 * programs have the processor in between, however long a frame takes */
static UINT64 next_scene(UINT64 ptr)
{
    NovaDwmScene *s = kzalloc(sizeof(*s));
    if (!s) return 0;
    g_due = false;
    if (g_pid != UmCurrent()->pid) { g_pid = UmCurrent()->pid; WmInvalidate(); }    /* (a new one: it has nothing yet) */
    while (!g_due && !um_stopping()) {
        UINT32 gen = waitq_gen(&g_waitq);
        if (!g_due) waitq_wait(&g_waitq, gen, 100);
    }
    if (g_due) {
        DesktopLock();
        WmScene(s);
        DesktopUnlock();
    }
    bool ok = g_due && give(ptr, s, sizeof(*s));
    kfree(s);
    return ok;
}

static UINT64 give_pixels(int id, UINT64 ptr)
{
    NovaDwmPixels q;
    if (!get(&q, ptr, sizeof(q))) return 0;
    GdiRect part = RECT(q.part.x, q.part.y, q.part.w, q.part.h);
    DesktopLock();
    WND *w = WmWindowById(id);
    int k = w ? UmWindowPixels(w, &part, q.out, q.stride, q.rows) : 0;
    DesktopUnlock();
    q.part = (NovaLayerRect){ part.x, part.y, part.w, part.h };
    return k && give(ptr, &q, sizeof(q)) ? (UINT64)k : 0;
}

/* A copy of what a window has at @from: what it was may be freed once the
 * desktop lock is let go */
static UINT64 give_icon(int id, UINT64 ptr)
{
    size_t bytes = WM_ICON_PX * WM_ICON_PX * sizeof(UINT32);
    UINT32 *px = kmalloc(bytes);
    if (!px) return 0;
    DesktopLock();
    WND *w = WmWindowById(id);
    bool ok = w && w->icon;
    if (ok) memcpy(px, w->icon, bytes);
    DesktopUnlock();
    ok = ok && give(ptr, px, bytes);
    kfree(px);
    return ok;
}

static UINT64 give_title(int id, UINT64 ptr)
{
    NovaDwmTitle *t = kmalloc(sizeof(*t));
    if (!t) return 0;
    size_t bytes = 0;
    DesktopLock();
    WND *w = WmWindowById(id);
    if (w && w->drawn.px) bytes = (size_t)w->drawn.w * w->drawn.h;
    if (bytes > sizeof(t->px)) bytes = 0;
    if (bytes) {
        t->w = w->drawn.w;
        t->h = w->drawn.h;
        t->scale = w->drawn.scale;
        memcpy(t->px, w->drawn.px, bytes);
    }
    DesktopUnlock();
    bool ok = bytes && give(ptr, t, sizeof(*t) - sizeof(t->px) + bytes);
    kfree(t);
    return ok;
}

static UINT64 show(UINT64 ptr)
{
    NovaDwmShow s;
    bool bgr;
    if (!get(&s, ptr, sizeof(s))) return 0;
    GdiRect part = RECT(s.part.x, s.part.y, s.part.w, s.part.h);
    DesktopLock();
    bool ok = s.layout && s.layout == GdiLayout(&bgr);
    if (ok) ok = WmShowFrame(s.all ? NULL : &part, s.px, s.twice != 0);
    else WmInvalidate();                                        /* (drawn for the screens as they were) */
    DesktopUnlock();
    return ok;
}

UINT64 DwmCtl(UINT64 arg, UINT64 op, UINT64 ptr)
{
    if (!um_is_system(UM_DWM)) return 0;
    switch (op) {
    case DWM_WAIT:   return next_scene(ptr);
    case DWM_PIXELS: return give_pixels((int)arg, ptr);
    case DWM_ICON:   return give_icon((int)arg, ptr);
    case DWM_TITLE:  return give_title((int)arg, ptr);
    case DWM_SHOW:   return show(ptr);
    case DWM_POINTER: return UmPointerFromUser((int)(arg & 0xFFFF), (int)(arg >> 16), ptr);
    }
    return 0;
}
