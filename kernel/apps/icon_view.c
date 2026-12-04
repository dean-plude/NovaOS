/* Built-in app, program and UI icon artwork, with no asset lookup. */
#include "icon_view.h"
#include "../../include/nova_icon_glyph_view.h"

#include "../../include/nova_icon_file_browser_points.h"

void AppDrawGlyph(Glyph g, int x, int y, int s, GdiColor c)
{
    switch (g) {
#include "../../include/nova_icon_file_browser_glyphs.inc"
    case GL_GEAR: {
        static const signed char t[8][4] = { {50,10,50,22}, {78,22,70,30}, {90,50,78,50}, {78,78,70,70},
                                             {50,90,50,78}, {22,78,30,70}, {10,50,22,50}, {22,22,30,30} };
        ring(x, y, s, 50, 50, 28, 28, c); ring(x, y, s, 50, 50, 10, 10, c);
        for (int i = 0; i < 8; i++) {
            P l[2] = { { t[i][0], t[i][1] }, { t[i][2], t[i][3] } };
            poly(l, 2, false, x, y, s, c);
        }
        break; }
    case GL_POWER: {                            /* a ring open at the top, and a stroke */
        static const signed char cs[24] = { 100, 97, 87, 71, 50, 26, 0, -26, -50, -71, -87, -97,
                                            -100, -97, -87, -71, -50, -26, 0, 26, 50, 71, 87, 97 };
        for (int i = 20; i < 24 + 16; i++) {    /* from 300 to 240 degrees, the long way */
            int a = i % 24, b2 = (i + 1) % 24;
            GdiPoint p0 = { x * 16 + s * 16 * (5000 + 34 * cs[a]) / 10000, y * 16 + s * 16 * (5400 + 34 * cs[(a + 18) % 24]) / 10000 };
            GdiPoint p1 = { x * 16 + s * 16 * (5000 + 34 * cs[b2]) / 10000, y * 16 + s * 16 * (5400 + 34 * cs[(b2 + 18) % 24]) / 10000 };
            GdiLine(p0, p1, stroke_w(s), c);
        }
        static const P st[] = { {50,10}, {50,48} };
        poly(st, 2, false, x, y, s, c);
        break; }
    case GL_SPEAKER: {                          /* a speaker and two sound waves */
        static const P body[] = { {12,38}, {28,38}, {48,20}, {48,80}, {28,62}, {12,62} };
        static const P w1[] = { {60,38}, {66,50}, {60,62} }, w2[] = { {70,26}, {80,50}, {70,74} };
        poly(body, 6, true, x, y, s, c); poly(w1, 3, false, x, y, s, c); poly(w2, 3, false, x, y, s, c);
        break; }
#include "../../include/nova_icon_printer_glyph.inc"
#include "../../include/nova_icon_bluetooth_glyph.inc"
    case GL_NOVA: {                             /* NovaOS: a four-pointed star */
        GdiPoint st[8] = { pt(x, y, s, 50, 4), pt(x, y, s, 60, 40), pt(x, y, s, 96, 50), pt(x, y, s, 60, 60),
                           pt(x, y, s, 50, 96), pt(x, y, s, 40, 60), pt(x, y, s, 4, 50), pt(x, y, s, 40, 40) };
        GdiFillPolygon(st, 8, c);
        break; }
    }
}

#include "../../include/nova_icon_stock_art.inc"

void AppPaintIcon(const NovaWmIconPaint *icon, const UINT32 *pixels, int x, int y, int size)
{
    switch (icon->kind) {
    case NOVA_WM_ICON_ARGB: {
        int side = size * GdiScale();
        GdiDrawImageDevice(x, y, pixels, side, side);
        break;
    }
    case NOVA_WM_ICON_APP:
        paint_builtin(icon, x, y, size);
        break;
    case NOVA_WM_ICON_PROGRAM:
        if (size < 24) {
            GlyphDrawProgramTile(x, y, size, icon->color);
            break;
        }
        tile(x, y, size, lighten(icon->color, 50), icon->color);
        GdiTextBold(x + (size - GdiTextBoldW(icon->label)) / 2,
                    y + (size - GDI_FONT_H) / 2, icon->label, GDI_WHITE);
        break;
    case NOVA_WM_ICON_FOLDER:
        if (icon->app_id <= FOLDER_PROJECTS)
            paint_folder((FolderKind)icon->app_id, x, y, size);
        break;
    case NOVA_WM_ICON_FILE:
        paint_file(x, y, size);
        break;
    case NOVA_WM_ICON_PC:
        paint_pc(x, y, size);
        break;
    }
}
