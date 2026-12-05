/*
 * raster.c — desktop rasterization into a caller-owned pixel buffer
 *
 * Public coordinates are logical pixels. Coverage and blending are
 * computed in fixed-point integers at the target's device resolution
 * and applied directly to the target's packed RGB or BGR pixels.
 */

#include "raster.h"
#include "memory.h"
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

#define FX            256     /* fixed-point one: 1/256 device pixel */
#define LINE_BASELINE  12      /* baseline within the 16px logical line box */
#define LARGE_BASELINE 23      /* baseline within the 30px heading line box */

static struct {
    GdiRenderTarget target;
    UINT32 *buf;                  /* target at virtual device (0, 0) */
    int     cx0, cy0, cx1, cy1;   /* clip rectangle, device px, [x0,x1) */
    int     kx0, ky0, kx1, ky1;   /* what this frame redraws (GdiSetBounds) */
    bool    outside;              /* a backdrop wanted pixels outside the bounds */
    UINT32 *cache;                /* saved copy of the back buffer */
    size_t  cache_bytes;
    bool    cache_valid;
    bool    ready;
} g;

void GdiRasterSetTarget(const GdiRenderTarget *target)
{
    if (!target) {
        g.ready = false;
        GdiCacheInvalidate();
        return;
    }
    g.target = *target;
    g.buf = target->base - (INT64)target->y0 * target->stride - target->x0;
    g.kx0 = target->x0;
    g.ky0 = target->y0;
    g.kx1 = target->x1;
    g.ky1 = target->y1;
    GdiCacheInvalidate();
    GdiResetClip();
    g.ready = true;
}

const GdiRenderTarget *GdiRasterGetTarget(void) { return &g.target; }
bool GdiRasterReady(void) { return g.ready; }

GdiRect GdiRasterFrameBounds(void)
{
    return RECT(g.kx0, g.ky0, g.kx1 - g.kx0, g.ky1 - g.ky0);
}

void GdiRasterDiscardCache(void)
{
    GdiFree(g.cache);
    g.cache = NULL;
    g.cache_bytes = 0;
    GdiCacheInvalidate();
}

void GdiRasterCaptureIcon(UINT32 *argb, UINT32 *matte, int size, int scale,
                          void (*paint)(const void *context, int size), const void *context)
{
    int side = size * scale;
    size_t count = (size_t)side * side;
    __typeof__(g) saved = g;
    g = (__typeof__(g)){0};
    GdiRenderTarget target = {
        .base = argb, .stride = side, .x1 = side, .y1 = side, .scale = scale,
        .screen_w = side, .screen_h = side, .bgr = true,
    };
    for (size_t i = 0; i < count; i++) {
        argb[i] = 0;
        matte[i] = 0x00ffffff;
    }
    GdiRasterSetTarget(&target);
    paint(context, size);
    target.base = matte;
    GdiRasterSetTarget(&target);
    paint(context, size);
    GdiRasterDiscardCache();
    g = saved;

    /* White minus black gives the uncovered fraction of a pixel. Recover
     * the unassociated color from the black pass for GdiDrawImageDevice. */
    for (size_t i = 0; i < count; i++) {
        UINT32 dark = argb[i], light = matte[i];
        unsigned dark_sum = (dark >> 16 & 255) + (dark >> 8 & 255) + (dark & 255);
        unsigned light_sum = (light >> 16 & 255) + (light >> 8 & 255) + (light & 255);
        unsigned alpha = 255 - (light_sum > dark_sum ? (light_sum - dark_sum + 1) / 3 : 0);
        UINT32 pixel = alpha << 24;
        if (alpha)
            for (unsigned shift = 0; shift < 24; shift += 8) {
                unsigned channel = ((dark >> shift & 255) * 255 + alpha / 2) / alpha;
                pixel |= MIN(channel, 255u) << shift;
            }
        argb[i] = pixel;
    }
}

static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline int iabs(int a)        { return a < 0 ? -a : a; }

/* Logical GdiColor (0x00BBGGRR) → native framebuffer pixel */
static inline UINT32 pixof(GdiColor c)
{
    UINT32 r = c & 0xFF, gg = (c >> 8) & 0xFF, b = (c >> 16) & 0xFF;
    if (g.target.bgr)
        return (r << 16) | (gg << 8) | b;   /* byte0 = Blue */
    return (b << 16) | (gg << 8) | r;       /* byte0 = Red  */
}

/* Straight-alpha source-over, independently per RGB channel.  Keep the
 * division by 255 exact: a packed-lane approximation can leak a rounding
 * carry between channels, which shows up as a colored fringe on AA edges. */
static inline UINT32 blend(UINT32 d, UINT32 s, UINT32 a)
{
    UINT32 na = 255 - a;
    UINT32 rb = (((s >> 16) & 0xFF) * a + ((d >> 16) & 0xFF) * na + 127) / 255;
    UINT32 gg = (((s >> 8) & 0xFF) * a + ((d >> 8) & 0xFF) * na + 127) / 255;
    UINT32 bb = ((s & 0xFF) * a + (d & 0xFF) * na + 127) / 255;
    return (rb << 16) | (gg << 8) | bb;
}

