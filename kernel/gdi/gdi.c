/* gdi.c — the kernel display adapter for the desktop rasterizer. */

#include "gdi.h"
#include "memory.h"
#include "present.h"
#include "raster.h"
#include "syscursor.h"
#include "../hal/display.h"
#include "../hal/framebuffer.h"
#include "../ke/printf.h"
#include "../um/um_scanout_turn.h"

static struct {
    UINT32 *vram;  int vstride;   /* the primary's framebuffer (page being drawn) */
    int     lw, lh;               /* the primary's logical size */
    int     px0, py0, px1, py1;   /* last frame's bounds, for the page off screen */
} g;

/* The monitors: one per display head (hal/display.h), monitor 0 the primary */
typedef struct {
    GdiRect r;                    /* logical, on the virtual desktop */
    int     s;                    /* its own scale (device px per logical px) */
    int     k;                    /* back buffer px per screen px */
    int     dw, dh;               /* screen px shown (r.w * s, r.h * s) */
} Monitor;
static Monitor g_mon[GDI_MAX_MONITORS];
static int     g_nmon;
static struct { int x, y; bool set; } g_origin[GDI_MAX_MONITORS];
static int     g_dpi[GDI_MAX_MONITORS];     /* the DPI programs are told (0: 96) */

static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }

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
        GdiRasterSetTarget(NULL);
        return false;
    }
    g.vram = s.vram;
    g.vstride = s.stride;

    /* Each monitor at its own scale; the desktop is drawn at the largest,
     * and monitors at half of it get every 2x2 block averaged */
    int n = imax(1, imin(DisplayHeadCount(), GDI_MAX_MONITORS));
    int w[GDI_MAX_MONITORS], h[GDI_MAX_MONITORS], ms[GDI_MAX_MONITORS];
    w[0] = s.width; h[0] = s.height;
    for (int i = 1; i < n; i++) {
        DisplayMode m = DisplayHeadMode(i);
        w[i] = m.w; h[i] = m.h;
    }
    int scale = 1;
    for (int i = 0; i < n; i++) {
        ms[i] = natural_scale(w[i], h[i]);
        scale = imax(scale, ms[i]);
    }
    layout_monitors(n, w, h, ms);
    for (int i = 0; i < n; i++) g_mon[i].k = scale / g_mon[i].s;
    g.lw = g_mon[0].r.w;
    g.lh = g_mon[0].r.h;

    GdiRect v = GdiVirtualRect();
    int x0 = v.x * scale, y0 = v.y * scale, x1 = (v.x + v.w) * scale, y1 = (v.y + v.h) * scale;
    const GdiRenderTarget *old = GdiRasterGetTarget();
    UINT32 *base = old->base;
    bool direct = old->direct;
    bool resized = direct || x0 != old->x0 || y0 != old->y0 || x1 != old->x1 || y1 != old->y1;

    /* Back buffer; fall back to drawing on the framebuffer directly (the
     * primary only) if there is no memory for the whole virtual desktop */
    if (resized) {
        if (base && !direct) GdiFree(base);
        GdiRasterDiscardCache();
        base = GdiAllocZero((size_t)(x1 - x0) * (y1 - y0) * sizeof(UINT32));
        direct = base == NULL;
    }
    int stride;
    if (direct) {
        base = g.vram;
        stride = g.vstride;
        g_nmon = 1;
        g_mon[0].k = 1;
        scale = g_mon[0].s;
        x0 = y0 = 0; x1 = s.width; y1 = s.height;
    } else {
        stride = x1 - x0;
    }
    GdiRasterSetTarget(&(GdiRenderTarget){
        .base = base, .stride = stride,
        .x0 = x0, .y0 = y0, .x1 = x1, .y1 = y1,
        .scale = scale, .screen_w = s.width, .screen_h = s.height,
        .bgr = s.bgr, .direct = direct,
    });
    g.px0 = x0; g.py0 = y0; g.px1 = x1; g.py1 = y1;
    kprintf("[GDI] %dx%d device, scale %dx -> %dx%d logical, %s\n",
            s.width, s.height, scale, g.lw, g.lh,
            direct ? "direct (no back buffer)" :
            DisplayCanFlip() ? "double-buffered, page flipping" : "double-buffered");
    for (int i = 1; i < g_nmon; i++)
        kprintf("[GDI] Monitor %d: %dx%d at (%d, %d), scale %dx\n", i + 1,
                g_mon[i].r.w, g_mon[i].r.h, g_mon[i].r.x, g_mon[i].r.y, g_mon[i].s);
    return true;
}

bool GdiInitialize(void) { return gdi_setup(); }
bool GdiDisplayChanged(void) { return gdi_setup(); }
bool GdiHasBackBuffer(void) { return GdiRasterReady() && !GdiRasterGetTarget()->direct; }

/* -----------------------------------------------------------------------
 * Monitors
 * ----------------------------------------------------------------------- */
int GdiMonitorCount(void) { return GdiRasterReady() ? g_nmon : 0; }

