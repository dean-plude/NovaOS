/* Built-in app, program and UI icon artwork, with no asset lookup. */
#include "icon_view.h"
#include "calendar_view.h"
#include "glyph_view.h"

static void tile(int x, int y, int s, GdiColor top, GdiColor bot)
{
    GdiRoundGradV(RECT(x, y, s, s), s * 22 / 100, top, bot);
}

static GdiColor lighten(GdiColor c, int t) { return GdiLerp(c, GDI_WHITE, t); }

static void letter_tile(GdiColor tint, const char *label, int x, int y, int s)
{
    tile(x, y, s, lighten(tint, 40), tint);
    if (label[0]) {
        GdiColor fg = tint == GDI_WHITE ? GDI_BLACK : GDI_WHITE;
        GdiTextCenter(x, y + (s - GDI_FONT_H) / 2, s, label, fg);
    }
}

static const P G_FOLDER[] = { {18,30}, {18,74}, {82,74}, {82,38}, {50,38}, {43,30} };
static const P G_PAGE[]   = { {28,16}, {28,84}, {72,84}, {72,32}, {56,16} };
static const P G_FOLD[]   = { {56,16}, {56,32}, {72,32} };

void AppDrawGlyph(Glyph g, int x, int y, int s, GdiColor c)
{
    switch (g) {
    case GL_PC: {
        static const P scr[] = { {12,20}, {88,20}, {88,66}, {12,66} };
        static const P stand[] = { {50,66}, {50,80} }, base[] = { {32,82}, {68,82} };
        poly(scr, 4, true, x, y, s, c); poly(stand, 2, false, x, y, s, c); poly(base, 2, false, x, y, s, c);
        break; }
    case GL_DOCUMENTS: case GL_FILE: {
        static const P l1[] = { {40,52}, {60,52} }, l2[] = { {40,66}, {60,66} };
        poly(G_PAGE, 5, true, x, y, s, c); poly(G_FOLD, 3, false, x, y, s, c);
        if (g == GL_DOCUMENTS) { poly(l1, 2, false, x, y, s, c); poly(l2, 2, false, x, y, s, c); }
        break; }
    case GL_DOWNLOADS: {
        static const P shaft[] = { {50,16}, {50,62} }, head[] = { {32,46}, {50,64}, {68,46} };
        static const P tray[] = { {20,82}, {80,82} };
        poly(shaft, 2, false, x, y, s, c); poly(head, 3, false, x, y, s, c); poly(tray, 2, false, x, y, s, c);
        break; }
    case GL_PICTURES: {
        static const P fr[] = { {14,22}, {86,22}, {86,78}, {14,78} };
        static const P mt[] = { {20,72}, {40,50}, {54,64}, {64,55}, {80,72} };
        poly(fr, 4, true, x, y, s, c); poly(mt, 5, false, x, y, s, c);
        ring(x, y, s, 66, 38, 6, 6, c);
        break; }
    case GL_PERSON: {
        static const P sh[] = { {20,84}, {26,68}, {38,60}, {62,60}, {74,68}, {80,84} };
        ring(x, y, s, 50, 34, 14, 14, c); poly(sh, 6, false, x, y, s, c);
        break; }
    case GL_CODE: {
        static const P l[] = { {36,28}, {16,50}, {36,72} }, r[] = { {64,28}, {84,50}, {64,72} };
        static const P sl[] = { {56,22}, {44,78} };
        poly(l, 3, false, x, y, s, c); poly(r, 3, false, x, y, s, c); poly(sl, 2, false, x, y, s, c);
        break; }
    case GL_WINDOWS:
        GlyphDrawWindow(x, y, s, c);
        break;
    case GL_FOLDER:
        poly(G_FOLDER, 6, true, x, y, s, c);
        break;
    case GL_PLUS: {
        static const P v[] = { {50,20}, {50,80} }, h[] = { {20,50}, {80,50} };
        poly(v, 2, false, x, y, s, c); poly(h, 2, false, x, y, s, c);
        break; }
    case GL_SEARCH: {
        static const P hd[] = { {62,62}, {84,84} };
        ring(x, y, s, 44, 44, 26, 26, c); poly(hd, 2, false, x, y, s, c);
        break; }
    case GL_NETWORK: case GL_NETWORK_OFF:
        GlyphDrawNetwork(g == GL_NETWORK, x, y, s, c);
        break;
    case GL_CHEVRON: {
        static const P v[] = { {40,24}, {64,50}, {40,76} };
        poly(v, 3, false, x, y, s, c);
        break; }
    case GL_BACK: {
        static const P sh[] = { {80,50}, {22,50} }, hd[] = { {44,28}, {22,50}, {44,72} };
        poly(sh, 2, false, x, y, s, c); poly(hd, 3, false, x, y, s, c);
        break; }
    case GL_UP: {
        static const P sh[] = { {50,80}, {50,22} }, hd[] = { {28,44}, {50,22}, {72,44} };
        poly(sh, 2, false, x, y, s, c); poly(hd, 3, false, x, y, s, c);
        break; }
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
    case GL_PRINTER: {                          /* a printer: its body, the paper in and out */
        static const P in[] = { {28,40}, {28,12}, {72,12}, {72,40} };
        static const P body[] = { {12,40}, {88,40}, {88,74}, {12,74} };
        static const P out[] = { {28,62}, {72,62}, {72,90}, {28,90} };
        poly(in, 4, false, x, y, s, c); poly(body, 4, true, x, y, s, c); poly(out, 4, true, x, y, s, c);
        break; }
    case GL_BLUETOOTH: {                        /* Bluetooth's rune */
        static const P rune[] = { {28,30}, {72,70}, {50,90}, {50,10}, {72,30}, {28,70} };
        poly(rune, 6, false, x, y, s, c);
        break; }
    case GL_SHIELD: {                           /* the firewall: a shield */
        static const P sh[] = { {50,6}, {88,20}, {84,58}, {50,94}, {16,58}, {12,20} };
        poly(sh, 6, true, x, y, s, c);
        break; }
    case GL_NOVA: {                             /* NovaOS: a four-pointed star */
        GdiPoint st[8] = { pt(x, y, s, 50, 4), pt(x, y, s, 60, 40), pt(x, y, s, 96, 50), pt(x, y, s, 60, 60),
                           pt(x, y, s, 50, 96), pt(x, y, s, 40, 60), pt(x, y, s, 4, 50), pt(x, y, s, 40, 40) };
        GdiFillPolygon(st, 8, c);
        break; }
    }
}

