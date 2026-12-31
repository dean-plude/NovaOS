/*
 * raster.c — the GDI's drawing: clipping, fills, images, rounded
 * rectangles, shadows and blurs, onto the surface in raster.h
 *
 * Public coordinates are logical pixels; everything is rasterized at
 * device resolution (logical × g.s).  Anti-aliasing is computed from a
 * signed distance to each shape's edge in 1/256-pixel fixed point, so no
 * floating point is needed (the kernel is built without SSE).
 *
 * Blending works directly on native pixels: RGB and BGR framebuffers both
 * keep one channel per byte, and a per-channel blend doesn't care which
 * byte holds which channel.
 *
 * Two places compile this file until the compositor has left the kernel
 * (docs/design/small-kernel.md): the kernel, for window frames, and
 * novaui.dll, for the programs, which draws text and more shapes besides
 * (userland/novaui/text.c, paint.c).  It needs nothing but a surface,
 * memory (mm/vmm.h) and memcpy.
 */

#include "raster.h"
#include "../lib/string.h"
#include "../mm/vmm.h"


GdiSurface g_gdi;

/* Horizontal device span [x0, x1) at uniform coverage a */
static void span(int y, int x0, int x1, UINT32 n, int a)
{
    if (a <= 0 || y < g.cy0 || y >= g.cy1) return;
    x0 = imax(x0, g.cx0);
    x1 = imin(x1, g.cx1);
    UINT32 *p = &g.buf[(INT64)y * g.bstride];
    if (a >= 255) for (int x = x0; x < x1; x++) p[x] = n;
    else          for (int x = x0; x < x1; x++) p[x] = blend(p[x], n, (UINT32)a);
}

/* -----------------------------------------------------------------------
 * Clipping
 * ----------------------------------------------------------------------- */
void GdiSetClip(GdiRect r)
{
    int s = g.s;
    g.cx0 = imax(r.x * s, g.kx0);            g.cy0 = imax(r.y * s, g.ky0);
    g.cx1 = imin((r.x + r.w) * s, g.kx1);    g.cy1 = imin((r.y + r.h) * s, g.ky1);
    if (g.cx1 < g.cx0) g.cx1 = g.cx0;
    if (g.cy1 < g.cy0) g.cy1 = g.cy0;
}

void GdiResetClip(void)
{
    g.cx0 = g.kx0; g.cy0 = g.ky0; g.cx1 = g.kx1; g.cy1 = g.ky1;
}

/* The part of the desktop a frame redraws (logical; the whole desktop
 * when @r is NULL): every clip stays inside it, GdiCacheRestore restores
 * only it and GdiPresent shows only it.  Returns false when it is empty. */
bool GdiSetBounds(const GdiRect *r)
{
    g.kx0 = g.bx0; g.ky0 = g.by0; g.kx1 = g.bx1; g.ky1 = g.by1;
    if (r && !g.direct) {
        int s = g.s;
        g.kx0 = imax(r->x * s, g.bx0);               g.ky0 = imax(r->y * s, g.by0);
        g.kx1 = imin((r->x + r->w) * s, g.bx1);      g.ky1 = imin((r->y + r->h) * s, g.by1);
        if (g.kx1 < g.kx0) g.kx1 = g.kx0;
        if (g.ky1 < g.ky0) g.ky1 = g.ky0;
    }
    g.outside = false;
    GdiResetClip();
    return g.kx1 > g.kx0 && g.ky1 > g.ky0;
}

/* Since GdiSetBounds: a backdrop needed pixels outside the bounds (they
 * hold the last frame, not what is under it), so the frame is wrong
 * there and must be drawn whole */
bool GdiBoundsSpoiled(void) { return g.outside; }

/* The clip in logical px, rounded out */
GdiRect GdiClipRect(void)
{
    int s = g.s, x0 = g.cx0 / s, y0 = g.cy0 / s;
    int x1 = (g.cx1 + s - 1) / s, y1 = (g.cy1 + s - 1) / s;
    if (g.cx0 < 0) x0 = -((-g.cx0 + s - 1) / s);
    if (g.cy0 < 0) y0 = -((-g.cy0 + s - 1) / s);
    return RECT(x0, y0, x1 - x0, y1 - y0);
}

/* @r (logical) meets the clip */
bool GdiInClip(GdiRect r)
{
    int s = g.s;
    return r.w > 0 && r.h > 0 && r.x * s < g.cx1 && (r.x + r.w) * s > g.cx0 &&
           r.y * s < g.cy1 && (r.y + r.h) * s > g.cy0;
}

int GdiScale(void)   { return g.ready ? g.s  : 1; }