/* Blend one device pixel into the back buffer; a = coverage 0..255 */
static inline void plot(int x, int y, UINT32 n, int a)
{
    if (a <= 0 || x < g.cx0 || x >= g.cx1 || y < g.cy0 || y >= g.cy1)
        return;
    UINT32 *p = &g.buf[(INT64)y * g.target.stride + x];
    *p = (a >= 255) ? n : blend(*p, n, (UINT32)a);
}

/* Horizontal device span [x0, x1) at uniform coverage a */
static void span(int y, int x0, int x1, UINT32 n, int a)
{
    if (a <= 0 || y < g.cy0 || y >= g.cy1) return;
    x0 = imax(x0, g.cx0);
    x1 = imin(x1, g.cx1);
    UINT32 *p = &g.buf[(INT64)y * g.target.stride];
#if defined(__SSE2__)
    /* The Ring 3 compositor has SIMD state. The kernel builds this file
     * with SSE disabled and uses the scalar loops below. */
    if (x1 - x0 >= 4) {
        __m128i color = _mm_set1_epi32((int)n);
        if (a >= 255) {
            for (; x1 - x0 >= 4; x0 += 4) _mm_storeu_si128((__m128i *)(p + x0), color);
        } else {
            const __m128i zero = _mm_setzero_si128(), one = _mm_set1_epi16(1);
            const __m128i inverse = _mm_set1_epi16((short)(255 - a));
            const __m128i source = _mm_add_epi16(_mm_set1_epi16(128),
                _mm_mullo_epi16(_mm_unpacklo_epi8(color, zero), _mm_set1_epi16((short)a)));
            const __m128i rgb = _mm_set1_epi32(0x00ffffff);
            for (; x1 - x0 >= 4; x0 += 4) {
                __m128i d = _mm_loadu_si128((const __m128i *)(p + x0));
                __m128i lo = _mm_add_epi16(source, _mm_mullo_epi16(_mm_unpacklo_epi8(d, zero), inverse));
                __m128i hi = _mm_add_epi16(source, _mm_mullo_epi16(_mm_unpackhi_epi8(d, zero), inverse));
                /* The numerator includes 127 for rounding and one for the
                 * exact division by 255. No intermediate exceeds 16 bits. */
                lo = _mm_srli_epi16(_mm_add_epi16(lo, _mm_srli_epi16(lo, 8)), 8);
                hi = _mm_srli_epi16(_mm_add_epi16(hi, _mm_srli_epi16(hi, 8)), 8);
                _mm_storeu_si128((__m128i *)(p + x0), _mm_and_si128(_mm_packus_epi16(lo, hi), rgb));
            }
        }
    }
#endif
    if (a >= 255) for (int x = x0; x < x1; x++) p[x] = n;
    else          for (int x = x0; x < x1; x++) p[x] = blend(p[x], n, (UINT32)a);
}

/* Signed distance → coverage 0..255 (pixel-centre sampling, 1px ramp) */
static inline int cov_of(int sd)
{
    int c = FX / 2 - sd;
    if (c <= 0) return 0;
    if (c >= FX) return 255;
    return (c * 255) / FX;
}

static UINT32 isqrt64(UINT64 v)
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

/* -----------------------------------------------------------------------
 * Clipping and the frame cache
 * ----------------------------------------------------------------------- */
void GdiSetClip(GdiRect r)
{
    int s = g.target.scale;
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
    g.kx0 = g.target.x0; g.ky0 = g.target.y0; g.kx1 = g.target.x1; g.ky1 = g.target.y1;
    if (r && !g.target.direct) {
        int s = g.target.scale;
        g.kx0 = imax(r->x * s, g.target.x0);               g.ky0 = imax(r->y * s, g.target.y0);
        g.kx1 = imin((r->x + r->w) * s, g.target.x1);      g.ky1 = imin((r->y + r->h) * s, g.target.y1);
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
    int s = g.target.scale, x0 = g.cx0 / s, y0 = g.cy0 / s;
    int x1 = (g.cx1 + s - 1) / s, y1 = (g.cy1 + s - 1) / s;
    if (g.cx0 < 0) x0 = -((-g.cx0 + s - 1) / s);
    if (g.cy0 < 0) y0 = -((-g.cy0 + s - 1) / s);
    return RECT(x0, y0, x1 - x0, y1 - y0);
}

/* @r (logical) meets the clip */
bool GdiInClip(GdiRect r)
{
    int s = g.target.scale;
    return r.w > 0 && r.h > 0 && r.x * s < g.cx1 && (r.x + r.w) * s > g.cx0 &&
           r.y * s < g.cy1 && (r.y + r.h) * s > g.cy0;
}

static bool full_frame(void)
{
    return g.kx0 == g.target.x0 && g.ky0 == g.target.y0 &&
           g.kx1 == g.target.x1 && g.ky1 == g.target.y1;
}

bool GdiCacheSave(void)
{
    if (!g.ready || g.target.direct || !g.target.base || !full_frame()) return false;
    INT64 width = (INT64)g.target.x1 - g.target.x0;
    INT64 height = (INT64)g.target.y1 - g.target.y0;
    if (width <= 0 || width != g.target.stride || height <= 0 ||
        (UINT64)height > SIZE_MAX / sizeof(UINT32) / (UINT64)width)
        return false;
    size_t bytes = (size_t)width * (size_t)height * sizeof(UINT32);
    if (g.cache_bytes != bytes) GdiRasterDiscardCache();
    if (!g.cache) {
        g.cache = GdiAlloc(bytes);
        if (!g.cache) return false;
        g.cache_bytes = bytes;
    }
    __builtin_memcpy(g.cache, g.target.base, bytes);
    g.cache_valid = true;
    return true;
}

bool GdiCacheRestore(void)
{
    if (!g.cache_valid) return false;
    if (full_frame()) {
        __builtin_memcpy(g.target.base, g.cache, g.cache_bytes);
        return true;
    }
    for (int y = g.ky0; y < g.ky1; y++) {             /* only what the frame redraws */
        size_t off = (size_t)(y - g.target.y0) * g.target.stride + (size_t)(g.kx0 - g.target.x0);
        __builtin_memcpy(g.target.base + off, g.cache + off, (size_t)(g.kx1 - g.kx0) * sizeof(UINT32));
    }
    return true;
}

void GdiCacheInvalidate(void) { g.cache_valid = false; }

int GdiScale(void) { return g.ready ? g.target.scale : 1; }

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
    y0 = imax(y0, g.target.y0);
    y1 = imin(y1, g.target.y1);
    for (int y = y0; y < y1; y++) span(y, x0, x1, n, a);
}