static void paint_builtin(const NovaWmIconPaint *icon, int x, int y, int s)
{
    GdiColor w = GDI_WHITE;
    switch (icon->app_id) {
    case APP_TERMINAL: {
        static const P chev[] = { {28,34}, {44,50}, {28,66} }, cur[] = { {52,68}, {72,68} };
        tile(x, y, s, GDI_C(0x4A, 0x50, 0x5E), GDI_C(0x1E, 0x21, 0x28));
        poly(chev, 3, false, x, y, s, w);
        poly(cur, 2, false, x, y, s, GDI_C(0x5C, 0xC8, 0xFF));
        break; }
    case APP_EXPLORER:
        tile(x, y, s, GDI_C(0xFF, 0xCF, 0x4D), GDI_C(0xF0, 0x98, 0x1C));
        poly(G_FOLDER, 6, true, x, y, s, w);
        break;
    case APP_NOTEPAD: {
        static const P l1[] = { {40,52}, {60,52} }, l2[] = { {40,66}, {60,66} };
        tile(x, y, s, GDI_C(0x62, 0xA4, 0xFF), GDI_C(0x2A, 0x64, 0xE0));
        poly(G_PAGE, 5, true, x, y, s, w); poly(G_FOLD, 3, false, x, y, s, w);
        poly(l1, 2, false, x, y, s, w); poly(l2, 2, false, x, y, s, w);
        break; }
    case APP_SETTINGS: {
        GdiColor top = GDI_C(0x8A, 0x93, 0xA4), bot = GDI_C(0x4A, 0x52, 0x62);
        tile(x, y, s, top, bot);
        int cx = x + s / 2, cy = y + s / 2;
        static const signed char dir[8][2] = { {0,-30},{21,-21},{30,0},{21,21},{0,30},{-21,21},{-30,0},{-21,-21} };
        for (int i = 0; i < 8; i++)
            GdiLine(pt(cx, cy, s, 0, 0), pt(cx, cy, s, dir[i][0], dir[i][1]), s * 16 * 14 / 100, w);
        GdiFillCircle(cx, cy, s * 24 / 100, w);
        GdiFillCircle(cx, cy, s * 10 / 100, GdiLerp(top, bot, 128));
        break; }
    case APP_CALENDAR:
        CalendarDrawIcon(x, y, s);
        break;
    case APP_FIREFOX:
    case APP_NETSURF: {
        static const P eq[] = { {18,50}, {82,50} };
        tile(x, y, s, GDI_C(0x5E, 0x8E, 0xFF), GDI_C(0x2A, 0x4C, 0xD6));
        ring(x, y, s, 50, 50, 32, 32, w); ring(x, y, s, 50, 50, 14, 32, w);
        poly(eq, 2, false, x, y, s, w);
        break; }
    case APP_PHOTOS: {
        static const P mt[] = { {18,74}, {40,48}, {56,64}, {66,55}, {82,74} };
        static const P base[] = { {18,74}, {82,74} };
        tile(x, y, s, GDI_C(0x4F, 0xDB, 0xC8), GDI_C(0x16, 0x94, 0xA8));
        poly(mt, 5, false, x, y, s, w); poly(base, 2, false, x, y, s, w);
        GdiFillCircle(x + s * 66 / 100, y + s * 32 / 100, s * 8 / 100 + 1, w);
        break; }
    case APP_SETUP: {
        /* a disc over a drive: installing */
        tile(x, y, s, GDI_C(0x5A, 0xA8, 0xF0), GDI_C(0x1C, 0x5E, 0xB8));
        static const P drive[] = { {20,60}, {80,60}, {80,82}, {20,82} };
        poly(drive, 4, true, x, y, s, w);
        GdiFillCircle(x + s * 70 / 100, y + s * 71 / 100, s * 4 / 100 + 1, w);
        static const P arrow[] = { {50,16}, {50,48} }, head[] = { {38,36}, {50,48}, {62,36} };
        poly(arrow, 2, false, x, y, s, w);
        poly(head, 3, false, x, y, s, w);
        break; }
    case APP_WELCOME: {
        /* a person: setting up who uses this PC */
        static const P shoulders[] = { {24,82}, {28,66}, {40,58}, {60,58}, {72,66}, {76,82} };
        tile(x, y, s, GDI_C(0x5C, 0xD6, 0xA8), GDI_C(0x1E, 0x8A, 0x6A));
        ring(x, y, s, 50, 34, 13, 13, w);
        poly(shoulders, 6, false, x, y, s, w);
        break; }
    case APP_TASKMGR: {
        /* a performance graph in a window */
        static const P frame[] = { {18,24}, {82,24}, {82,76}, {18,76} };
        static const P line[] = { {24,62}, {36,62}, {44,40}, {54,58}, {62,34}, {70,52}, {76,52} };
        tile(x, y, s, GDI_C(0x4E, 0xD0, 0x8E), GDI_C(0x16, 0x84, 0x52));
        poly(frame, 4, true, x, y, s, w);
        poly(line, 7, false, x, y, s, w);
        break; }
    case APP_STORE: {
        /* a shopping bag */
        static const P bag[] = { {24,40}, {76,40}, {80,82}, {20,82} };
        static const P handle[] = { {38,40}, {38,32}, {44,22}, {56,22}, {62,32}, {62,40} };
        tile(x, y, s, GDI_C(0x4A, 0xA8, 0xFF), GDI_C(0x18, 0x6A, 0xD8));
        poly(handle, 6, false, x, y, s, w);
        poly(bag, 4, true, x, y, s, w);
        break; }
    default:
        letter_tile(icon->color, icon->label, x, y, s);
        break;
    }
}

