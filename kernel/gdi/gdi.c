/*
 * gdi.c — NovaOS Graphics Device Interface (software renderer)
 *
 * The screen side: the monitors, the back buffer and its copy to the
 * screen, and the pointer over it.  raster.c does the drawing.
 *
 * Drawing targets a back buffer in RAM.  GdiPresent() copies it to the
 * framebuffer, so partially drawn frames are never visible and blending
 * reads come from fast RAM rather than uncached VRAM.
 */

#include "raster.h"
#include "font.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../ke/printf.h"
#include "../hal/display.h"
#include "syscursor.h"

/* The monitors: one per display head (hal/display.h), monitor 0 the primary */
typedef struct {
    GdiRect r;                    /* logical, on the virtual desktop */
    int     s;                    /* its own scale (device px per logical px) */
    int     k;                    /* g.s / s: back buffer px per screen px */
    int     dw, dh;               /* screen px shown (r.w * s, r.h * s) */
} Monitor;
static Monitor g_mon[GDI_MAX_MONITORS];
static int     g_nmon;
static struct { int x, y; bool set; } g_origin[GDI_MAX_MONITORS];
static int     g_dpi[GDI_MAX_MONITORS];     /* the DPI programs are told (0: 96) */

/* -----------------------------------------------------------------------
 * Lifecycle
 * ----------------------------------------------------------------------- */
/* The scale that makes a w x h screen at least 1280x800 logical pixels */
static int natural_scale(int w, int h)
{
    int s = imin(w / 1280, h / 800);
    return s < 1 ? 1 : s > GDI_MAX_SCALE ? GDI_MAX_SCALE : s;
}