/* -----------------------------------------------------------------------
 * Color math
 * ----------------------------------------------------------------------- */
GdiColor GdiLerp(GdiColor a, GdiColor b, int t)
{
    if (t <= 0) return a;
    if (t >= 255) return b;
    int ra = GDI_R(a), ga = GDI_G(a), ba = GDI_B(a);
    int rb = GDI_R(b), gb = GDI_G(b), bb = GDI_B(b);
    int r  = ra + ((rb - ra) * t) / 255;
    int gg = ga + ((gb - ga) * t) / 255;
    int bl = ba + ((bb - ba) * t) / 255;
    return GDI_C(r, gg, bl);
}

/* -----------------------------------------------------------------------
 * Axis-aligned fills (edges are always on device pixel boundaries)
 * ----------------------------------------------------------------------- */
static void dev_fill(int x0, int y0, int x1, int y1, UINT32 n, int a)
{
    y0 = imax(y0, g.by0);
    y1 = imin(y1, g.by1);
    for (int y = y0; y < y1; y++) span(y, x0, x1, n, a);
}

void GdiFillRect(GdiRect r, GdiColor c)
{
    if (!g.ready) return;
    int s = g.s;
    dev_fill(r.x * s, r.y * s, (r.x + r.w) * s, (r.y + r.h) * s, pixof(c), 255);
}

void GdiAlphaFill(GdiRect r, GdiColor c, int alpha)
{
    if (!g.ready || alpha <= 0) return;
    int s = g.s;
    dev_fill(r.x * s, r.y * s, (r.x + r.w) * s, (r.y + r.h) * s, pixof(c),
             imin(alpha, 255));
}

/* What the screen shows (the back buffer: every window composed, the
 * pointer not) in logical pixels from (@x, @y) on the primary monitor,
 * @w * @h of them as 0x00RRGGBB into @out (@w per row); pixels off the
 * screen are black.  Programs' screen captures (BitBlt from GetDC(NULL)) */
void GdiReadScreen(int x, int y, int w, int h, UINT32 *out)
{
    for (int j = 0; j < h; j++) {
        UINT32 *o = out + (size_t)j * w;
        int dy = (y + j) * g.s;
        for (int i = 0; i < w; i++) {
            int dx = (x + i) * g.s;
            if (!g.ready || !g.buf || dx < g.bx0 || dy < g.by0 || dx >= g.bx1 || dy >= g.by1 || dx >= g.dw || dy >= g.dh) { o[i] = 0; continue; }
            UINT32 v = g.buf[(size_t)dy * g.bstride + dx] & 0xFFFFFF;
            o[i] = g.bgr ? v : ((v & 0xFF) << 16) | (v & 0xFF00) | (v >> 16);
        }
    }
}

void GdiBlitBGRAScaled(GdiRect dst, const UINT32 *src, int src_stride, int k)
{
    if (!g.ready || !src || k < 1) return;
    if (k > 1) {                                /* device px (x, y) shows source px (x, y) * k / s */
        int sc = g.s, ox = dst.x * sc, oy = dst.y * sc;
        int x0 = imax(ox, g.cx0), y0 = imax(oy, g.cy0);
        int x1 = imin(ox + dst.w * sc, g.cx1), y1 = imin(oy + dst.h * sc, g.cy1);
        for (int y = y0; y < y1; y++) {
            const UINT32 *row = src + (size_t)((y - oy) * k / sc) * src_stride;
            UINT32 *out = g.buf + (INT64)y * g.bstride;
            for (int x = x0; x < x1; x++) out[x] = pixof(row[(x - ox) * k / sc]);
        }
        return;
    }
    int sc = g.s;
    int x0 = imax(dst.x * sc, g.cx0), y0 = imax(dst.y * sc, g.cy0);
    int x1 = imin((dst.x + dst.w) * sc, g.cx1), y1 = imin((dst.y + dst.h) * sc, g.cy1);
    for (int y = y0; y < y1; y++) {
        int sy = (y / sc) - dst.y;
        if (sy < 0 || sy >= dst.h) continue;
        const UINT32 *row = src + (size_t)sy * src_stride;
        UINT32 *out = g.buf + (INT64)y * g.bstride;
        for (int x = x0; x < x1; x++) {
            int sx = (x / sc) - dst.x;
            if (sx < 0 || sx >= dst.w) continue;
            out[x] = pixof(row[sx]);
        }
    }
}

