/*
 * surface.c — novaui.dll's drawing half: the surface raster.c draws on is
 * the client area being painted, and an app's callbacks are called with logical pixels (surface.h, novaui.h)
 */
#include <novaui.h>
#include <stdio.h>
#include "raster.h"
#include "surface.h"

/* What the files shared with the kernel, and raster.c, take from a heap */
void *kmalloc(size_t n) { return nui_alloc(n, 0); }
void *kzalloc(size_t n) { return nui_alloc(n, 1); }
void  kfree(void *p)    { nui_release(p); }

/* What the shared files take from the kernel's printf */
int ksnprintf(char *buf, size_t cap, const char *fmt, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int n = vsnprintf(buf, cap, fmt, ap);
    __builtin_va_end(ap);
    return n;
}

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

void UiSurface(UINT32 *px, GdiRect dev, int scale, bool bgr)
{
    g = (GdiSurface){ .buf = px - (INT64)dev.y * dev.w - dev.x, .bstride = dev.w, .bx0 = dev.x, .by0 = dev.y,
                      .bx1 = dev.x + dev.w, .by1 = dev.y + dev.h, .s = scale, .bgr = bgr, .ready = true };
    GdiSetBounds(NULL);
}

static void target(unsigned *px, int w_px, int h_px, int scale) { UiSurface(px, RECT(0, 0, w_px, h_px), scale, true); }

void nui_paint(WND *w, unsigned *px, int w_px, int h_px)
{
    target(px, w_px, h_px, w->scale);
    GdiRect all = WmClientRect(w);
    GdiFillRect(all, w->bg);
    GdiSetClip(all);
    if (w->on_paint) w->on_paint(w);
    idle(w->scale);
}

/* @px, drawn over black, and @tmp, the same over white, into colours
 * multiplied by their opacity */
static void with_opacity(unsigned *px, const unsigned *tmp, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int b = px[i] & 0xFFFFFF, d = (int)(tmp[i] >> 8 & 0xFF) - (int)(b >> 8 & 0xFF);
        int a = 255 - (d < 0 ? 0 : d), top = b >> 16;
        if ((b >> 8 & 0xFF) > top) top = b >> 8 & 0xFF;
        if ((b & 0xFF) > top) top = b & 0xFF;
        px[i] = (unsigned)(a > top ? a : top) << 24 | (unsigned)b;
    }
}

static GdiColor g_nothing;                 /* what this pass is over */
void UiClear(GdiRect r, int radius) { GdiRoundRect(r, radius, g_nothing, GDI_TRANSPARENT); }

/* The drawing has no opacity of its own, so it is done twice, over black
 * and over white: where the two agree it covers all, and what is left of
 * the difference is what shows through.  The one over black is the colour
 * multiplied by the opacity */
void nui_paint_glass(WND *w, unsigned *px, unsigned *tmp, int w_px, int h_px)
{
    for (int pass = 0; pass < 2; pass++) {
        target(pass ? tmp : px, w_px, h_px, w->scale);
        GdiRect all = WmClientRect(w);
        g_nothing = pass ? GDI_WHITE : GDI_BLACK;
        GdiFillRect(all, g_nothing);
        GdiSetClip(all);
        if (w->on_paint) w->on_paint(w);
        idle(w->scale);
    }
    with_opacity(px, tmp, (size_t)w_px * h_px);
}

bool UiRender(UINT32 *out, int px, void (*draw)(void *arg), void *arg)
{
    size_t n = (size_t)px * px;
    int s = g.s;
    unsigned *tmp = nui_alloc(n * sizeof(*tmp), 0);
    if (!tmp) return false;
    for (int pass = 0; pass < 2; pass++) {
        GdiRect all = RECT(0, 0, px / 2, px / 2);
        target(pass ? tmp : out, px, px, 2);
        GdiFillRect(all, pass ? GDI_WHITE : GDI_BLACK);
        GdiSetClip(all);
        draw(arg);
    }
    idle(s);
    with_opacity(out, tmp, n);
    nui_release(tmp);
    for (size_t i = 0; i < n; i++) {                       /* (the colours by themselves) */
        unsigned a = out[i] >> 24, c = 0;
        for (int k = 0; a && k < 24; k += 8) {
            unsigned v = (out[i] >> k & 0xFF) * 255 / a;
            c |= (v > 255 ? 255 : v) << k;
        }
        out[i] = a << 24 | c;
    }
    return true;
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

static int g_notches;
int WmWheelDelta(void) { return g_notches; }

void nui_wheel(WND *w, int msg, int x_px, int y_px, int notches)
{
    g_notches = notches;
    nui_mouse(w, msg, x_px, y_px);
}

static int g_vk;
UINT32 WmKeyCode(void) { return (UINT32)g_vk; }

void nui_key(WND *w, const NuiKey *k)
{
    if (!w->on_key) return;
    g_vk = k->vk;
    KeyEvent e = { .scancode = (UINT8)k->scan, .extended = k->extended, .pressed = true, .shift = k->shift,
                   .ctrl = k->ctrl, .alt = k->alt, .altgr = k->altgr, .wch = k->wch };
    if (k->wch == '\r') e.wch = '\n';                      /* Enter, as the desktop's keys give it */
    if (e.wch < 0x7F) e.ch = (char)e.wch;
    w->on_key(w, &e);
}

int   nui_tick(WND *w)                 { return w->on_tick && w->on_tick(w); }
void  nui_open(WND *w, const char *what) { if (w->on_open) w->on_open(w, what); }
void  nui_active(WND *w, int on)
{
    if (w->active == (on != 0)) return;
    w->active = on != 0;
    if (w->on_active) w->on_active(w);
}
void  nui_scale(WND *w, int scale)     { w->scale = scale; idle(scale); }
void  nui_layer(WND *w, int glass)     { w->glass = glass != 0; w->alt_keys = true; }
int   nui_by_hand(const WND *w)        { return w->by_hand; }
int   nui_wants_moves(const WND *w)    { return w->hover; }
int   nui_wants_right(const WND *w)    { return w->rbutton; }
int   nui_wants_alt(const WND *w)      { return w->alt_keys; }
int   nui_glass(const WND *w)          { return w->glass ? (int)(w->bg | 1u << 24) : 0; }
int   nui_scale_of(const WND *w)       { return w->scale; }
void *nui_hwnd(const WND *w)           { return w->hwnd; }
UINT32 InputModifiers(void)            { return nui_modifiers(); }