void GdiFillRect(GdiRect r, GdiColor c)
{
    if (!g.ready) return;
    int s = g.target.scale;
    dev_fill(r.x * s, r.y * s, (r.x + r.w) * s, (r.y + r.h) * s, pixof(c), 255);
}

void GdiAlphaFill(GdiRect r, GdiColor c, int alpha)
{
    if (!g.ready || alpha <= 0) return;
    int s = g.target.scale;
    dev_fill(r.x * s, r.y * s, (r.x + r.w) * s, (r.y + r.h) * s, pixof(c),
             imin(alpha, 255));
}

void GdiGradientV(GdiRect r, GdiColor top, GdiColor bottom)
{
    if (!g.ready || r.h <= 0) return;
    int s = g.target.scale, y0 = r.y * s, h = r.h * s;
    int ya = imax(y0, g.target.y0), yb = imin(y0 + h, g.target.y1);
    for (int y = ya; y < yb; y++) {
        int t = ((y - y0) * 255) / (h > 1 ? h - 1 : 1);
        span(y, r.x * s, (r.x + r.w) * s, pixof(GdiLerp(top, bottom, t)), 255);
    }
}

void GdiGradientH(GdiRect r, GdiColor left, GdiColor right)
{
    if (!g.ready || r.w <= 0) return;
    int s = g.target.scale, x0 = r.x * s, w = r.w * s;
    int xa = imax(x0, g.cx0), xb = imin(x0 + w, g.cx1);
    int ya = imax(r.y * s, g.cy0), yb = imin((r.y + r.h) * s, g.cy1);
    for (int x = xa; x < xb; x++) {
        int t = ((x - x0) * 255) / (w > 1 ? w - 1 : 1);
        UINT32 n = pixof(GdiLerp(left, right, t));
        for (int y = ya; y < yb; y++) g.buf[(INT64)y * g.target.stride + x] = n;
    }
}

void GdiHLine(int y, int x0, int x1, GdiColor c)
{
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    GdiFillRect(RECT(x0, y, x1 - x0 + 1, 1), c);
}

void GdiVLine(int x, int y0, int y1, GdiColor c)
{
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    GdiFillRect(RECT(x, y0, 1, y1 - y0 + 1), c);
}

/* What the screen shows (the back buffer: every window composed, the
 * pointer not) in logical pixels from (@x, @y) on the primary monitor,
 * @w * @h of them as 0x00RRGGBB into @out (@w per row); pixels off the
 * screen are black.  Programs' screen captures (BitBlt from GetDC(NULL)) */
void GdiReadScreen(int x, int y, int w, int h, UINT32 *out)
{
    for (int j = 0; j < h; j++) {
        UINT32 *o = out + (size_t)j * w;
        int dy = (y + j) * g.target.scale;
        for (int i = 0; i < w; i++) {
            int dx = (x + i) * g.target.scale;
            if (!g.ready || !g.buf || dx < g.target.x0 || dy < g.target.y0 ||
                dx >= g.target.x1 || dy >= g.target.y1 ||
                dx >= g.target.screen_w || dy >= g.target.screen_h) {
                o[i] = 0;
                continue;
            }
            UINT32 v = g.buf[(size_t)dy * g.target.stride + dx] & 0xFFFFFF;
            o[i] = g.target.bgr ? v : ((v & 0xFF) << 16) | (v & 0xFF00) | (v >> 16);
        }
    }
}

void GdiPutPixel(int x, int y, GdiColor c)
{
    GdiFillRect(RECT(x, y, 1, 1), c);
}

/* Blit a source image of logical pixels (GdiColor / COLORREF format, one
 * UINT32 per logical pixel, @src_stride pixels per row) into the logical
 * rect @dst, scaling each logical pixel to the display scale and clipping.
 * Used to composite a user program's window bitmap. */
void GdiBlitBGRA(GdiRect dst, const UINT32 *src, int src_stride)
{
    GdiBlitBGRAScaled(dst, src, src_stride, 1);
}

