/*
 * surface.c — novaui.dll's drawing half: the surface kernel/gdi/raster.c
 * draws on is the client area being painted, and an app's callbacks are
 * called with logical pixels (surface.h, novaui.h)
 */
#include <novaui.h>
#include "../../kernel/gdi/raster.h"
#include "surface.h"

/* What raster.c takes from the kernel's heap */
void *kmalloc(size_t n) { return nui_alloc(n, 0); }
void *kzalloc(size_t n) { return nui_alloc(n, 1); }
void  kfree(void *p)    { nui_release(p); }

/* No surface: text can be measured at @scale, nothing is drawn */
static void idle(int scale)
{
    g = (GdiSurface){ .s = scale, .bgr = true, .ready = true };
}

WND *nui_new(void *hwnd, unsigned bg, int scale)
{
    WND *w = nui_alloc(sizeof(*w), 1);
    if (!w) return NULL;
    w->hwnd = hwnd;
    w->bg = bg;
    w->scale = scale;
    idle(scale);
    return w;
}

void nui_free(WND *w)
{
    if (w->on_close) w->on_close(w);
    nui_release(w);
}

/* The surface, @w_px x @h_px device pixels at @px */
static void target(unsigned *px, int w_px, int h_px, int scale)
{
    g = (GdiSurface){ .base = px, .buf = px, .bstride = w_px, .bx1 = w_px, .by1 = h_px,
                      .dw = w_px, .dh = h_px, .s = scale, .lw = w_px / scale, .lh = h_px / scale,
                      .bgr = true, .ready = true };
    GdiSetBounds(NULL);
}

void nui_paint(WND *w, unsigned *px, int w_px, int h_px)
{
    target(px, w_px, h_px, w->scale);
    GdiRect all = WmClientRect(w);
    GdiFillRect(all, w->bg);
    GdiSetClip(all);
    if (w->on_paint) w->on_paint(w);
    idle(w->scale);
}

GdiRect WmClientRect(const WND *w)
{
    int cw = 0, ch = 0;
    nui_client_size(w->hwnd, &cw, &ch);
    return RECT(0, 0, (cw + w->scale - 1) / w->scale, (ch + w->scale - 1) / w->scale);
}

/* Device to logical, rounding down on both sides of 0 (a drag may leave the window) */
static int logical(int v, int s) { return v >= 0 ? v / s : -((-v + s - 1) / s); }

void nui_mouse(WND *w, int msg, int x_px, int y_px)
{
    if (w->on_mouse) w->on_mouse(w, (WmMouseMsg)msg, logical(x_px, w->scale), logical(y_px, w->scale));
}

void nui_key(WND *w, const NuiKey *k)
{
    if (!w->on_key) return;
    KeyEvent e = { .scancode = (UINT8)k->scan, .extended = k->extended, .pressed = true, .shift = k->shift,
                   .ctrl = k->ctrl, .alt = k->alt, .altgr = k->altgr, .wch = k->wch };
    if (k->wch == '\r') e.wch = '\n';                      /* Enter, as the desktop's keys give it */
    if (e.wch < 0x7F) e.ch = (char)e.wch;
    w->on_key(w, &e);
}

int   nui_tick(WND *w)                 { return w->on_tick && w->on_tick(w); }
void  nui_active(WND *w, int on)       { w->active = on != 0; }
void  nui_scale(WND *w, int scale)     { w->scale = scale; idle(scale); }
int   nui_wants_moves(const WND *w)    { return w->hover; }
void *nui_hwnd(const WND *w)           { return w->hwnd; }
UINT32 InputModifiers(void)            { return nui_modifiers(); }