static bool overlaps(GdiRect a, GdiRect b)
{
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

/* Touching along an edge (or overlapping) */
static bool touches(GdiRect a, GdiRect b)
{
    bool xs = a.x <= b.x + b.w && b.x <= a.x + a.w, ys = a.y <= b.y + b.h && b.y <= a.y + a.h;
    bool side = (a.x + a.w == b.x || b.x + b.w == a.x) && a.y < b.y + b.h && b.y < a.y + a.h;
    bool tb   = (a.y + a.h == b.y || b.y + b.h == a.y) && a.x < b.x + b.w && b.x < a.x + a.w;
    return xs && ys && (side || tb || overlaps(a, b));
}

/* Lay the monitors out: the primary at (0, 0), each other one where it was
 * placed (GdiSetMonitorOrigin) if that neither overlaps a monitor before
 * it nor leaves it apart from them, else to the right of the others */
static void layout_monitors(int n, const int *w, const int *h, const int *ms)
{
    g_nmon = n;
    for (int i = 0; i < n; i++) {
        Monitor *m = &g_mon[i];
        m->s = ms[i];
        m->r = RECT(0, 0, w[i] / ms[i], h[i] / ms[i]);
        m->dw = m->r.w * m->s;
        m->dh = m->r.h * m->s;
        if (i == 0) continue;
        bool ok = g_origin[i].set;
        if (ok) {
            m->r.x = g_origin[i].x;
            m->r.y = g_origin[i].y;
            bool near = false;
            for (int j = 0; j < i && ok; j++) {
                if (overlaps(m->r, g_mon[j].r)) ok = false;
                if (touches(m->r, g_mon[j].r)) near = true;
            }
            ok = ok && near;
        }
        if (!ok) {
            int right = 0;
            for (int j = 0; j < i; j++) right = imax(right, g_mon[j].r.x + g_mon[j].r.w);
            m->r.x = right;
            m->r.y = 0;
        }
    }
}

/* (Re)read the screen surfaces: at boot, and after a display mode change */
static bool gdi_setup(void)
{
    FbRawSurface s;
    fb_get_raw(&s);
    if (!s.vram || s.width <= 0 || s.height <= 0) {
        g.ready = false;
        return false;
    }
    g.vram    = s.vram;
    g.vstride = s.stride;
    g.dw      = s.width;
    g.dh      = s.height;
    g.bgr     = s.bgr;

    /* Each monitor at its own scale; the desktop is drawn at the largest,
     * and monitors at half of it get every 2x2 block averaged */
    int n = imax(1, imin(DisplayHeadCount(), GDI_MAX_MONITORS));
    int w[GDI_MAX_MONITORS], h[GDI_MAX_MONITORS], ms[GDI_MAX_MONITORS];
    w[0] = g.dw; h[0] = g.dh;
    for (int i = 1; i < n; i++) {
        DisplayMode m = DisplayHeadMode(i);
        w[i] = m.w; h[i] = m.h;
    }
    g.s = 1;
    for (int i = 0; i < n; i++) {
        ms[i] = natural_scale(w[i], h[i]);
        g.s = imax(g.s, ms[i]);
    }
    layout_monitors(n, w, h, ms);
    for (int i = 0; i < n; i++) g_mon[i].k = g.s / g_mon[i].s;
    g.lw = g_mon[0].r.w;
    g.lh = g_mon[0].r.h;

    GdiRect v = GdiVirtualRect();
    int bx0 = v.x * g.s, by0 = v.y * g.s, bx1 = (v.x + v.w) * g.s, by1 = (v.y + v.h) * g.s;
    bool resized = g.direct || bx0 != g.bx0 || by0 != g.by0 || bx1 != g.bx1 || by1 != g.by1;

    /* Back buffer; fall back to drawing on the framebuffer directly (the
     * primary monitor only) */
    if (resized) {
        if (g.base) kfree(g.base);
        kfree(g.cache);
        g.cache = NULL;
        g.base = kzalloc((size_t)(bx1 - bx0) * (by1 - by0) * sizeof(UINT32));
        g.direct = g.base == NULL;
    }
    if (g.direct) {
        g.base = NULL;
        g.buf     = g.vram;
        g.bstride = g.vstride;
        g_nmon = 1;
        g_mon[0].k = 1;
        g.s = g_mon[0].s;
        bx0 = by0 = 0; bx1 = g.dw; by1 = g.dh;
    } else {
        g.bstride = bx1 - bx0;
        g.buf = g.base - (INT64)by0 * g.bstride - bx0;
    }
    g.bx0 = bx0; g.by0 = by0; g.bx1 = bx1; g.by1 = by1;
    g.cache_valid = false;

    g.cx0 = g.kx0 = g.px0 = g.bx0; g.cy0 = g.ky0 = g.py0 = g.by0;
    g.cx1 = g.kx1 = g.px1 = g.bx1; g.cy1 = g.ky1 = g.py1 = g.by1;
    g.ready = true;
    kprintf("[GDI] %dx%d device, scale %dx -> %dx%d logical, %s\n",
            g.dw, g.dh, g.s, g.lw, g.lh,
            g.direct ? "direct (no back buffer)" :
            DisplayCanFlip() ? "double-buffered, page flipping" : "double-buffered");
    for (int i = 1; i < g_nmon; i++)
        kprintf("[GDI] Monitor %d: %dx%d at (%d, %d), scale %dx\n", i + 1,
                g_mon[i].r.w, g_mon[i].r.h, g_mon[i].r.x, g_mon[i].r.y, g_mon[i].s);
    return true;
}

bool GdiInitialize(void) { return gdi_setup(); }
bool GdiDisplayChanged(void) { return gdi_setup(); }

/* -----------------------------------------------------------------------
 * Monitors
 * ----------------------------------------------------------------------- */
int GdiMonitorCount(void) { return g.ready ? g_nmon : 0; }

GdiRect GdiMonitorRect(int i)
{
    if (!g.ready || i < 0 || i >= g_nmon) return RECT(0, 0, 0, 0);
    return g_mon[i].r;
}

int GdiMonitorScale(int i) { return g.ready && i >= 0 && i < g_nmon ? g_mon[i].s : 1; }

GdiRect GdiVirtualRect(void)
{
    if (!g_nmon) return RECT(0, 0, g.lw, g.lh);
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    for (int i = 0; i < g_nmon; i++) {
        GdiRect r = g_mon[i].r;
        if (i == 0 || r.x < x0) x0 = r.x;
        if (i == 0 || r.y < y0) y0 = r.y;
        if (i == 0 || r.x + r.w > x1) x1 = r.x + r.w;
        if (i == 0 || r.y + r.h > y1) y1 = r.y + r.h;
    }
    return RECT(x0, y0, x1 - x0, y1 - y0);
}

int GdiMonitorAt(int x, int y)
{
    for (int i = 0; g.ready && i < g_nmon; i++) {
        GdiRect r = g_mon[i].r;
        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return i;
    }
    return -1;
}

/* Squared distance from a point to a rectangle (0 inside) */
static INT64 dist2(GdiRect r, int x, int y)
{
    INT64 dx = x < r.x ? r.x - x : x >= r.x + r.w ? x - (r.x + r.w - 1) : 0;
    INT64 dy = y < r.y ? r.y - y : y >= r.y + r.h ? y - (r.y + r.h - 1) : 0;
    return dx * dx + dy * dy;
}

int GdiMonitorNearest(GdiRect r)
{
    if (!g.ready || g_nmon <= 1) return 0;
    int best = 0;
    INT64 area = -1, d = -1;
    for (int i = 0; i < g_nmon; i++) {
        GdiRect m = g_mon[i].r;
        INT64 w = imin(r.x + r.w, m.x + m.w) - imax(r.x, m.x), h = imin(r.y + r.h, m.y + m.h) - imax(r.y, m.y);
        INT64 a = w > 0 && h > 0 ? w * h : 0;
        if (a > area) { area = a; best = i; }
    }
    if (area > 0) return best;
    for (int i = 0; i < g_nmon; i++) {             /* none overlaps: the closest to its centre */
        INT64 e = dist2(g_mon[i].r, r.x + r.w / 2, r.y + r.h / 2);
        if (d < 0 || e < d) { d = e; best = i; }
    }
    return best;
}

void GdiClampToMonitors(int *x, int *y)
{
    if (!g.ready || GdiMonitorAt(*x, *y) >= 0) return;
    int best = 0;
    INT64 d = -1;
    for (int i = 0; i < g_nmon; i++) {
        INT64 e = dist2(g_mon[i].r, *x, *y);
        if (d < 0 || e < d) { d = e; best = i; }
    }
    GdiRect r = g_mon[best].r;
    *x = imin(imax(*x, r.x), r.x + r.w - 1);
    *y = imin(imax(*y, r.y), r.y + r.h - 1);
}

void GdiForgetMonitor(int i)
{
    if (i <= 0 || i >= GDI_MAX_MONITORS) return;
    for (int j = i; j < GDI_MAX_MONITORS - 1; j++) { g_origin[j] = g_origin[j + 1]; g_dpi[j] = g_dpi[j + 1]; }
    g_origin[GDI_MAX_MONITORS - 1].set = false;
    g_dpi[GDI_MAX_MONITORS - 1] = 0;
}

void GdiSetMonitorDpi(int i, int dpi)
{
    if (i < 0 || i >= GDI_MAX_MONITORS) return;
    g_dpi[i] = dpi >= 144 ? 192 : 96;
}

/* 192 only where the monitor shows two device pixels per logical one:
 * a program drawing at 192 DPI there gets one bitmap pixel per screen pixel */
int GdiMonitorDpi(int i)
{
    if (!g.ready || i < 0 || i >= g_nmon) return 96;
    return g_dpi[i] == 192 && g_mon[i].s >= 2 ? 192 : 96;
}

void GdiSetMonitorOrigin(int i, int x, int y)
{
    if (i <= 0 || i >= GDI_MAX_MONITORS) return;
    g_origin[i].x = x;
    g_origin[i].y = y;
    g_origin[i].set = true;
}

/* -----------------------------------------------------------------------
 * The frame cache
 * ----------------------------------------------------------------------- */
static size_t buf_bytes(void) { return (size_t)(g.bx1 - g.bx0) * (g.by1 - g.by0) * sizeof(UINT32); }

bool GdiCacheSave(void)
{
    if (!g.ready || g.direct) return false;
    if (!g.cache) {
        g.cache = kmalloc(buf_bytes());
        if (!g.cache) return false;
    }
    memcpy(g.cache, g.base, buf_bytes());
    g.cache_valid = true;
    return true;
}

bool GdiCacheRestore(void)
{
    if (!g.cache_valid) return false;
    if (g.kx0 == g.bx0 && g.ky0 == g.by0 && g.kx1 == g.bx1 && g.ky1 == g.by1) {
        memcpy(g.base, g.cache, buf_bytes());
        return true;
    }
    for (int y = g.ky0; y < g.ky1; y++) {             /* only what the frame redraws */
        size_t off = (size_t)(y - g.by0) * g.bstride + (size_t)(g.kx0 - g.bx0);
        memcpy(g.base + off, g.cache + off, (size_t)(g.kx1 - g.kx0) * sizeof(UINT32));
    }
    return true;
}

void GdiCacheInvalidate(void) { g.cache_valid = false; }

int GdiScreenW(void) { return g.ready ? g.lw : 0; }
int GdiScreenH(void) { return g.ready ? g.lh : 0; }

/* Monitor @m's part of the back buffer inside [x0, x1) x [y0, y1) (back
 * buffer device px) to @dst (its screen); tells the head which part */
static void present_monitor(int head, const Monitor *m, UINT32 *dst, int dstride,
                            int x0, int y0, int x1, int y1)
{
    int ox = m->r.x * g.s, oy = m->r.y * g.s, k = m->k;
    /* the screen px whose back buffer px meet the rectangle */
    int sx0 = imax((x0 - ox) / k, 0), sy0 = imax((y0 - oy) / k, 0);
    int sx1 = imin((x1 - ox + k - 1) / k, m->dw), sy1 = imin((y1 - oy + k - 1) / k, m->dh);
    if (x1 <= ox || y1 <= oy || sx1 <= sx0 || sy1 <= sy0) return;
    const UINT32 *src = g.buf + (INT64)oy * g.bstride + ox;
    if (k == 1) {
        for (int y = sy0; y < sy1; y++)
            memcpy(dst + (size_t)y * dstride + sx0, src + (INT64)y * g.bstride + sx0,
                   (size_t)(sx1 - sx0) * sizeof(UINT32));
    } else {
        /* Half the scale: the average of each 2x2 block */
        for (int y = sy0; y < sy1; y++) {
            const UINT32 *a = src + (INT64)(2 * y) * g.bstride + 2 * sx0, *b = a + g.bstride;
            UINT32 *o = dst + (size_t)y * dstride;
            for (int x = sx0; x < sx1; x++, a += 2, b += 2) {
                UINT32 rb = (a[0] & 0xFF00FF) + (a[1] & 0xFF00FF) + (b[0] & 0xFF00FF) + (b[1] & 0xFF00FF);
                UINT32 gg = (a[0] & 0x00FF00) + (a[1] & 0x00FF00) + (b[0] & 0x00FF00) + (b[1] & 0x00FF00);
                o[x] = (((rb + 0x020002) >> 2) & 0xFF00FF) | (((gg + 0x000200) >> 2) & 0x00FF00);
            }
        }
    }
    DisplayStatAdd(DISPLAY_STAT_SCREEN, (UINT64)(sx1 - sx0) * (sy1 - sy0) * 4);
    DisplayHeadDamage(head, sx0, sy0, sx1 - sx0, sy1 - sy0);
}

/* Shows the bounds (GdiSetBounds) of the frame */
void GdiPresent(void)
{
    if (!g.ready || g.direct) return;
    int x0 = g.kx0, y0 = g.ky0, x1 = g.kx1, y1 = g.ky1;
    /* With page flipping the frame goes to the page off screen, which is
     * also where the pointer is drawn next; GdiFlip() shows it there.
     * That page last showed the frame before the last one: what the last
     * frame redrew is out of date on it too */
    UINT32 *back = DisplayBackPage();
    if (back) {
        g.vram = back;
        int px0 = g.px0, py0 = g.py0, px1 = g.px1, py1 = g.py1;
        g.px0 = x0; g.py0 = y0; g.px1 = x1; g.py1 = y1;
        if (px1 > px0 && py1 > py0) {
            x0 = imin(x0, px0); y0 = imin(y0, py0);
            x1 = imax(x1, px1); y1 = imax(y1, py1);
        }
    }
    if (x1 <= x0 || y1 <= y0) return;
    present_monitor(0, &g_mon[0], g.vram, g.vstride, x0, y0, x1, y1);
    for (int i = 1; i < g_nmon; i++) {
        int stride;
        UINT32 *v = DisplayHeadSurface(i, &stride);
        if (v) present_monitor(i, &g_mon[i], v, stride, x0, y0, x1, y1);
    }
}

void GdiFlip(void)
{
    if (!g.ready || g.direct || !DisplayCanFlip()) return;
    DisplayFlip();                        /* g.vram is now the page on screen */
}

/* -----------------------------------------------------------------------
 * Mouse pointer overlay
 * ----------------------------------------------------------------------- */

#define CUR_MAX_W    (GDI_CURSOR_MAX * GDI_MAX_SCALE)
#define CUR_MAX_H    (GDI_CURSOR_MAX * GDI_MAX_SCALE)

static UINT32 g_under[CUR_MAX_W * CUR_MAX_H];
static int    g_under_x, g_under_y, g_under_w, g_under_h;
static UINT32 *g_under_vram;              /* the screen the save-under came from */
static int    g_under_stride;
static int    g_under_head;               /* ... and its display head */

/* The pointer goes on the screen of the monitor it is on: @dx, @dy (back
 * buffer device px) become that screen's px, *s its scale */
typedef struct { UINT32 *vram; int stride, w, h, s; } CurTarget;

static int floordiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

static bool cursor_target(int *dx, int *dy, CurTarget *t)
{
    int i = GdiMonitorAt(floordiv(*dx, g.s), floordiv(*dy, g.s));
    if (i < 0) i = 0;
    const Monitor *m = &g_mon[i];
    if (i == 0) { t->vram = g.vram; t->stride = g.vstride; }
    else if (!(t->vram = DisplayHeadSurface(i, &t->stride))) return false;
    t->w = m->dw; t->h = m->dh; t->s = m->s;
    *dx = floordiv(*dx - m->r.x * g.s, m->k);
    *dy = floordiv(*dy - m->r.y * g.s, m->k);
    g_under_vram = t->vram;
    g_under_stride = t->stride;
    g_under_head = i;
    return true;
}

/* Blends @w x @h pixels (0xAARRGGBB), each @s screen px a side, with the
 * hot spot (hx, hy) of the image at screen px (dx, dy) of @t, saving what
 * is under */
static void cursor_blit(const CurTarget *t, int dx, int dy, const UINT32 *px, int w, int h, int hx, int hy, int s)
{
    int x0 = dx - hx * s, y0 = dy - hy * s;
    int x1 = imin(x0 + w * s, t->w), y1 = imin(y0 + h * s, t->h);
    int cx0 = imax(x0, 0), cy0 = imax(y0, 0);
    g_under_x = cx0; g_under_y = cy0;
    g_under_w = imax(imin(x1 - cx0, CUR_MAX_W), 0);
    g_under_h = imax(imin(y1 - cy0, CUR_MAX_H), 0);
    for (int j = 0; j < g_under_h; j++) {
        int y = cy0 + j;
        UINT32 *row = t->vram + (size_t)y * t->stride;
        const UINT32 *src = px + (size_t)((y - y0) / s) * w;
        for (int i = 0; i < g_under_w; i++) {
            int x = cx0 + i;
            UINT32 d = row[x];
            g_under[j * CUR_MAX_W + i] = d;
            UINT32 p = src[(x - x0) / s], a = p >> 24;
            if (!a) continue;
            GdiColor col = (GdiColor)(((p >> 16) & 0xFF) | (p & 0xFF00) | ((p & 0xFF) << 16));
            row[x] = a == 255 ? pixof(col) : blend(d, pixof(col), a);
        }
    }
    DisplayHeadDamage(g_under_head, g_under_x, g_under_y, g_under_w, g_under_h);
}

/* The system pointers are rendered once per shape, scale and phase */
static UINT32 g_sys_px[SYSCUR_BOX * GDI_MAX_SCALE * SYSCUR_BOX * GDI_MAX_SCALE];
static int    g_sys_id, g_sys_scale, g_sys_phase, g_sys_hx, g_sys_hy;
static UINT64 g_sys_scratch[SYSCUR_SCRATCH / 8];      /* the desktop's (it draws the pointer) */

void GdiCursorDrawSys(int dx, int dy, int id, int phase)
{
    if (!g.ready) return;
    g_under_w = g_under_h = 0;
    CurTarget t;
    if (!cursor_target(&dx, &dy, &t)) return;
    int s = t.s < 1 ? 1 : t.s > GDI_MAX_SCALE ? GDI_MAX_SCALE : t.s;
    if (!SysCursorAnimated(id)) phase = 0;
    if (id != g_sys_id || s != g_sys_scale || phase != g_sys_phase) {
        SysCursorRender(id, s, phase, true, g_sys_px, &g_sys_hx, &g_sys_hy, g_sys_scratch);
        g_sys_id = id; g_sys_scale = s; g_sys_phase = phase;
    }
    cursor_blit(&t, dx, dy, g_sys_px, SYSCUR_BOX * s, SYSCUR_BOX * s, g_sys_hx, g_sys_hy, 1);
}

/* The arrow */
void GdiCursorDraw(int dx, int dy) { GdiCursorDrawSys(dx, dy, OCR_NORMAL, 0); }

void GdiCursorDrawShape(int dx, int dy, const GdiCursorShape *c, int frame)
{
    if (!g.ready) return;
    g_under_w = g_under_h = 0;
    if (!c || c->hidden || c->nframes <= 0) return;
    CurTarget t;
    if (!cursor_target(&dx, &dy, &t)) return;
    if (frame < 0 || frame >= c->nframes) frame = 0;
    const UINT32 *px = c->argb + (size_t)frame * c->w * c->h;
    cursor_blit(&t, dx, dy, px, c->w, c->h, c->hot_x, c->hot_y, c->dev ? 1 : t.s);
}

void GdiCursorErase(int dx, int dy)
{
    (void)dx; (void)dy;
    if (!g.ready || !g_under_vram) return;
    for (int j = 0; j < g_under_h; j++) {
        UINT32 *row = g_under_vram + (size_t)(g_under_y + j) * g_under_stride + g_under_x;
        for (int i = 0; i < g_under_w; i++)
            row[i] = g_under[j * CUR_MAX_W + i];
    }
    DisplayHeadDamage(g_under_head, g_under_x, g_under_y, g_under_w, g_under_h);
    g_under_w = g_under_h = 0;
}

bool GdiCursorBox(int *head, GdiRect *r)
{
    if (!g_under_vram || g_under_w <= 0 || g_under_h <= 0) return false;
    *head = g_under_head;
    *r = RECT(g_under_x, g_under_y, g_under_w, g_under_h);
    return true;
}

void GdiCursorForget(void)
{
    g_under_vram = NULL;
    g_under_w = g_under_h = 0;
}