GdiRect GdiMonitorRect(int i)
{
    if (!GdiRasterReady() || i < 0 || i >= g_nmon) return RECT(0, 0, 0, 0);
    return g_mon[i].r;
}

int GdiMonitorScale(int i) { return GdiRasterReady() && i >= 0 && i < g_nmon ? g_mon[i].s : 1; }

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
    for (int i = 0; GdiRasterReady() && i < g_nmon; i++) {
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
    if (!GdiRasterReady() || g_nmon <= 1) return 0;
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
    if (!GdiRasterReady() || GdiMonitorAt(*x, *y) >= 0) return;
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
    if (!GdiRasterReady() || i < 0 || i >= g_nmon) return 96;
    return g_dpi[i] == 192 && g_mon[i].s >= 2 ? 192 : 96;
}

void GdiSetMonitorOrigin(int i, int x, int y)
{
    if (i <= 0 || i >= GDI_MAX_MONITORS) return;
    g_origin[i].x = x;
    g_origin[i].y = y;
    g_origin[i].set = true;
}

int GdiScreenW(void) { return GdiRasterReady() ? g.lw : 0; }
int GdiScreenH(void) { return GdiRasterReady() ? g.lh : 0; }

/* Copy the part of the back buffer within the monitor and return the
 * written rectangle in the output's device pixels. */
static GdiRect copy_monitor(const Monitor *m, const GdiRenderTarget *target,
                            UINT32 *dst, int dstride, int x0, int y0, int x1, int y1)
{
    int ox = m->r.x * target->scale, oy = m->r.y * target->scale, k = m->k;
    /* the screen px whose back buffer px meet the rectangle */
    int sx0 = imax((x0 - ox) / k, 0), sy0 = imax((y0 - oy) / k, 0);
    int sx1 = imin((x1 - ox + k - 1) / k, m->dw), sy1 = imin((y1 - oy + k - 1) / k, m->dh);
    if (x1 <= ox || y1 <= oy || sx1 <= sx0 || sy1 <= sy0) return (GdiRect){0};
    const UINT32 *src = target->base + (INT64)(oy - target->y0) * target->stride + (ox - target->x0);
    GdiCopyPixels(dst + (size_t)sy0 * dstride + sx0, dstride,
                  src + (INT64)(k * sy0) * target->stride + k * sx0, target->stride,
                  sx1 - sx0, sy1 - sy0, k);
    DisplayStatAdd(DISPLAY_STAT_SCREEN, (UINT64)(sx1 - sx0) * (sy1 - sy0) * 4);
    return RECT(sx0, sy0, sx1 - sx0, sy1 - sy0);
}

static bool present_monitor(int head, const Monitor *m, const GdiRenderTarget *target,
                            UINT32 *dst, int dstride, int x0, int y0, int x1, int y1, bool scene)
{
    GdiRect r = copy_monitor(m, target, dst, dstride, x0, y0, x1, y1);
    if (!r.w) return true;
#ifdef NOVA_WM_SCENE_TEST
    if (scene) return DisplaySceneSoftwareDamage(head, r.x, r.y, r.w, r.h);
#else
    (void)scene;
#endif
    DisplayHeadDamage(head, r.x, r.y, r.w, r.h);
    return true;
}

/* Shows the bounds (GdiSetBounds) of the frame */
static bool present_frame(bool scene)
{
    const GdiRenderTarget *target = GdiRasterGetTarget();
    if (!GdiRasterReady()) return false;
    if (target->direct) return true;
    if (!UmScanoutBeforeCpu()) return false;
    GdiRect frame = GdiRasterFrameBounds();
    int x0 = frame.x, y0 = frame.y, x1 = frame.x + frame.w, y1 = frame.y + frame.h;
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
    if (x1 <= x0 || y1 <= y0) return true;
    if (!present_monitor(0, &g_mon[0], target, g.vram, g.vstride, x0, y0, x1, y1, scene))
        return false;
    for (int i = 1; i < g_nmon; i++) {
        int stride;
        UINT32 *v = DisplayHeadSurface(i, &stride);
        if (!v && scene) return false;
        if (v && !present_monitor(i, &g_mon[i], target, v, stride, x0, y0, x1, y1, scene))
            return false;
    }
    return true;
}

void GdiPresent(void) { present_frame(false); }