void GdiBlendBGRAScaled(GdiRect dst, const UINT32 *src, int src_stride, int k)
{
    if (!g.ready || !src || k < 1) return;
    int sc = g.s, ox = dst.x * sc, oy = dst.y * sc;
    int x0 = imax(ox, g.cx0), y0 = imax(oy, g.cy0);
    int x1 = imin(ox + dst.w * sc, g.cx1), y1 = imin(oy + dst.h * sc, g.cy1);
    for (int y = y0; y < y1; y++) {
        const UINT32 *row = src + (size_t)((y - oy) * k / sc) * src_stride;
        UINT32 *out = g.buf + (INT64)y * g.bstride;
        for (int x = x0; x < x1; x++) {
            UINT32 v = row[(x - ox) * k / sc], n = pixof(v & 0xFFFFFF), na = 255 - (v >> 24);
            if (na) {
                UINT32 rb = n & 0xFF00FF, gg = n & 0x00FF00, d = blend(out[x], 0, 255 - na);
                rb += d & 0xFF00FF; gg += d & 0x00FF00;     /* (at most 255 each, unless the program's colour is over its opacity) */
                rb |= ((rb >> 8) & 0x010001) * 0xFF; gg |= ((gg >> 8) & 0x000100) * 0xFF;
                n = (rb & 0xFF00FF) | (gg & 0x00FF00);
            }
            out[x] = n;
        }
    }
}

void GdiDrawImage(GdiRect dst, const UINT32 *px, int sw, int sh)
{
    if (!g.ready || !px || sw <= 0 || sh <= 0 || dst.w <= 0 || dst.h <= 0) return;
    int s = g.s, ox0 = dst.x * s, oy0 = dst.y * s, dw = dst.w * s, dh = dst.h * s;
    int x0 = imax(ox0, g.cx0), x1 = imin(ox0 + dw, g.cx1);
    int y0 = imax(oy0, g.cy0), y1 = imin(oy0 + dh, g.cy1);
    bool box = sw >= dw && sh >= dh;              /* shrinking: average; else bilinear */

    for (int y = y0; y < y1; y++) {
        int oy = y - oy0;
        for (int x = x0; x < x1; x++) {
            int ox = x - ox0;
            UINT64 sa = 0, sr = 0, sg = 0, sb = 0, wsum = 0;
            if (box) {
                int sx0 = ox * sw / dw, sx1 = ((ox + 1) * sw + dw - 1) / dw;
                int sy0 = oy * sh / dh, sy1 = ((oy + 1) * sh + dh - 1) / dh;
                if (sx1 > sw) sx1 = sw;
                if (sy1 > sh) sy1 = sh;
                for (int yy = sy0; yy < sy1; yy++)
                    for (int xx = sx0; xx < sx1; xx++) {
                        UINT32 v = px[(size_t)yy * sw + xx], a = v >> 24;
                        sa += a;
                        sr += (UINT64)(v >> 16 & 0xFF) * a;
                        sg += (UINT64)(v >> 8 & 0xFF) * a;
                        sb += (UINT64)(v & 0xFF) * a;
                        wsum++;
                    }
                if (!wsum || !sa) continue;
                put_argb(x, y, (UINT32)(sa / wsum), (UINT32)(sr / sa), (UINT32)(sg / sa), (UINT32)(sb / sa));
            } else {
                /* sample centre in source pixels, 8.8 fixed point */
                int fx = (int)(((INT64)(2 * ox + 1) * sw * 128) / dw) - 128;
                int fy = (int)(((INT64)(2 * oy + 1) * sh * 128) / dh) - 128;
                if (fx < 0) fx = 0;
                if (fy < 0) fy = 0;
                int ix = fx >> 8, iy = fy >> 8, tx = fx & 255, ty = fy & 255;
                for (int k = 0; k < 4; k++) {
                    int xx = imin(ix + (k & 1), sw - 1), yy = imin(iy + (k >> 1), sh - 1);
                    UINT32 w = (UINT32)((k & 1) ? tx : 256 - tx) * (UINT32)((k >> 1) ? ty : 256 - ty);
                    UINT32 v = px[(size_t)yy * sw + xx];
                    UINT64 wa = (UINT64)w * (v >> 24);
                    sa += wa;
                    sr += wa * (v >> 16 & 0xFF);
                    sg += wa * (v >> 8 & 0xFF);
                    sb += wa * (v & 0xFF);
                }
                if (!sa) continue;
                put_argb(x, y, (UINT32)(sa >> 16), (UINT32)(sr / sa), (UINT32)(sg / sa), (UINT32)(sb / sa));
            }
        }
    }
}

/* A picture of coverage only (8 bits a pixel, @w x @h, @k pixels per logical
 * one) at logical (@lx, @ly), in one colour: text that a program drew */