/* Flat folder: a darker back with its tab, a lighter front */
static void paint_folder(FolderKind k, int x, int y, int s)
{
    int r = s * 8 / 100 + 1;
    GdiRoundRect(RECT(x + s * 6 / 100, y + s * 16 / 100, s * 40 / 100, s * 24 / 100), r,
                 GDI_C(0xE3, 0x9E, 0x21), GDI_TRANSPARENT);
    GdiRoundRect(RECT(x + s * 6 / 100, y + s * 24 / 100, s * 88 / 100, s * 60 / 100), r,
                 GDI_C(0xE3, 0x9E, 0x21), GDI_TRANSPARENT);
    GdiRoundGradV(RECT(x + s * 6 / 100, y + s * 32 / 100, s * 88 / 100, s * 52 / 100), r,
                  GDI_C(0xFF, 0xD6, 0x62), GDI_C(0xF7, 0xB9, 0x3A));
    if (k == FOLDER_PLAIN || s < 28) return;
    /* the folder's purpose, as a glyph on its front */
    static const Glyph gl[] = { GL_FOLDER, GL_DOCUMENTS, GL_DOWNLOADS, GL_PICTURES, GL_CODE };
    int e = s * 36 / 100;
    AppDrawGlyph(gl[k], x + (s - e) / 2, y + s * 40 / 100, e, GDI_C(0xB0, 0x6E, 0x0C));
}

