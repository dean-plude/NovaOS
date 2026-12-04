/* Shared vector geometry for native icons and the ordinary shell. */
#pragma once

#ifndef NOVA_GLYPH_WIN32
#include "../kernel/gdi/gdi.h"
#endif

/* Point at (x + s*px/100, y + s*py/100) in 1/16 logical px */
static inline GdiPoint pt(int x, int y, int s, int px, int py)
{
    return (GdiPoint){ x * 16 + s * 16 * px / 100, y * 16 + s * 16 * py / 100 };
}

/* -----------------------------------------------------------------------
 * The NovaOS icon style: one design language everywhere
 *
 *   - apps are rounded-square tiles (corner radius 22% of the size) with a
 *     top-to-bottom gradient and a white line glyph;
 *   - folders, documents and "This PC" are flat, two-tone shapes with the
 *     same proportional corner radius;
 *   - UI glyphs (sidebar, tray, toolbars) are single-colour line drawings.
 * Every line is 8% of the icon size thick (at least 1.4 px), with round
 * caps and joins, so icons of any size have the same visual weight.
 * Shapes are given in percent of the icon size.
 * ----------------------------------------------------------------------- */
typedef struct { signed char x, y; } P;

static inline int stroke_w(int s)                       /* 1/16 logical px */
{
    int w = s * 16 * 8 / 100;
    return w < 22 ? 22 : w;
}

static inline void poly(const P *p, int n, bool closed, int x, int y, int s, GdiColor c)
{
    int w = stroke_w(s);
    for (int i = 0; i + 1 < n; i++)
        GdiLine(pt(x, y, s, p[i].x, p[i].y), pt(x, y, s, p[i + 1].x, p[i + 1].y), w, c);
    if (closed && n > 2)
        GdiLine(pt(x, y, s, p[n - 1].x, p[n - 1].y), pt(x, y, s, p[0].x, p[0].y), w, c);
}

/* A circle (or ellipse: rx != ry) as a closed 24-sided outline */
static inline void ring(int x, int y, int s, int cx, int cy, int rx, int ry, GdiColor c)
{
    static const signed char cs[24] = { 100, 97, 87, 71, 50, 26, 0, -26, -50, -71, -87, -97,
                                        -100, -97, -87, -71, -50, -26, 0, 26, 50, 71, 87, 97 };
    int w = stroke_w(s);
    for (int i = 0; i < 24; i++) {
        int j = (i + 1) % 24;
        GdiPoint a = { x * 16 + s * 16 * (cx * 100 + rx * cs[i]) / 10000,
                       y * 16 + s * 16 * (cy * 100 + ry * cs[(i + 18) % 24]) / 10000 };
        GdiPoint b = { x * 16 + s * 16 * (cx * 100 + rx * cs[j]) / 10000,
                       y * 16 + s * 16 * (cy * 100 + ry * cs[(j + 18) % 24]) / 10000 };
        GdiLine(a, b, w, c);
    }
}

static inline void GlyphDrawNetwork(bool up, int x, int y, int s, GdiColor c)
{
    static const P eq[] = { {16,50}, {84,50} };
    ring(x, y, s, 50, 50, 34, 34, c);
    ring(x, y, s, 50, 50, 15, 34, c);
    poly(eq, 2, false, x, y, s, c);
    if (!up) {
        static const P slash[] = { {14,86}, {86,14} };
        poly(slash, 2, false, x, y, s, c);
    }
}

static inline void GlyphDrawWindow(int x, int y, int size, GdiColor color)
{
    int stroke = size * 16 * 8 / 100;
    if (stroke < 22) stroke = 22;
    int left = x * 16 + size * 16 * 14 / 100;
    int right = x * 16 + size * 16 * 86 / 100;
    int upper = y * 16 + size * 16 * 22 / 100;
    int lower = y * 16 + size * 16 * 78 / 100;
    int bar = y * 16 + size * 16 * 38 / 100;
    GdiPoint tl = { left, upper }, tr = { right, upper };
    GdiPoint br = { right, lower }, bl = { left, lower };
    GdiLine(tl, tr, stroke, color);
    GdiLine(tr, br, stroke, color);
    GdiLine(br, bl, stroke, color);
    GdiLine(bl, tl, stroke, color);
    GdiLine((GdiPoint){ left, bar }, (GdiPoint){ right, bar }, stroke, color);
}

#ifndef NOVA_GLYPH_WIN32
static inline void GlyphDrawProgramTile(int x, int y, int size, GdiColor tint)
{
    GdiColor top = GdiLerp(tint, GDI_WHITE, 50);
    GdiRoundGradV(RECT(x, y, size, size), size * 22 / 100, top, tint);
    GlyphDrawWindow(x + size / 6, y + size / 6, size - size / 3, GDI_WHITE);
}
#endif
