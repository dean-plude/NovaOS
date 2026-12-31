/*
 * text.c — text in the desktop's own faces (paint.h): the glyphs of
 * font_inter.c, blended onto the surface that raster.c draws on
 */
#include "../../kernel/gdi/raster.h"
#include "../../kernel/lib/string.h"
#include "../../kernel/mm/vmm.h"
#include "paint.h"
#include "font.h"

#define LINE_BASELINE  12     /* baseline within the 16px logical line box */
#define LARGE_BASELINE 23     /* baseline within the 30px heading line box */

static const GdiFace *face(int style) { return &g_gdi_faces[style][g.s - 1]; }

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

static int adv_to_logical(int adv) { return (adv + 64 * g.s - 1) / (64 * g.s); }

int GdiTextW(const char *s)     { return g.ready ? adv_to_logical(text_adv(s, GDI_FONT_REGULAR)) : 0; }
int GdiTextBoldW(const char *s) { return g.ready ? adv_to_logical(text_adv(s, GDI_FONT_BOLD)) : 0; }

/* Draw starting at pen position `pen` (26.6 device px) on logical line y */
static void text_draw_at(int pen, int y, const char *s, GdiColor fg, int style)
{
    if (!g.ready || !s) return;
    const GdiFace *f = face(style);
    UINT32 n    = pixof(fg);
    int    base = (y + (style == GDI_FONT_DISPLAY ? LARGE_BASELINE : LINE_BASELINE)) * g.s;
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
    text_draw_at(x * g.s * 64, y, s, fg, style);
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
        memcpy(buf, s, (size_t)k);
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
    return glyph(face(GDI_FONT_MONO), 'M')->adv * 4 / g.s;
}

void GdiTextCenter(int x, int y, int w, const char *s, GdiColor fg)
{
    if (!g.ready || !s) return;
    /* Centre with sub-pixel precision rather than rounding the width */
    int adv = text_adv(s, GDI_FONT_REGULAR);
    int off = (w * g.s * 64 - adv) / 2;
    if (off < 0) off = 0;
    text_draw_at(x * g.s * 64 + off, y, s, fg, GDI_FONT_REGULAR);
}

/* -----------------------------------------------------------------------
 * Text over pictures
 * ----------------------------------------------------------------------- */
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
static void blur8(UINT8 *p, int w, int h, int r, UINT8 *tmp)
{
    for (int it = 0; it < 3; it++) {
        for (int y = 0; y < h; y++) box_pass8(p + (size_t)y * w, w, 1, r, tmp);
        for (int x = 0; x < w; x++) box_pass8(p + x, h, w, r, tmp);
    }
}

/* @s, regular, as coverage: 8 bits a pixel into @m, @w x @h (cleared by
 * the caller), its pen at @pen (26.6 device px) and its baseline at @base */
static void coverage(const GdiFace *f, const char *s, int pen, int base, UINT8 *m, int w, int h)
{
    for (; *s; s++) {
        const GdiGlyph *gl = glyph(f, (unsigned char)*s);
        int gx = ((pen + 32) >> 6) + gl->bx, gy = base - gl->by;
        const UINT8 *bm = f->bits + gl->off;
        for (int r = 0; r < gl->h; r++)
            for (int col = 0; col < gl->w; col++) {
                int px = gx + col, py = gy + r;
                if (px < 0 || px >= w || py < 0 || py >= h) continue;
                UINT8 v = bm[r * gl->w + col], *to = &m[(size_t)py * w + px];
                if (v > *to) *to = v;
            }
        pen += gl->adv;
    }
}

int UiTextMask(const char *s, int scale, int left, UINT8 *out, int cap_w)
{
    if (scale < 1 || scale > GDI_MAX_SCALE) return 0;
    const GdiFace *f = &g_gdi_faces[GDI_FONT_REGULAR][scale - 1];
    int h = GDI_FONT_H * scale, adv = 0;
    memset(out, 0, (size_t)cap_w * h);
    coverage(f, s, left * scale * 64, LINE_BASELINE * scale, out, cap_w, h);
    for (; *s; s++) adv += glyph(f, (unsigned char)*s)->adv;
    return imin(cap_w, (adv >> 6) + (left + 4) * scale);          /* (the last letter may lean out too) */
}

/* A soft drop shadow under text drawn at pen position @pen (26.6 device
 * px) on line y: the glyph coverage, blurred, in black at @alpha, one
 * logical pixel lower. */
static void text_shadow_at(int pen, int y, const char *s, int alpha)
{
    if (!g.ready || !s || !*s) return;
    int br = g.s;                                 /* blur radius per pass */
    int pad = 3 * br + 2;
    int ox = (pen >> 6) - pad, oy = y * g.s - pad + g.s;   /* shadow offset: 1 logical px down */
    int w = (text_adv(s, GDI_FONT_REGULAR) >> 6) + 2 * pad + 4, h = GDI_FONT_H * g.s + 2 * pad;
    UINT8 *m = kzalloc((size_t)w * h), *tmp = kmalloc((size_t)imax(w, h));
    if (!m || !tmp) { kfree(m); kfree(tmp); return; }
    coverage(face(GDI_FONT_REGULAR), s, pen - (pen >> 6 << 6) + pad * 64, LINE_BASELINE * g.s + pad, m, w, h);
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
    kfree(m);
    kfree(tmp);
}

void GdiTextShadowCenter(int x, int y, int w, const char *s, GdiColor fg, int shadow)
{
    if (!g.ready || !s) return;
    int adv = text_adv(s, GDI_FONT_REGULAR);
    int off = (w * g.s * 64 - adv) / 2;
    if (off < 0) off = 0;
    text_shadow_at(x * g.s * 64 + off, y, s, shadow);
    text_draw_at(x * g.s * 64 + off, y, s, fg, GDI_FONT_REGULAR);
}

void GdiTextShadow(int x, int y, const char *s, GdiColor fg, int shadow)
{
    if (!g.ready || !s) return;
    text_shadow_at(x * g.s * 64, y, s, shadow);
    text_draw_at(x * g.s * 64, y, s, fg, GDI_FONT_REGULAR);
}
