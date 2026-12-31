/*
 * glyphs.c — the line glyphs, and the icons of files, folders and programs
 * without one of their own (glyphs.h)
 */

#include "glyphs.h"
#include "shapes.h"
#include "../../kernel/lib/string.h"
#include "../../kernel/ke/printf.h"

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
    case GL_WINDOWS: {
        static const P fr[] = { {14,22}, {86,22}, {86,78}, {14,78} }, bar[] = { {14,38}, {86,38} };
        poly(fr, 4, true, x, y, s, c); poly(bar, 2, false, x, y, s, c);
        break; }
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
    case GL_NETWORK: case GL_NETWORK_OFF: {
        static const P eq[] = { {16,50}, {84,50} };
        ring(x, y, s, 50, 50, 34, 34, c); ring(x, y, s, 50, 50, 15, 34, c);
        poly(eq, 2, false, x, y, s, c);
        if (g == GL_NETWORK_OFF) {
            static const P sl[] = { {14,86}, {86,14} };
            poly(sl, 2, false, x, y, s, c);
        }
        break; }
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

/* Flat folder: a darker back with its tab, a lighter front */
void AppDrawFolderKindIcon(FolderKind k, int x, int y, int s)
{
    if (IconDraw(IconSetFolder(k), x, y, s)) return;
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

void AppDrawFolderIcon(int x, int y, int s) { AppDrawFolderKindIcon(FOLDER_PLAIN, x, y, s); }

/* Flat document: a white page with a folded corner */
void AppDrawFileIcon(int x, int y, int s)
{
    if (IconDraw(IconSetFile(), x, y, s)) return;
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
void AppDrawPcIcon(int x, int y, int s)
{
    if (IconDraw(IconSetPc(), x, y, s)) return;
    int r = s * 8 / 100 + 1;
    GdiRoundRect(RECT(x + s * 6 / 100, y + s * 12 / 100, s * 88 / 100, s * 60 / 100), r,
                 GDI_C(0x2A, 0x30, 0x3C), GDI_TRANSPARENT);
    GdiRoundGradV(RECT(x + s * 10 / 100, y + s * 16 / 100, s * 80 / 100, s * 52 / 100), r > 1 ? r - 1 : 1,
                  GDI_C(0x6C, 0xB6, 0xFF), GDI_C(0x2F, 0x6B, 0xE8));
    GdiFillRect(RECT(x + s * 44 / 100, y + s * 72 / 100, s * 12 / 100, s * 10 / 100), GDI_C(0x8A, 0x94, 0xA6));
    GdiRoundRect(RECT(x + s * 28 / 100, y + s * 80 / 100, s * 44 / 100, s * 7 / 100 + 1), s * 3 / 100 + 1,
                 GDI_C(0xB4, 0xBC, 0xC8), GDI_TRANSPARENT);
}

/* A window with a coloured title strip and the program's initial */
void AppDrawProgramTile(const char *name, int x, int y, int s)
{
    /* A program without an icon: a tile in a colour picked from its name,
     * with its initial (or, when tiny, a window glyph) */
    static const GdiColor tint[] = {
        GDI_C(0x3A, 0x7B, 0xD5), GDI_C(0x2E, 0xA0, 0x6A), GDI_C(0xC8, 0x5A, 0x3A),
        GDI_C(0x8A, 0x4A, 0xC8), GDI_C(0x1E, 0x9A, 0xA8), GDI_C(0xB8, 0x8A, 0x1E),
    };
    unsigned h = 0;
    const char *nm = name && strrchr(name, '\\') ? strrchr(name, '\\') + 1 : name;
    for (const char *p = nm; p && *p && *p != '.'; p++) h = h * 31 + (unsigned char)(*p | 0x20);
    GdiColor c = tint[h % (sizeof(tint) / sizeof(tint[0]))];
    tile(x, y, s, lighten(c, 50), c);
    if (s >= 24) {
        const char *base = name && strrchr(name, '\\') ? strrchr(name, '\\') + 1 : name;
        char initial[2] = { base && base[0] ? (char)(base[0] & ~0x20) : '?', 0 };
        GdiTextBold(x + (s - GdiTextBoldW(initial)) / 2, y + (s - GDI_FONT_H) / 2, initial, GDI_WHITE);
    } else {
        AppDrawGlyph(GL_WINDOWS, x + s / 6, y + s / 6, s - s / 3, GDI_WHITE);
    }
}

/* -----------------------------------------------------------------------
 * File types
 * ----------------------------------------------------------------------- */
bool FileHasExt(const char *name, const char *ext)     /* case-insensitive */
{
    size_t n = strlen(name), e = strlen(ext);
    if (n < e) return false;
    for (size_t i = 0; i < e; i++)
        if ((name[n - e + i] | 0x20) != (ext[i] | 0x20)) return false;
    return true;
}

FileType FileTypeOf(const char *name)
{
    if (FileHasExt(name, ".ico")) return FT_ICON;
    if (FileHasExt(name, ".cur")) return FT_CURSOR;
    if (FileHasExt(name, ".png")) return FT_PNG;
    if (FileHasExt(name, ".exe") || FileHasExt(name, ".com")) return FT_EXE;     /* (a DOS .COM runs in ntvdm.exe) */
    if (FileHasExt(name, ".dll")) return FT_DLL;
    if (FileHasExt(name, ".msi")) return FT_MSI;
    if (FileHasExt(name, ".msix") || FileHasExt(name, ".appx")) return FT_APPX;
    if (FileHasExt(name, ".lnk")) return FT_LINK;
    if (FileHasExt(name, ".txt") || FileHasExt(name, ".md") || FileHasExt(name, ".log") ||
        FileHasExt(name, ".ini") || FileHasExt(name, ".c") || FileHasExt(name, ".h"))
        return FT_TEXT;
    return FT_OTHER;
}

const char *FileTypeText(const char *name, bool dir)
{
    if (dir) return "File folder";
    switch (FileTypeOf(name)) {
    case FT_ICON:   return "Icon";
    case FT_CURSOR: return "Cursor";
    case FT_PNG:    return "PNG image";
    case FT_EXE:    return "Application";
    case FT_DLL:    return "Application extension";
    case FT_MSI:    return "Windows Installer Package";
    case FT_APPX:   return "App Package";
    case FT_LINK:   return "Shortcut";
    case FT_TEXT:   return "Text Document";
    default:        return "File";
    }
}

void AppFormatSize(UINT64 bytes, char *buf, int cap)
{
    if (bytes < 1024) {
        ksnprintf(buf, (size_t)cap, "%u bytes", (unsigned)bytes);
    } else if (bytes < 1024 * 1024) {
        unsigned tenths = (unsigned)((bytes * 10 + 512) / 1024);
        ksnprintf(buf, (size_t)cap, "%u.%u KB", tenths / 10, tenths % 10);
    } else if (bytes < UINT64_C(1024) * 1024 * 1024) {
        unsigned tenths = (unsigned)((bytes * 10 + 512 * 1024) / (1024 * 1024));
        ksnprintf(buf, (size_t)cap, "%u.%u MB", tenths / 10, tenths % 10);
    } else {
        unsigned tenths = (unsigned)((bytes * 10 + 512 * 1024 * 1024) / (UINT64_C(1024) * 1024 * 1024));
        ksnprintf(buf, (size_t)cap, "%u.%u GB", tenths / 10, tenths % 10);
    }
}