void GdiDrawMask(int lx, int ly, const UINT8 *cov, int w, int h, int k, GdiColor c)
{
    if (!g.ready || !cov || k < 1) return;
    int s = g.s, ox = lx * s, oy = ly * s, n = imax(1, k / s);     /* (@n x @n of them to a device pixel) */
    int x0 = imax(ox, g.cx0), x1 = imin(ox + w * s / k, g.cx1);
    int y0 = imax(oy, g.cy0), y1 = imin(oy + h * s / k, g.cy1);
    UINT32 col = pixof(c);
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            int sx = (x - ox) * k / s, sy = (y - oy) * k / s, a = 0;
            for (int j = 0; j < n; j++)
                for (int i = 0; i < n; i++) a += sx + i < w && sy + j < h ? cov[(size_t)(sy + j) * w + sx + i] : 0;
            plot(x, y, col, a / (n * n));
        }
}

/* -----------------------------------------------------------------------
 * Rounded rectangles
 * ----------------------------------------------------------------------- */
typedef struct { int x0, y0, x1, y1, r; } RBox;   /* device px, [x0,x1) */

static RBox rbox_of(GdiRect r, int rad)
{
    int s = g.s;
    RBox b = { r.x * s, r.y * s, (r.x + r.w) * s, (r.y + r.h) * s, rad * s };
    int lim = imin(b.x1 - b.x0, b.y1 - b.y0) / 2;
    if (b.r > lim) b.r = lim;
    if (b.r < 0)   b.r = 0;
    return b;
}

/* Signed distance (1/256 px, negative inside) from the centre of device
 * pixel (px, py) to the rounded box. */
static int rbox_sd(const RBox *b, int px, int py)
{
    int qx = iabs((2 * px + 1) * FX - (b->x0 + b->x1) * FX) / 2
             - ((b->x1 - b->x0) * FX / 2 - b->r * FX);
    int qy = iabs((2 * py + 1) * FX - (b->y0 + b->y1) * FX) / 2
             - ((b->y1 - b->y0) * FX / 2 - b->r * FX);
    int outside;
    if (qx > 0 && qy > 0)
        outside = (int)isqrt64((UINT64)((INT64)qx * qx + (INT64)qy * qy));
    else
        outside = imax(imax(qx, qy), 0);
    int inside = imin(imax(qx, qy), 0);
    return outside + inside - b->r * FX;
}

/* Fill a rounded box; the colour may vary per row (vertical gradient). */
static void rbox_fill(const RBox *b, GdiColor top, GdiColor bottom, int alpha)
{
    if (b->x1 <= b->x0 || b->y1 <= b->y0 || alpha <= 0) return;
    bool   grad = (top != bottom);
    UINT32 n    = pixof(top);
    int    h    = b->y1 - b->y0;
    int    ya   = imax(b->y0, g.by0), yb = imin(b->y1, g.by1);

    for (int y = ya; y < yb; y++) {
        if (grad)
            n = pixof(GdiLerp(top, bottom, ((y - b->y0) * 255) / (h > 1 ? h - 1 : 1)));
        if (y >= b->y0 + b->r && y < b->y1 - b->r) {        /* straight rows */
            span(y, b->x0, b->x1, n, alpha);
            continue;
        }
        /* Corner rows: anti-alias the two corner zones, fill between */
        for (int x = b->x0; x < b->x0 + b->r; x++)
            plot(x, y, n, cov_of(rbox_sd(b, x, y)) * alpha / 255);
        for (int x = b->x1 - b->r; x < b->x1; x++)
            plot(x, y, n, cov_of(rbox_sd(b, x, y)) * alpha / 255);
        span(y, b->x0 + b->r, b->x1 - b->r, n, alpha);
    }
}

/* 1-logical-pixel border: coverage(outer) − coverage(inner) */
static void rbox_stroke(const RBox *b, GdiColor c)
{
    int    t     = g.s;
    RBox   in    = { b->x0 + t, b->y0 + t, b->x1 - t, b->y1 - t, imax(b->r - t, 0) };
    bool   hasin = in.x1 > in.x0 && in.y1 > in.y0;
    UINT32 n     = pixof(c);
    int    band  = b->r + t;
    int    ya    = imax(b->y0, g.by0), yb = imin(b->y1, g.by1);

    for (int y = ya; y < yb; y++) {
        if (y >= b->y0 + band && y < b->y1 - band) {       /* straight sides */
            span(y, b->x0, b->x0 + t, n, 255);
            span(y, b->x1 - t, b->x1, n, 255);
            continue;
        }
        for (int x = imax(b->x0, g.bx0); x < imin(b->x1, g.bx1); x++) {
            int co = cov_of(rbox_sd(b, x, y));
            int ci = hasin ? cov_of(rbox_sd(&in, x, y)) : 0;
            plot(x, y, n, co - ci);
        }
    }
}