void GdiBlitBGRAScaled(GdiRect dst, const UINT32 *src, int src_stride, int k)
{
    if (!g.ready || !src || k < 1) return;
    if (k == g.target.scale) {
        int ox = dst.x * k, oy = dst.y * k;
        int x0 = imax(ox, g.cx0), x1 = imin(ox + dst.w * k, g.cx1);
        int y0 = imax(oy, g.cy0), y1 = imin(oy + dst.h * k, g.cy1);
        if (x1 <= x0 || y1 <= y0) return;
        for (int y = y0; y < y1; y++) {
            const UINT32 *row = src + (size_t)(y - oy) * src_stride + (x0 - ox);
            UINT32 *out = g.buf + (INT64)y * g.target.stride + x0;
            int x = 0, width = x1 - x0;
#if defined(__SSE2__)
            const __m128i rgb = _mm_set1_epi32(0x00ffffff);
            const __m128i low = _mm_set1_epi32(0xff), mid = _mm_set1_epi32(0xff00);
            for (; width - x >= 4; x += 4) {
                __m128i pixels = _mm_loadu_si128((const __m128i *)(row + x));
                if (g.target.bgr) {
                    __m128i r = _mm_slli_epi32(_mm_and_si128(pixels, low), 16);
                    __m128i b = _mm_and_si128(_mm_srli_epi32(pixels, 16), low);
                    pixels = _mm_or_si128(_mm_and_si128(pixels, mid), _mm_or_si128(r, b));
                } else {
                    pixels = _mm_and_si128(pixels, rgb);
                }
                _mm_storeu_si128((__m128i *)(out + x), pixels);
            }
#endif
            if (g.target.bgr) {
                for (; x < width; x++)
                    out[x] = ((row[x] & 0xFF) << 16) | (row[x] & 0xFF00) | ((row[x] >> 16) & 0xFF);
            } else {
                for (; x < width; x++) out[x] = row[x] & 0xFFFFFF;
            }
        }
        return;
    }
    if (k > 1) {                                /* device px (x, y) shows source px (x, y) * k / s */
        int sc = g.target.scale, ox = dst.x * sc, oy = dst.y * sc;
        int x0 = imax(ox, g.cx0), y0 = imax(oy, g.cy0);
        int x1 = imin(ox + dst.w * sc, g.cx1), y1 = imin(oy + dst.h * sc, g.cy1);
        for (int y = y0; y < y1; y++) {
            const UINT32 *row = src + (size_t)((y - oy) * k / sc) * src_stride;
            UINT32 *out = g.buf + (INT64)y * g.target.stride;
            for (int x = x0; x < x1; x++) out[x] = pixof(row[(x - ox) * k / sc]);
        }
        return;
    }
    int sc = g.target.scale;
    int x0 = imax(dst.x * sc, g.cx0), y0 = imax(dst.y * sc, g.cy0);
    int x1 = imin((dst.x + dst.w) * sc, g.cx1), y1 = imin((dst.y + dst.h) * sc, g.cy1);
    for (int y = y0; y < y1; y++) {
        int sy = (y / sc) - dst.y;
        if (sy < 0 || sy >= dst.h) continue;
        const UINT32 *row = src + (size_t)sy * src_stride;
        UINT32 *out = g.buf + (INT64)y * g.target.stride;
        for (int x = x0; x < x1; x++) {
            int sx = (x / sc) - dst.x;
            if (sx < 0 || sx >= dst.w) continue;
            out[x] = pixof(row[sx]);
        }
    }
}

void GdiBlitBGRAScaledKeyed(GdiRect dst, const UINT32 *src, int src_stride, int k,
                            GdiColor transparent_key)
{
    if (!g.ready || !src || k < 1 || dst.w <= 0 || dst.h <= 0) return;
    int scale = g.target.scale, ox = dst.x * scale, oy = dst.y * scale;
    int x0 = imax(ox, g.cx0), x1 = imin(ox + dst.w * scale, g.cx1);
    int y0 = imax(oy, g.cy0), y1 = imin(oy + dst.h * scale, g.cy1);
    UINT32 key = transparent_key & 0x00FFFFFF;
    for (int y = y0; y < y1; ++y) {
        int sy = (y - oy) * k / scale;
        const UINT32 *row = src + (size_t)sy * src_stride;
        UINT32 *out = g.buf + (INT64)y * g.target.stride;
        for (int x = x0; x < x1; ++x) {
            int sx = (x - ox) * k / scale;
            UINT32 color = row[sx];
            UINT32 alpha = color >> 24;
            /* Legacy GDI surfaces store opaque RGB pixels with a zero high
             * byte. Only the exact color key is transparent; fractional
             * nonzero alpha is reserved for antialiased glyph coverage. */
            if ((color & 0x00FFFFFF) == key) continue;
            if (alpha > 0 && alpha < 255) {
                /* Fractional pixels use straight 0xAARRGGBB from gdi32;
                 * convert to the target's native channel order before
                 * blending. Legacy opaque pixels remain COLORREF-ordered. */
                UINT32 rgb = color & 0x00FFFFFF;
                GdiColor logical = ((rgb & 0xFF) << 16) | (rgb & 0x00FF00) | ((rgb >> 16) & 0xFF);
                out[x] = blend(out[x], pixof(logical), alpha);
            } else {
                out[x] = pixof(color);
            }
        }
    }
}