#ifdef NOVA_WM_SCENE_TEST
bool GdiPresentScene(const VgpuSceneOutput *expected)
{
    if (!expected)
        return DisplayCanPresentWmScene() && !GdiRasterGetTarget()->direct && present_frame(true);

    VgpuSceneOutput output;
    const GdiRenderTarget *target = GdiRasterGetTarget();
    if (!GdiRasterReady() || target->direct || !UmScanoutBeforeCpu() || g_nmon != 1 ||
        !DisplaySceneRamPrimary(&output) || output.epoch != expected->epoch ||
        !um_scanout_same_output(output.screen.ram, expected->screen.ram) ||
        g.vram != PHYS_TO_VIRT(output.screen.phys) ||
        g.vstride != output.screen.stride || g_mon[0].dw != output.screen.stride ||
        g_mon[0].dh != output.screen.lines || g_mon[0].k != 1)
        return false;

    GdiRect frame = GdiRasterFrameBounds();
    if (output.fenced != expected->fenced ||
        (output.fenced && (frame.x || frame.y || frame.w != output.screen.stride || frame.h != output.screen.lines)))
        return false;
    GdiRect r = copy_monitor(&g_mon[0], target, g.vram, g.vstride,
                            frame.x, frame.y, frame.x + frame.w, frame.y + frame.h);
    return r.w && DisplaySceneRamDamage(&output, r.x, r.y, r.w, r.h);
}
#endif

void GdiFlip(void)
{
    if (!GdiRasterReady() || GdiRasterGetTarget()->direct || !DisplayCanFlip() || !UmScanoutBeforeCpu()) return;
    DisplayFlip();                        /* g.vram is now the page on screen */
}

/* -----------------------------------------------------------------------
 * Mouse pointer overlay
 * ----------------------------------------------------------------------- */

static GdiCursorSave g_under;
static UINT32 *g_under_vram;              /* the screen the save-under came from */
static int    g_under_stride;
static int    g_under_head;               /* ... and its display head */

/* The pointer goes on the screen of the monitor it is on: @dx, @dy (back
 * buffer device px) become that screen's px. */

static int floordiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

static bool cursor_target(int *dx, int *dy, GdiCursorTarget *t)
{
    int scale = GdiScale();
    int i = GdiMonitorAt(floordiv(*dx, scale), floordiv(*dy, scale));
    if (i < 0) i = 0;
    const Monitor *m = &g_mon[i];
    if (i == 0) { t->pixels = g.vram; t->stride = g.vstride; }
    else if (!(t->pixels = DisplayHeadSurface(i, &t->stride))) return false;
    t->w = m->dw; t->h = m->dh; t->scale = m->s;
    *dx = floordiv(*dx - m->r.x * scale, m->k);
    *dy = floordiv(*dy - m->r.y * scale, m->k);
    g_under_vram = t->pixels;
    g_under_stride = t->stride;
    g_under_head = i;
    return true;
}

static void cursor_blit(const GdiCursorTarget *t, int dx, int dy, const UINT32 *px,
                        int w, int h, int hx, int hy, int s)
{
    GdiRasterCursorBlit(t, dx, dy, px, w, h, hx, hy, s, &g_under);
    GdiRect r = g_under.rect;
    DisplayHeadDamage(g_under_head, r.x, r.y, r.w, r.h);
}

/* The system pointers are rendered once per shape, scale and phase */
static UINT32 g_sys_px[SYSCUR_BOX * GDI_MAX_SCALE * SYSCUR_BOX * GDI_MAX_SCALE];
static int    g_sys_id, g_sys_scale, g_sys_phase, g_sys_hx, g_sys_hy;
static UINT64 g_sys_scratch[SYSCUR_SCRATCH / 8];      /* the desktop's (it draws the pointer) */

void GdiCursorDrawSys(int dx, int dy, int id, int phase)
{
    if (!GdiRasterReady() || !UmScanoutBeforeCpu()) return;
    g_under.rect.w = g_under.rect.h = 0;
    GdiCursorTarget t;
    if (!cursor_target(&dx, &dy, &t)) return;
    int s = t.scale < 1 ? 1 : t.scale > GDI_MAX_SCALE ? GDI_MAX_SCALE : t.scale;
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
    if (!GdiRasterReady() || !UmScanoutBeforeCpu()) return;
    g_under.rect.w = g_under.rect.h = 0;
    if (!c || c->hidden || c->nframes <= 0) return;
    GdiCursorTarget t;
    if (!cursor_target(&dx, &dy, &t)) return;
    if (frame < 0 || frame >= c->nframes) frame = 0;
    const UINT32 *px = c->argb + (size_t)frame * c->w * c->h;
    cursor_blit(&t, dx, dy, px, c->w, c->h, c->hot_x, c->hot_y, c->dev ? 1 : t.scale);
}

void GdiCursorErase(int dx, int dy)
{
    (void)dx; (void)dy;
    if (!GdiRasterReady() || !g_under_vram || !UmScanoutBeforeCpu()) return;
    GdiRasterCursorRestore(g_under_vram, g_under_stride, &g_under);
    GdiRect r = g_under.rect;
    DisplayHeadDamage(g_under_head, r.x, r.y, r.w, r.h);
    g_under.rect.w = g_under.rect.h = 0;
}

bool GdiCursorBox(int *head, GdiRect *r)
{
    if (!g_under_vram || g_under.rect.w <= 0 || g_under.rect.h <= 0) return false;
    *head = g_under_head;
    *r = g_under.rect;
    return true;
}

void GdiCursorForget(void)
{
    g_under_vram = NULL;
    g_under.rect.w = g_under.rect.h = 0;
}
