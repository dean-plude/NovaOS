/*
 * paint.c — the drawing that only programs do (paint.h): gradients,
 * curves and unscaled pictures, on the surface that raster.c
 * draws on
 */
#include "../../kernel/gdi/raster.h"
#include "paint.h"

static void dev_fill(int y, int x0, int x1, UINT32 n)
{
    x0 = imax(x0, g.cx0);
    x1 = imin(x1, g.cx1);
    for (int x = x0; y >= g.cy0 && y < g.cy1 && x < x1; x++) g.buf[(INT64)y * g.bstride + x] = n;
}

void GdiGradientV(GdiRect r, GdiColor top, GdiColor bottom)
{
    if (!g.ready || r.h <= 0) return;
    int s = g.s, y0 = r.y * s, h = r.h * s;
    int ya = imax(y0, g.by0), yb = imin(y0 + h, g.by1);
    for (int y = ya; y < yb; y++) {
        int t = ((y - y0) * 255) / (h > 1 ? h - 1 : 1);
        dev_fill(y, r.x * s, (r.x + r.w) * s, pixof(GdiLerp(top, bottom, t)));
    }
}

void GdiVLine(int x, int y0, int y1, GdiColor c)
{
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    GdiFillRect(RECT(x, y0, 1, y1 - y0 + 1), c);
}

void GdiDrawImageDevice(int lx, int ly, const UINT32 *px, int w, int h)
{
    if (!g.ready || !px) return;
    int ox = lx * g.s, oy = ly * g.s;
    int x0 = imax(ox, g.cx0), x1 = imin(ox + w, g.cx1);
    int y0 = imax(oy, g.cy0), y1 = imin(oy + h, g.cy1);
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            UINT32 v = px[(size_t)(y - oy) * w + (x - ox)];
            put_argb(x, y, v >> 24, v >> 16 & 0xFF, v >> 8 & 0xFF, v & 0xFF);
        }
}

void GdiDrawImageZoom(int lx, int ly, const UINT32 *px, int w, int h, int k)
{
    if (!g.ready || !px || k < 1) return;
    int ox = lx * g.s, oy = ly * g.s;
    int x0 = imax(ox, g.cx0), x1 = imin(ox + w * k, g.cx1);
    int y0 = imax(oy, g.cy0), y1 = imin(oy + h * k, g.cy1);
    for (int y = y0; y < y1; y++) {
        const UINT32 *row = px + (size_t)((y - oy) / k) * w;
        for (int x = x0; x < x1; x++) {
            UINT32 v = row[(x - ox) / k];
            put_argb(x, y, v >> 24, v >> 16 & 0xFF, v >> 8 & 0xFF, v & 0xFF);
        }
    }
}

void GdiFillUnderCurve(GdiRect r, GdiCurveFn fn, void *ctx, GdiColor c)
{
    if (!g.ready || !fn || r.w <= 0 || r.h <= 0) return;
    int s = g.s;
    UINT32 n = pixof(c);
    /* clamp to the clip rect too: the column fill below writes directly */
    int top = imax(r.y * s, g.cy0) * FX, bot = imin((r.y + r.h) * s, g.cy1);
    for (int x = imax(r.x * s, g.cx0); x < imin((r.x + r.w) * s, g.cx1); x++) {
        int xl = (x * FX + FX / 2) / s;             /* 1/256 logical */
        int yd = fn(xl, ctx) * s;                   /* 1/256 device  */
        if (yd < top) yd = top;
        int yi = yd / FX;
        if (yi >= bot) continue;
        /* partial pixel where the curve crosses, then solid below */
        plot(x, yi, n, ((FX - (yd % FX)) * 255) / FX);
        UINT32 *p = &g.buf[(INT64)(yi + 1) * g.bstride + x];
        for (int y = yi + 1; y < bot; y++, p += g.bstride) *p = n;
    }
}