void GdiRoundRect(GdiRect r, int rad, GdiColor fill, GdiColor border)
{
    if (!g.ready || r.w <= 0 || r.h <= 0) return;
    RBox b = rbox_of(r, rad);
    if (fill != GDI_TRANSPARENT)   rbox_fill(&b, fill, fill, 255);
    if (border != GDI_TRANSPARENT) rbox_stroke(&b, border);
}

void GdiRoundAlpha(GdiRect r, int rad, GdiColor c, int alpha)
{
    if (!g.ready || r.w <= 0 || r.h <= 0) return;
    RBox b = rbox_of(r, rad);
    rbox_fill(&b, c, c, imin(alpha, 255));
}

void GdiRoundBorderAlpha(GdiRect r, int rad, GdiColor c, int alpha)
{
    if (!g.ready || r.w <= 0 || r.h <= 0) return;
    RBox b = rbox_of(r, rad);
    UINT32 n = pixof(c);
    int w = g.s * FX;                             /* one logical pixel wide */
    /* Pixels further than the radius and the stroke inside every edge
     * are all "well inside" (below): their rows skip from ix0 to ix1 */
    int m = b.r + g.s + 2;
    int ix0 = b.x0 + m, ix1 = b.x1 - m, iy0 = b.y0 + m, iy1 = b.y1 - m;
    for (int y = imax(b.y0, g.cy0); y < imin(b.y1, g.cy1); y++) {
        bool hole = ix0 < ix1 && y >= iy0 && y < iy1;
        for (int x = imax(b.x0, g.cx0); x < imin(b.x1, g.cx1); x++) {
            if (hole && x >= ix0 && x < ix1) { x = ix1 - 1; continue; }
            int sd = rbox_sd(&b, x, y);
            if (sd < -w - FX) continue;           /* well inside: nothing to draw */
            int cv = cov_of(sd) - cov_of(sd + w);
            if (cv > 0) plot(x, y, n, cv * alpha / 255);
        }
    }
}

void GdiRoundGradV(GdiRect r, int rad, GdiColor top, GdiColor bottom)
{
    if (!g.ready || r.w <= 0 || r.h <= 0) return;
    RBox b = rbox_of(r, rad);
    rbox_fill(&b, top, bottom, 255);
}

void GdiDropShadow(GdiRect r, int rad, int blur, int alpha)
{
    GdiDropShadowAround(r, rad, blur, alpha, RECT(0, 0, 0, 0), 0);
}

void GdiDropShadowAround(GdiRect r, int rad, int blur, int alpha, GdiRect cover, int cover_rad)
{
    if (!g.ready || r.w <= 0 || r.h <= 0 || blur <= 0 || alpha <= 0) return;
    RBox   b   = rbox_of(r, rad);
    int    bl  = blur * g.s * FX;           /* fade distance, fixed point */
    int    m   = blur * g.s;
    UINT32 blk = pixof(GDI_BLACK);
    int ya = imax(b.y0 - m, g.cy0), yb = imin(b.y1 + m, g.cy1);   /* (only what the clip lets through) */
    int xa = imax(b.x0 - m, g.cx0), xb = imin(b.x1 + m, g.cx1);
    /* The part of @cover certain to be covered (its rounded corners cut
     * off), in device pixels: nothing there needs a shadow */
    int s = g.s;
    int hx0 = (cover.x + cover_rad) * s, hx1 = (cover.x + cover.w - cover_rad) * s;
    int hy0 = (cover.y + cover_rad) * s, hy1 = (cover.y + cover.h - cover_rad) * s;
    bool hole = cover.w > 0 && cover.h > 0 && hx0 < hx1 && hy0 < hy1;

    for (int y = ya; y < yb; y++) {
        bool row_in_hole = hole && y >= hy0 && y < hy1;
        for (int x = xa; x < xb; x++) {
            if (row_in_hole && x >= hx0 && x < hx1) { x = hx1 - 1; continue; }
            int sd = rbox_sd(&b, x, y);
            if (sd >= bl) continue;
            int a = alpha;
            if (sd > 0) {                        /* quadratic falloff */
                int f = ((bl - sd) * 255) / bl;  /* 0..255 */
                a = (alpha * f * f) / (255 * 255);
            }
            plot(x, y, blk, a);
        }
    }
}

/* -----------------------------------------------------------------------
 * Circles and polygons
 * ----------------------------------------------------------------------- */