/* Flat document: a white page with a folded corner */
static void paint_file(int x, int y, int s)
{
    GdiPoint page[5] = { pt(x, y, s, 20, 6), pt(x, y, s, 60, 6), pt(x, y, s, 80, 26),
                         pt(x, y, s, 80, 94), pt(x, y, s, 20, 94) };
    GdiFillPolygon(page, 5, GDI_C(0xC4, 0xCA, 0xD4));
    int in = s >= 24 ? 16 * 1 : 8;               /* 1 px (1/2 px when tiny) border */
    GdiPoint inner[5] = { { page[0].x + in, page[0].y + in }, { page[1].x - in / 2, page[1].y + in },
                          { page[2].x - in, page[2].y + in / 2 }, { page[3].x - in, page[3].y - in },
                          { page[4].x + in, page[4].y - in } };
    GdiFillPolygon(inner, 5, GDI_C(0xFA, 0xFB, 0xFD));
    GdiPoint fold[3] = { pt(x, y, s, 60, 6), pt(x, y, s, 60, 26), pt(x, y, s, 80, 26) };
    GdiFillPolygon(fold, 3, GDI_C(0xDD, 0xE2, 0xEA));
    if (s >= 20)
        for (int i = 0; i < 3; i++)
            GdiLine(pt(x, y, s, 32, 46 + i * 14), pt(x, y, s, i == 2 ? 56 : 68, 46 + i * 14),
                    s * 16 * 5 / 100 < 16 ? 16 : s * 16 * 5 / 100, GDI_C(0x9A, 0xA6, 0xB8));
}

/* Flat monitor: "This PC" */
static void paint_pc(int x, int y, int s)
{
    int r = s * 8 / 100 + 1;
    GdiRoundRect(RECT(x + s * 6 / 100, y + s * 12 / 100, s * 88 / 100, s * 60 / 100), r,
                 GDI_C(0x2A, 0x30, 0x3C), GDI_TRANSPARENT);
    GdiRoundGradV(RECT(x + s * 10 / 100, y + s * 16 / 100, s * 80 / 100, s * 52 / 100), r > 1 ? r - 1 : 1,
                  GDI_C(0x6C, 0xB6, 0xFF), GDI_C(0x2F, 0x6B, 0xE8));
    GdiFillRect(RECT(x + s * 44 / 100, y + s * 72 / 100, s * 12 / 100, s * 10 / 100), GDI_C(0x8A, 0x94, 0xA6));
    GdiRoundRect(RECT(x + s * 28 / 100, y + s * 80 / 100, s * 44 / 100, s * 7 / 100 + 1), s * 3 / 100 + 1,
                 GDI_C(0xB4, 0xBC, 0xC8), GDI_TRANSPARENT);
}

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
