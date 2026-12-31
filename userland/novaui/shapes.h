/*
 * shapes.h — what the built-in icons are drawn from (glyphs.c, apps.c)
 */

#pragma once

#include "../../kernel/gdi/gdi.h"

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

static inline void tile(int x, int y, int s, GdiColor top, GdiColor bot)
{
    GdiRoundGradV(RECT(x, y, s, s), s * 22 / 100, top, bot);
}

static inline GdiColor lighten(GdiColor c, int t) { return GdiLerp(c, GDI_WHITE, t); }

/* A folder, and a page with its folded corner */
static const __attribute__((unused)) P G_FOLDER[] = { {18,30}, {18,74}, {82,74}, {82,38}, {50,38}, {43,30} };
static const __attribute__((unused)) P G_PAGE[]   = { {28,16}, {28,84}, {72,84}, {72,32}, {56,16} };
static const __attribute__((unused)) P G_FOLD[]   = { {56,16}, {56,32}, {72,32} };