void GdiFillCircle(int cx, int cy, int rad, GdiColor c)
{
    if (!g.ready || rad <= 0) return;
    int s = g.s;
    /* Centre of logical pixel (cx, cy); diameter 2*rad+1 logical px */
    int ccx = (2 * cx + 1) * s * FX / 2, ccy = (2 * cy + 1) * s * FX / 2;
    int R   = (2 * rad + 1) * s * FX / 2;
    int ext = (R / FX) + 2;
    UINT32 n = pixof(c);
    int x0 = ccx / FX - ext, x1 = ccx / FX + ext;
    int y0 = ccy / FX - ext, y1 = ccy / FX + ext;
    for (int y = imax(y0, g.by0); y <= imin(y1, g.by1 - 1); y++) {
        for (int x = imax(x0, g.bx0); x <= imin(x1, g.bx1 - 1); x++) {
            INT64 dx = (INT64)x * FX + FX / 2 - ccx;
            INT64 dy = (INT64)y * FX + FX / 2 - ccy;
            int d = (int)isqrt64((UINT64)(dx * dx + dy * dy));
            plot(x, y, n, cov_of(d - R));
        }
    }
}

#define POLY_MAX 16

/* Signed distance (1/256 px, negative inside) from point (px,py), given
 * in 1/256 device px, to a polygon given in the same units. */
static int poly_sd(const GdiPoint *p, int n, int px, int py)
{
    INT64 best = -1;
    bool  in   = false;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        INT64 ax = p[j].x, ay = p[j].y, bx = p[i].x, by = p[i].y;
        /* crossing test for inside/outside */
        if (((ay > py) != (by > py)) &&
            (px < ax + (bx - ax) * (py - ay) / (by - ay)))
            in = !in;
        /* distance to segment */
        INT64 ex = bx - ax, ey = by - ay;
        INT64 wx = px - ax, wy = py - ay;
        INT64 len2 = ex * ex + ey * ey;
        INT64 cx = ax, cy = ay;
        if (len2 > 0) {
            INT64 dot = wx * ex + wy * ey;
            if (dot >= len2)   { cx = bx; cy = by; }
            else if (dot > 0)  { cx = ax + ex * dot / len2; cy = ay + ey * dot / len2; }
        }
        INT64 dx = px - cx, dy = py - cy;
        INT64 d2 = dx * dx + dy * dy;
        if (best < 0 || d2 < best) best = d2;
    }
    int d = (int)isqrt64((UINT64)(best < 0 ? 0 : best));
    return in ? -d : d;
}

/* Convert 1/16 logical vertices to 1/256 device units, offset by (ox, oy)
 * device px; returns the device bounding box. */
static int poly_to_dev_s(const GdiPoint *src, int n, int sc, int ox, int oy, GdiPoint *dst,
                         int *bx0, int *by0, int *bx1, int *by1)
{
    if (n > POLY_MAX) n = POLY_MAX;
    int f = sc * (FX / 16);
    *bx0 = *by0 = 0x7FFFFFFF; *bx1 = *by1 = -0x7FFFFFFF;
    for (int i = 0; i < n; i++) {
        dst[i].x = src[i].x * f + ox * FX;
        dst[i].y = src[i].y * f + oy * FX;
        *bx0 = imin(*bx0, dst[i].x / FX); *bx1 = imax(*bx1, dst[i].x / FX);
        *by0 = imin(*by0, dst[i].y / FX); *by1 = imax(*by1, dst[i].y / FX);
    }
    return n;
}

static int poly_to_dev(const GdiPoint *src, int n, int ox, int oy, GdiPoint *dst,
                       int *bx0, int *by0, int *bx1, int *by1)
{
    return poly_to_dev_s(src, n, g.s, ox, oy, dst, bx0, by0, bx1, by1);
}

void GdiFillPolygon(const GdiPoint *pts, int n, GdiColor c)
{
    if (!g.ready || n < 3) return;
    GdiPoint d[POLY_MAX];
    int x0, y0, x1, y1;
    n = poly_to_dev(pts, n, 0, 0, d, &x0, &y0, &x1, &y1);
    UINT32 col = pixof(c);
    for (int y = imax(y0 - 1, g.by0); y <= imin(y1 + 1, g.by1 - 1); y++)
        for (int x = imax(x0 - 1, g.bx0); x <= imin(x1 + 1, g.bx1 - 1); x++)
            plot(x, y, col, cov_of(poly_sd(d, n, x * FX + FX / 2, y * FX + FX / 2)));
}