/* Blend one straight-alpha 0xAARRGGBB value at device (x, y) (in the clip) */
static inline void put_argb(int x, int y, UINT32 a, UINT32 r, UINT32 gg, UINT32 b)
{
    if (!a) return;
    UINT32 *p = &g.buf[(INT64)y * g.target.stride + x];
    UINT32 n = pixof(r | gg << 8 | b << 16);
    *p = a >= 255 ? n : blend(*p, n, a);
}

static inline __attribute__((always_inline)) UINT32 sample_argb(const UINT32 *px, int sw, int sh, int dw, int dh, int ox, int oy)
{
    bool box = sw >= dw && sh >= dh;              /* shrinking: average; else bilinear */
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
        if (!wsum || !sa) return 0;
        return (UINT32)(sa / wsum) << 24 | (UINT32)(sr / sa) << 16 |
               (UINT32)(sg / sa) << 8 | (UINT32)(sb / sa);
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
        if (!sa) return 0;
        return (UINT32)(sa >> 16) << 24 | (UINT32)(sr / sa) << 16 |
               (UINT32)(sg / sa) << 8 | (UINT32)(sb / sa);
    }
}

void GdiResampleImage(UINT32 *dst, int stride, int dw, int dh, const UINT32 *src, int sw, int sh)
{
    for (int y = 0; y < dh; y++)
        for (int x = 0; x < dw; x++)
            dst[(size_t)y * stride + x] = sample_argb(src, sw, sh, dw, dh, x, y);
}

void GdiDrawImage(GdiRect dst, const UINT32 *px, int sw, int sh)
{
    if (!g.ready || !px || sw <= 0 || sh <= 0 || dst.w <= 0 || dst.h <= 0) return;
    int s = g.target.scale, ox0 = dst.x * s, oy0 = dst.y * s, dw = dst.w * s, dh = dst.h * s;
    int x0 = imax(ox0, g.cx0), x1 = imin(ox0 + dw, g.cx1);
    int y0 = imax(oy0, g.cy0), y1 = imin(oy0 + dh, g.cy1);
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            UINT32 v = sample_argb(px, sw, sh, dw, dh, x - ox0, y - oy0);
            put_argb(x, y, v >> 24, v >> 16 & 0xFF, v >> 8 & 0xFF, v & 0xFF);
        }
}

