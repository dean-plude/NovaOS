/*
 * raster.h — inside the GDI: the surface being drawn on, and the pixel
 * helpers raster.c, gdi.c and novaui.dll's share.  Apps include gdi.h.
 */

#pragma once

#include "gdi.h"

#define FX            256     /* fixed-point one: 1/256 device pixel */

/* -----------------------------------------------------------------------
 * Surface state
 *
 * In the kernel the back buffer covers the whole virtual desktop: every
 * monitor's rectangle, laid out around the primary one at (0, 0) (so
 * coordinates left of or above it are negative).  g.buf points at the
 * primary's top left corner inside it; [bx0, bx1) x [by0, by1) are its
 * device bounds.  In novaui.dll it is the client area of the window being
 * painted.
 * ----------------------------------------------------------------------- */
typedef struct {
    UINT32 *vram;  int vstride;   /* the primary's framebuffer (page being drawn) */
    UINT32 *base;                 /* back buffer allocation */
    UINT32 *buf;   int bstride;   /* back buffer at device (0, 0) (== vram if none) */
    int     bx0, by0, bx1, by1;   /* back buffer bounds, device px */
    int     dw, dh;               /* the primary's device size */
    int     s;                    /* scale: device px per logical px */
    int     lw, lh;               /* the primary's logical size */
    int     cx0, cy0, cx1, cy1;   /* clip rectangle, device px, [x0,x1) */
    int     kx0, ky0, kx1, ky1;   /* what this frame redraws (GdiSetBounds): the clip never leaves it */
    int     px0, py0, px1, py1;   /* ... the last frame's, for the page off screen */
    bool    outside;              /* a backdrop wanted pixels outside the bounds */
    UINT32 *cache;                /* saved copy of the back buffer */
    bool    cache_valid;
    bool    direct;               /* no back buffer: drawing goes to vram */
    bool    bgr, ready;
} GdiSurface;
extern GdiSurface g_gdi;
#define g g_gdi

static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline int iabs(int a)        { return a < 0 ? -a : a; }

/* Logical GdiColor (0x00BBGGRR) → native framebuffer pixel */
static inline UINT32 pixof(GdiColor c)
{
    UINT32 r = c & 0xFF, gg = (c >> 8) & 0xFF, b = (c >> 16) & 0xFF;
    if (g.bgr)
        return (r << 16) | (gg << 8) | b;   /* byte0 = Blue */
    return (b << 16) | (gg << 8) | r;       /* byte0 = Red  */
}

/* d + (s - d) * a / 255, per channel, on packed pixels */
static inline UINT32 blend(UINT32 d, UINT32 s, UINT32 a)
{
    UINT32 na = 255 - a;
    UINT32 rb = (s & 0xFF00FF) * a + (d & 0xFF00FF) * na;
    UINT32 gg = (s & 0x00FF00) * a + (d & 0x00FF00) * na;
    rb = ((rb + 0x800080 + ((rb >> 8) & 0xFF00FF)) >> 8) & 0xFF00FF;
    gg = ((gg + 0x008000 + ((gg >> 8) & 0x00FF00)) >> 8) & 0x00FF00;
    return rb | gg;
}

/* Blend one device pixel into the back buffer; a = coverage 0..255 */
static inline void plot(int x, int y, UINT32 n, int a)
{
    if (a <= 0 || x < g.cx0 || x >= g.cx1 || y < g.cy0 || y >= g.cy1)
        return;
    UINT32 *p = &g.buf[(INT64)y * g.bstride + x];
    *p = (a >= 255) ? n : blend(*p, n, (UINT32)a);
}

/* Signed distance → coverage 0..255 (pixel-centre sampling, 1px ramp) */
static inline int cov_of(int sd)
{
    int c = FX / 2 - sd;
    if (c <= 0) return 0;
    if (c >= FX) return 255;
    return (c * 255) / FX;
}

static inline UINT32 isqrt64(UINT64 v)
{
    UINT64 r = 0, bit = (UINT64)1 << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else              { r >>= 1; }
        bit >>= 2;
    }
    return (UINT32)r;
}

/* Blend one straight-alpha 0xAARRGGBB value at device (x, y) (in the clip) */
static inline void put_argb(int x, int y, UINT32 a, UINT32 r, UINT32 gg, UINT32 b)
{
    if (!a) return;
    UINT32 *p = &g.buf[(INT64)y * g.bstride + x];
    UINT32 n = pixof(r | gg << 8 | b << 16);
    *p = a >= 255 ? n : blend(*p, n, a);
}