void GdiLine(GdiPoint a, GdiPoint b, int width16, GdiColor c)
{
    /* A thin quad around the segment; endpoints in 1/16 logical px */
    int dx = b.x - a.x, dy = b.y - a.y;
    int len = (int)isqrt64((UINT64)((INT64)dx * dx + (INT64)dy * dy));
    if (len == 0 || width16 <= 0) return;
    int nx = -dy * width16 / (2 * len), ny = dx * width16 / (2 * len);
    GdiPoint q[4] = {
        { a.x + nx, a.y + ny }, { b.x + nx, b.y + ny },
        { b.x - nx, b.y - ny }, { a.x - nx, a.y - ny },
    };
    GdiFillPolygon(q, 4, c);
}

/* -----------------------------------------------------------------------
 * Blur ("acrylic" backdrops, text shadows)
 * ----------------------------------------------------------------------- */

/* One box-blur pass of radius r along rows (stride 1) or columns, on
 * packed pixels: each byte lane is a channel.  tmp holds n values. */
static void box_pass32(UINT32 *p, int n, int step, int r, UINT32 *tmp)
{
    if (n <= 1 || r <= 0) return;
    UINT32 s0 = 0, s1 = 0, s2 = 0, d = (UINT32)(2 * r + 1);
    for (int i = 0; i < n; i++) tmp[i] = p[(size_t)i * step];
    for (int k = -r; k <= r; k++) {
        UINT32 v = tmp[imin(imax(k, 0), n - 1)];
        s0 += v & 0xFF; s1 += (v >> 8) & 0xFF; s2 += (v >> 16) & 0xFF;
    }
    for (int i = 0; i < n; i++) {
        p[(size_t)i * step] = (s0 / d) | (s1 / d) << 8 | (s2 / d) << 16;
        UINT32 a = tmp[imin(i + r + 1, n - 1)], b = tmp[imax(i - r, 0)];
        s0 += (a & 0xFF) - (b & 0xFF);
        s1 += ((a >> 8) & 0xFF) - ((b >> 8) & 0xFF);
        s2 += ((a >> 16) & 0xFF) - ((b >> 16) & 0xFF);
    }
}

/* Three box passes each way approximate a Gaussian of about 2r */
static void blur32(UINT32 *p, int w, int h, int r, UINT32 *tmp)
{
    for (int it = 0; it < 3; it++) {
        for (int y = 0; y < h; y++) box_pass32(p + (size_t)y * w, w, 1, r, tmp);
        for (int x = 0; x < w; x++) box_pass32(p + x, h, w, r, tmp);
    }
}

/* Blurred backdrops are cached per region: the blur is redone only when
 * the pixels underneath have changed, which matters because the dock and
 * tray are composited on every frame.  The blur runs on the region shrunk
 * BD_DOWN times each way (the average of each block) and is scaled back
 * up: the box radius is many pixels, so the result looks the same, and a
 * window-sized backdrop (File Explorer's acrylic) costs a sixteenth.  The
 * shrunk pixels are also what tells a change. */
#define BD_CACHE 4
#define BD_DOWN  4
static struct {
    int x0, y0, w, h, br;
    UINT64 sum;
    UINT32 *img;
    UINT32 age;
} g_bd[BD_CACHE];
static UINT32 g_bd_clock;

/* The region's average of each BD_DOWN x BD_DOWN block into @out
 * (@sw x @sh), and a checksum of it */
static UINT64 shrink(int x0, int y0, int w, int h, UINT32 *out, int sw, int sh)
{
    UINT64 sum = 1469598103934665603ull;
    for (int by = 0; by < sh; by++) {
        int ya = y0 + by * BD_DOWN, yb = imin(ya + BD_DOWN, y0 + h);
        for (int bx = 0; bx < sw; bx++) {
            int xa = x0 + bx * BD_DOWN, xb = imin(xa + BD_DOWN, x0 + w);
            UINT32 rb = 0, gg = 0, n = (UINT32)((yb - ya) * (xb - xa));
            for (int y = ya; y < yb; y++) {
                const UINT32 *row = g.buf + (INT64)y * g.bstride;
                for (int x = xa; x < xb; x++) { rb += row[x] & 0xFF00FF; gg += row[x] & 0x00FF00; }
            }
            /* (16 pixels at most: the sums of a lane stay within its 16 bits) */
            UINT32 v = ((((rb & 0xFFFF) / n) | (((rb >> 16) / n) << 16)) & 0xFF00FF) | (((gg >> 8) / n) << 8 & 0x00FF00);
            out[(size_t)by * sw + bx] = v;
            sum = (sum ^ v) * 1099511628211ull;
        }
    }
    return sum;
}

/* @small (@sw x @sh, one pixel per BD_DOWN-pixel block) scaled up to @img
 * (@w x @h), bilinear between the block centres */