void GdiDrawImageDevice(int lx, int ly, const UINT32 *px, int w, int h)
{
    if (!g.ready || !px) return;
    int ox = lx * g.target.scale, oy = ly * g.target.scale;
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
    int ox = lx * g.target.scale, oy = ly * g.target.scale;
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

/* -----------------------------------------------------------------------
 * Rounded rectangles
 * ----------------------------------------------------------------------- */
typedef struct { int x0, y0, x1, y1, r; } RBox;   /* device px, [x0,x1) */

static RBox rbox_of(GdiRect r, int rad)
{
    int s = g.target.scale;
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
    int    ya   = imax(b->y0, g.target.y0), yb = imin(b->y1, g.target.y1);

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
    int    t     = g.target.scale;
    RBox   in    = { b->x0 + t, b->y0 + t, b->x1 - t, b->y1 - t, imax(b->r - t, 0) };
    bool   hasin = in.x1 > in.x0 && in.y1 > in.y0;
    UINT32 n     = pixof(c);
    int    band  = b->r + t;
    int    ya    = imax(b->y0, g.target.y0), yb = imin(b->y1, g.target.y1);

    for (int y = ya; y < yb; y++) {
        if (y >= b->y0 + band && y < b->y1 - band) {       /* straight sides */
            span(y, b->x0, b->x0 + t, n, 255);
            span(y, b->x1 - t, b->x1, n, 255);
            continue;
        }
        for (int x = imax(b->x0, g.target.x0); x < imin(b->x1, g.target.x1); x++) {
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
    int w = g.target.scale * FX;                             /* one logical pixel wide */
    /* Pixels further than the radius and the stroke inside every edge
     * are all "well inside" (below): their rows skip from ix0 to ix1 */
    int m = b.r + g.target.scale + 2;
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
    int    bl  = blur * g.target.scale * FX;           /* fade distance, fixed point */
    int    m   = blur * g.target.scale;
    UINT32 blk = pixof(GDI_BLACK);
    int ya = imax(b.y0 - m, g.cy0), yb = imin(b.y1 + m, g.cy1);   /* (only what the clip lets through) */
    int xa = imax(b.x0 - m, g.cx0), xb = imin(b.x1 + m, g.cx1);
    /* The part of @cover certain to be covered (its rounded corners cut
     * off), in device pixels: nothing there needs a shadow */
    int s = g.target.scale;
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
    int s = g.target.scale;
    /* Centre of logical pixel (cx, cy); diameter 2*rad+1 logical px */
    int ccx = (2 * cx + 1) * s * FX / 2, ccy = (2 * cy + 1) * s * FX / 2;
    int R   = (2 * rad + 1) * s * FX / 2;
    int ext = (R / FX) + 2;
    UINT32 n = pixof(c);
    int x0 = ccx / FX - ext, x1 = ccx / FX + ext;
    int y0 = ccy / FX - ext, y1 = ccy / FX + ext;
    for (int y = imax(y0, g.target.y0); y <= imin(y1, g.target.y1 - 1); y++) {
        for (int x = imax(x0, g.target.x0); x <= imin(x1, g.target.x1 - 1); x++) {
            INT64 dx = (INT64)x * FX + FX / 2 - ccx;
            INT64 dy = (INT64)y * FX + FX / 2 - ccy;
            int d = (int)isqrt64((UINT64)(dx * dx + dy * dy));
            plot(x, y, n, cov_of(d - R));
        }
    }
}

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

#define POLY_MAX 16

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
    return poly_to_dev_s(src, n, g.target.scale, ox, oy, dst, bx0, by0, bx1, by1);
}

void GdiFillPolygon(const GdiPoint *pts, int n, GdiColor c)
{
    if (!g.ready || n < 3) return;
    GdiPoint d[POLY_MAX];
    int x0, y0, x1, y1;
    n = poly_to_dev(pts, n, 0, 0, d, &x0, &y0, &x1, &y1);
    UINT32 col = pixof(c);
    for (int y = imax(y0 - 1, g.target.y0); y <= imin(y1 + 1, g.target.y1 - 1); y++)
        for (int x = imax(x0 - 1, g.target.x0); x <= imin(x1 + 1, g.target.x1 - 1); x++)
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

void GdiFillUnderCurve(GdiRect r, GdiCurveFn fn, void *ctx, GdiColor c)
{
    if (!g.ready || !fn || r.w <= 0 || r.h <= 0) return;
    int s = g.target.scale;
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
        UINT32 *p = &g.buf[(INT64)(yi + 1) * g.target.stride + x];
        for (int y = yi + 1; y < bot; y++, p += g.target.stride) *p = n;
    }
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

static void box_pass8(UINT8 *p, int n, int step, int r, UINT8 *tmp)
{
    if (n <= 1 || r <= 0) return;
    UINT32 sum = 0, d = (UINT32)(2 * r + 1);
    for (int i = 0; i < n; i++) tmp[i] = p[(size_t)i * step];
    for (int k = -r; k <= r; k++) sum += tmp[imin(imax(k, 0), n - 1)];
    for (int i = 0; i < n; i++) {
        p[(size_t)i * step] = (UINT8)(sum / d);
        sum += tmp[imin(i + r + 1, n - 1)];
        sum -= tmp[imax(i - r, 0)];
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

static void blur8(UINT8 *p, int w, int h, int r, UINT8 *tmp)
{
    for (int it = 0; it < 3; it++) {
        for (int y = 0; y < h; y++) box_pass8(p + (size_t)y * w, w, 1, r, tmp);
        for (int x = 0; x < w; x++) box_pass8(p + x, h, w, r, tmp);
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
                const UINT32 *row = g.buf + (INT64)y * g.target.stride;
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
    UINT32 *small = GdiAlloc((size_t)sw * sh * 4 + (size_t)imax(sw, sh) * 4);
    if (!small) return NULL;
    UINT64 sum = shrink(x0, y0, w, h, small, sw, sh);
    int slot = 0;
    for (int i = 0; i < BD_CACHE; i++) {
        if (g_bd[i].img && g_bd[i].x0 == x0 && g_bd[i].y0 == y0 && g_bd[i].w == w && g_bd[i].h == h && g_bd[i].br == br) {
            g_bd[i].age = ++g_bd_clock;
            if (g_bd[i].sum == sum) { GdiFree(small); return g_bd[i].img; }   /* unchanged: reuse */
            slot = i;
            goto refill;
        }
        if (g_bd[i].age < g_bd[slot].age) slot = i;
    }
    GdiFree(g_bd[slot].img);
    g_bd[slot].img = GdiAlloc((size_t)w * h * 4);
    if (!g_bd[slot].img) { GdiFree(small); return NULL; }
    g_bd[slot].x0 = x0; g_bd[slot].y0 = y0; g_bd[slot].w = w; g_bd[slot].h = h; g_bd[slot].br = br;
    g_bd[slot].age = ++g_bd_clock;
refill:
    blur32(small, sw, sh, imax(1, (br + BD_DOWN / 2) / BD_DOWN), small + (size_t)sw * sh);
    grow(small, sw, sh, g_bd[slot].img, w, h);
    GdiFree(small);
    g_bd[slot].sum = sum;
    return g_bd[slot].img;
}

void GdiBackdrop(GdiRect r, int rad, int blur, GdiColor tint, int tint_alpha)
{
    if (!g.ready || r.w <= 0 || r.h <= 0) return;
    RBox b = rbox_of(r, rad);
    int br = imax(1, blur * g.target.scale / 3);             /* box radius per pass, device px */
    /* the region read (a margin so edges blur against what is outside) */
    int x0 = imax(b.x0 - 3 * br, g.target.x0), y0 = imax(b.y0 - 3 * br, g.target.y0);
    int x1 = imin(b.x1 + 3 * br, g.target.x1), y1 = imin(b.y1 + 3 * br, g.target.y1);
    int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return;
    if (b.x1 <= g.cx0 || b.x0 >= g.cx1 || b.y1 <= g.cy0 || b.y0 >= g.cy1) return;   /* (nothing to draw) */
    if (x0 < g.kx0 || y0 < g.ky0 || x1 > g.kx1 || y1 > g.ky1) g.outside = true;     /* (GdiBoundsSpoiled) */
    UINT32 *img = blurred(x0, y0, w, h, br), *tmp = img;
    UINT32 tn = pixof(tint);
    int cx0 = imax(b.x0, g.cx0), cx1 = imin(b.x1, g.cx1);
    int cy0 = imax(b.y0, g.cy0), cy1 = imin(b.y1, g.cy1);
    for (int y = cy0; y < cy1; y++) {
        UINT32 *row = g.buf + (INT64)y * g.target.stride;
        for (int x = cx0; x < cx1; x++) {
            int c = cov_of(rbox_sd(&b, x, y));
            if (!c) continue;
            UINT32 v = (img && tmp) ? img[(size_t)(y - y0) * w + (x - x0)] : row[x];
            v = blend(v, tn, (UINT32)tint_alpha);
            row[x] = c >= 255 ? v : blend(row[x], v, (UINT32)c);
        }
    }
}

/* -----------------------------------------------------------------------
 * Text
 * ----------------------------------------------------------------------- */
static const GdiFace *face(int style) { return &g_gdi_faces[style][g.target.scale - 1]; }

static const GdiGlyph *glyph(const GdiFace *f, unsigned char c)
{
    if (c < f->first || c >= f->first + f->count) c = '?';
    return &f->glyphs[c - f->first];
}

/* Advance width of a string in 26.6 device pixels */
static int text_adv(const char *s, int style)
{
    if (!s) return 0;
    const GdiFace *f = face(style);
    int w = 0;
    for (; *s; s++) w += glyph(f, (unsigned char)*s)->adv;
    return w;
}

static int adv_to_logical(int adv) { return (adv + 64 * g.target.scale - 1) / (64 * g.target.scale); }

int GdiTextW(const char *s)     { return g.ready ? adv_to_logical(text_adv(s, GDI_FONT_REGULAR)) : 0; }
int GdiTextBoldW(const char *s) { return g.ready ? adv_to_logical(text_adv(s, GDI_FONT_BOLD)) : 0; }

/* Draw starting at pen position `pen` (26.6 device px) on logical line y */
static void text_draw_at(int pen, int y, const char *s, GdiColor fg, int style)
{
    if (!g.ready || !s) return;
    const GdiFace *f = face(style);
    UINT32 n    = pixof(fg);
    int    base = (y + (style == GDI_FONT_DISPLAY ? LARGE_BASELINE : LINE_BASELINE)) * g.target.scale;
    for (; *s; s++) {
        const GdiGlyph *gl = glyph(f, (unsigned char)*s);
        int gx = ((pen + 32) >> 6) + gl->bx;
        int gy = base - gl->by;
        const UINT8 *bm = f->bits + gl->off;
        for (int r = 0; r < gl->h; r++)
            for (int col = 0; col < gl->w; col++)
                plot(gx + col, gy + r, n, bm[r * gl->w + col]);
        pen += gl->adv;
    }
}

static void text_draw(int x, int y, const char *s, GdiColor fg, int style)
{
    text_draw_at(x * g.target.scale * 64, y, s, fg, style);
}

void GdiTextT(int x, int y, const char *s, GdiColor fg)
{
    text_draw(x, y, s, fg, GDI_FONT_REGULAR);
}

void GdiTextBold(int x, int y, const char *s, GdiColor fg)
{
    text_draw(x, y, s, fg, GDI_FONT_BOLD);
}

void GdiText(int x, int y, const char *s, GdiColor fg, GdiColor bg)
{
    GdiFillRect(RECT(x, y, GdiTextW(s), GDI_FONT_H), bg);
    text_draw(x, y, s, fg, GDI_FONT_REGULAR);
}

void GdiTextLarge(int x, int y, const char *s, GdiColor fg)
{
    text_draw(x, y, s, fg, GDI_FONT_DISPLAY);
}

int GdiTextLargeW(const char *s)
{
    return g.ready ? adv_to_logical(text_adv(s, GDI_FONT_DISPLAY)) : 0;
}

void GdiTextMono(int x, int y, const char *s, GdiColor fg)
{
    text_draw(x, y, s, fg, GDI_FONT_MONO);
}

void GdiTextMonoN(int x, int y, const char *s, int n, GdiColor fg)
{
    if (!g.ready || !s || n <= 0) return;
    char buf[256];
    while (n > 0) {                       /* draw in chunks, keeping the grid */
        int k = imin(n, (int)sizeof(buf) - 1);
        __builtin_memcpy(buf, s, (size_t)k);
        buf[k] = '\0';
        text_draw(x, y, buf, fg, GDI_FONT_MONO);
        x += (k * GdiMonoCellW256()) / 256;
        s += k; n -= k;
    }
}

int GdiMonoCellW256(void)
{
    if (!g.ready) return 8 * 256;
    /* 26.6 device → 1/256 logical: × 4 / scale */
    return glyph(face(GDI_FONT_MONO), 'M')->adv * 4 / g.target.scale;
}

void GdiTextCenter(int x, int y, int w, const char *s, GdiColor fg)
{
    if (!g.ready || !s) return;
    /* Centre with sub-pixel precision rather than rounding the width */
    int adv = text_adv(s, GDI_FONT_REGULAR);
    int off = (w * g.target.scale * 64 - adv) / 2;
    if (off < 0) off = 0;
    text_draw_at(x * g.target.scale * 64 + off, y, s, fg, GDI_FONT_REGULAR);
}

/* A soft drop shadow under text drawn at pen position @pen (26.6 device
 * px) on line y: the glyph coverage, blurred, in black at @alpha, one
 * logical pixel lower. */
static void text_shadow_at(int pen, int y, const char *s, int alpha)
{
    if (!g.ready || !s || !*s) return;
    const GdiFace *f = face(GDI_FONT_REGULAR);
    int br = g.target.scale;                                 /* blur radius per pass */
    int pad = 3 * br + 2;
    int ox = (pen >> 6) - pad, oy = y * g.target.scale - pad + g.target.scale;   /* shadow offset: 1 logical px down */
    int w = (text_adv(s, GDI_FONT_REGULAR) >> 6) + 2 * pad + 4, h = GDI_FONT_H * g.target.scale + 2 * pad;
    UINT8 *m = GdiAllocZero((size_t)w * h), *tmp = GdiAlloc((size_t)imax(w, h));
    if (!m || !tmp) { GdiFree(m); GdiFree(tmp); return; }
    int base = LINE_BASELINE * g.target.scale + pad, pen0 = pen;
    for (const char *c = s; *c; c++) {
        const GdiGlyph *gl = glyph(f, (unsigned char)*c);
        int gx = ((pen + 32) >> 6) + gl->bx - (pen0 >> 6) + pad, gy = base - gl->by;
        const UINT8 *bm = f->bits + gl->off;
        for (int r = 0; r < gl->h; r++)
            for (int col = 0; col < gl->w; col++) {
                int px = gx + col, py = gy + r;
                if (px >= 0 && px < w && py >= 0 && py < h) {
                    UINT8 v = bm[r * gl->w + col];
                    if (v > m[(size_t)py * w + px]) m[(size_t)py * w + px] = v;
                }
            }
        pen += gl->adv;
    }
    blur8(m, w, h, br, tmp);
    UINT32 black = pixof(GDI_BLACK);
    for (int yy = 0; yy < h; yy++)
        for (int xx = 0; xx < w; xx++) {
            int a = m[(size_t)yy * w + xx] * alpha / 255;
            if (a) {
                /* the blur spreads coverage thin: strengthen it a little */
                a = imin(255, a * 2);
                plot(ox + xx, oy + yy, black, a);
            }
        }
    GdiFree(m);
    GdiFree(tmp);
}

void GdiTextShadowCenter(int x, int y, int w, const char *s, GdiColor fg, int shadow)
{
    if (!g.ready || !s) return;
    int adv = text_adv(s, GDI_FONT_REGULAR);
    int off = (w * g.target.scale * 64 - adv) / 2;
    if (off < 0) off = 0;
    text_shadow_at(x * g.target.scale * 64 + off, y, s, shadow);
    text_draw_at(x * g.target.scale * 64 + off, y, s, fg, GDI_FONT_REGULAR);
}

void GdiTextShadow(int x, int y, const char *s, GdiColor fg, int shadow)
{
    if (!g.ready || !s) return;
    text_shadow_at(x * g.target.scale * 64, y, s, shadow);
    text_draw_at(x * g.target.scale * 64, y, s, fg, GDI_FONT_REGULAR);
}

/* Blends @w x @h pixels (0xAARRGGBB), each @s screen px a side, with the
 * hot spot (hx, hy) of the image at screen px (dx, dy) of @t, saving what
 * is under */
void GdiRasterCursorBlit(const GdiCursorTarget *t, int dx, int dy,
                         const UINT32 *px, int w, int h, int hx, int hy, int s,
                         GdiCursorSave *saved)
{
    int x0 = dx - hx * s, y0 = dy - hy * s;
    int x1 = imin(x0 + w * s, t->w), y1 = imin(y0 + h * s, t->h);
    int cx0 = imax(x0, 0), cy0 = imax(y0, 0);
    saved->rect.x = cx0; saved->rect.y = cy0;
    saved->rect.w = imax(imin(x1 - cx0, GDI_CURSOR_BUFFER_SIDE), 0);
    saved->rect.h = imax(imin(y1 - cy0, GDI_CURSOR_BUFFER_SIDE), 0);
    for (int j = 0; j < saved->rect.h; j++) {
        int y = cy0 + j;
        UINT32 *row = t->pixels + (size_t)y * t->stride;
        const UINT32 *src = px + (size_t)((y - y0) / s) * w;
        for (int i = 0; i < saved->rect.w; i++) {
            int x = cx0 + i;
            UINT32 d = row[x];
            saved->pixels[j * GDI_CURSOR_BUFFER_SIDE + i] = d;
            UINT32 p = src[(x - x0) / s], a = p >> 24;
            if (!a) continue;
            GdiColor col = (GdiColor)(((p >> 16) & 0xFF) | (p & 0xFF00) | ((p & 0xFF) << 16));
            row[x] = a == 255 ? pixof(col) : blend(d, pixof(col), a);
        }
    }
}

void GdiRasterCursorRestore(UINT32 *pixels, int stride, const GdiCursorSave *saved)
{
    GdiRect r = saved->rect;
    for (int j = 0; j < r.h; j++) {
        UINT32 *row = pixels + (size_t)(r.y + j) * stride + r.x;
        for (int i = 0; i < r.w; i++)
            row[i] = saved->pixels[j * GDI_CURSOR_BUFFER_SIDE + i];
    }
}