static void grow(const UINT32 *small, int sw, int sh, UINT32 *img, int w, int h)
{
    for (int y = 0; y < h; y++) {
        int fy = imax((y * 2 + 1) * 128 / BD_DOWN - 128, 0);   /* source row, 1/256 */
        int y0 = imin(fy >> 8, sh - 1), y1 = imin(y0 + 1, sh - 1), ty = fy & 255;
        const UINT32 *r0 = small + (size_t)y0 * sw, *r1 = small + (size_t)y1 * sw;
        UINT32 *o = img + (size_t)y * w;
        for (int x = 0; x < w; x++) {
            int fx = imax((x * 2 + 1) * 128 / BD_DOWN - 128, 0);
            int x0 = imin(fx >> 8, sw - 1), x1 = imin(x0 + 1, sw - 1), tx = fx & 255;
            UINT32 top = blend(r0[x0], r0[x1], (UINT32)tx), bot = blend(r1[x0], r1[x1], (UINT32)tx);
            o[x] = blend(top, bot, (UINT32)ty);
        }
    }
}

static UINT32 *blurred(int x0, int y0, int w, int h, int br)
{
    int sw = (w + BD_DOWN - 1) / BD_DOWN, sh = (h + BD_DOWN - 1) / BD_DOWN;
    UINT32 *small = kmalloc((size_t)sw * sh * 4 + (size_t)imax(sw, sh) * 4);
    if (!small) return NULL;
    UINT64 sum = shrink(x0, y0, w, h, small, sw, sh);
    int slot = 0;
    for (int i = 0; i < BD_CACHE; i++) {
        if (g_bd[i].img && g_bd[i].x0 == x0 && g_bd[i].y0 == y0 && g_bd[i].w == w && g_bd[i].h == h && g_bd[i].br == br) {
            g_bd[i].age = ++g_bd_clock;
            if (g_bd[i].sum == sum) { kfree(small); return g_bd[i].img; }   /* unchanged: reuse */
            slot = i;
            goto refill;
        }
        if (g_bd[i].age < g_bd[slot].age) slot = i;
    }
    kfree(g_bd[slot].img);
    g_bd[slot].img = kmalloc((size_t)w * h * 4);
    if (!g_bd[slot].img) { kfree(small); return NULL; }
    g_bd[slot].x0 = x0; g_bd[slot].y0 = y0; g_bd[slot].w = w; g_bd[slot].h = h; g_bd[slot].br = br;
    g_bd[slot].age = ++g_bd_clock;
refill:
    blur32(small, sw, sh, imax(1, (br + BD_DOWN / 2) / BD_DOWN), small + (size_t)sw * sh);
    grow(small, sw, sh, g_bd[slot].img, w, h);
    kfree(small);
    g_bd[slot].sum = sum;
    return g_bd[slot].img;
}

void GdiBackdrop(GdiRect r, int rad, int blur, GdiColor tint, int tint_alpha)
{
    if (!g.ready || r.w <= 0 || r.h <= 0) return;
    RBox b = rbox_of(r, rad);
    int br = imax(1, blur * g.s / 3);             /* box radius per pass, device px */
    /* the region read (a margin so edges blur against what is outside) */
    int x0 = imax(b.x0 - 3 * br, g.bx0), y0 = imax(b.y0 - 3 * br, g.by0);
    int x1 = imin(b.x1 + 3 * br, g.bx1), y1 = imin(b.y1 + 3 * br, g.by1);
    int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return;
    if (b.x1 <= g.cx0 || b.x0 >= g.cx1 || b.y1 <= g.cy0 || b.y0 >= g.cy1) return;   /* (nothing to draw) */
    if (x0 < g.kx0 || y0 < g.ky0 || x1 > g.kx1 || y1 > g.ky1) g.outside = true;     /* (GdiBoundsSpoiled) */
    UINT32 *img = blurred(x0, y0, w, h, br), *tmp = img;
    UINT32 tn = pixof(tint);
    int cx0 = imax(b.x0, g.cx0), cx1 = imin(b.x1, g.cx1);
    int cy0 = imax(b.y0, g.cy0), cy1 = imin(b.y1, g.cy1);
    for (int y = cy0; y < cy1; y++) {
        UINT32 *row = g.buf + (INT64)y * g.bstride;
        for (int x = cx0; x < cx1; x++) {
            int c = cov_of(rbox_sd(&b, x, y));
            if (!c) continue;
            UINT32 v = (img && tmp) ? img[(size_t)(y - y0) * w + (x - x0)] : row[x];
            v = blend(v, tn, (UINT32)tint_alpha);
            row[x] = c >= 255 ? v : blend(row[x], v, (UINT32)c);
        }
    }
}
