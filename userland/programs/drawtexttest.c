/*
 * drawtexttest: where DrawText puts a line and where it cuts it off, and
 * whether a GDI+ font's height covers the GDI font made from it.
 *
 * Wine Mono's buttons (Subtitle Edit's "Play", "Google it") lay their text
 * out in a rectangle as tall as the GDI+ font's height (Font.Height, the
 * ceiling of GdipGetFontHeightGivenDPI at 96 dpi), then draw it with GDI's
 * DrawText in that rectangle, vertically centred on one line, with the
 * HFONT made from the font's LOGFONT (GdipGetLogFontW, on a 1x1 bitmap's
 * Graphics).  When GDI's cell (tmHeight) is taller than that, the line's
 * bottom is cut off: the "y" of "Play" lost its tail.  On Windows the two
 * heights agree.
 */
#include <windows.h>
#include <stdio.h>
#include <math.h>

typedef int GpStatus;
typedef float REAL;
typedef struct { UINT32 version; void *cb; BOOL no_thread, no_codecs; } GdipIn;
GpStatus WINAPI GdiplusStartup(ULONG_PTR *token, const GdipIn *in, void *out);
GpStatus WINAPI GdipCreateFontFamilyFromName(const WCHAR *name, void *coll, void **fam);
GpStatus WINAPI GdipDeleteFontFamily(void *fam);
GpStatus WINAPI GdipCreateFont(void *fam, REAL size, INT style, INT unit, void **font);
GpStatus WINAPI GdipDeleteFont(void *font);
GpStatus WINAPI GdipGetFontHeightGivenDPI(void *font, REAL dpi, REAL *h);
GpStatus WINAPI GdipCreateBitmapFromScan0(INT w, INT h, INT stride, INT fmt, BYTE *scan0, void **bmp);
GpStatus WINAPI GdipGetImageGraphicsContext(void *img, void **g);
GpStatus WINAPI GdipDeleteGraphics(void *g);
GpStatus WINAPI GdipDisposeImage(void *img);
GpStatus WINAPI GdipGetLogFontW(void *font, void *g, LOGFONTW *lf);

#define UnitPoint 3
#define PixelFormat32bppARGB 0x0026200A

static int g_pass, g_fail;

static void check(int ok, const char *what)
{
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (ok) g_pass++; else g_fail++;
}

#define W 120
#define H 80
static HDC g_dc;
static DWORD *g_bits;

static void clear(void)
{
    for (int i = 0; i < W * H; i++) g_bits[i] = 0xFFFFFF;
}

/* the lowest and highest rows with ink, -1 when there is none */
static void ink(int *top, int *bottom)
{
    *top = *bottom = -1;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if ((g_bits[y * W + x] & 0xFFFFFF) != 0xFFFFFF) {
                if (*top < 0) *top = y;
                *bottom = y;
                break;
            }
}

/* "Play" in @face at @height: drawn whole, then in a rectangle @cut rows
 * shorter than its cell, centred on one line as Wine Mono's buttons ask */
static void gdi_checks(const WCHAR *face, int height)
{
    HFONT f = CreateFontW(height, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, face);
    HGDIOBJ old = SelectObject(g_dc, f);
    TEXTMETRICW tm;
    GetTextMetricsW(g_dc, &tm);
    char what[200];

    clear();
    RECT whole = { 0, 10, W, 10 + tm.tmHeight };
    DrawTextW(g_dc, L"Play", -1, &whole, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    int t0, b0;
    ink(&t0, &b0);
    printf("  %ls %d: tmHeight %ld (ascent %ld, descent %ld), ink rows %d to %d in a cell from row 10\n",
           face, height, tm.tmHeight, tm.tmAscent, tm.tmDescent, t0, b0);
    snprintf(what, sizeof what, "%ls %d: the whole line is inside its cell", face, height);
    check(t0 >= 10 && b0 < 10 + tm.tmHeight && b0 > t0, what);

    /* 4 rows short: the line moves up 2 rows and its last 2 rows are cut */
    int cut = 4;
    clear();
    RECT small = { 0, 10, W, 10 + tm.tmHeight - cut };
    DrawTextW(g_dc, L"Play", -1, &small, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_WORDBREAK | DT_EDITCONTROL);
    int t1, b1;
    ink(&t1, &b1);
    printf("  in a rectangle %d rows short (rows 10 to %ld): ink rows %d to %d\n", cut, small.bottom - 1, t1, b1);
    snprintf(what, sizeof what, "%ls %d: centred in a shorter rectangle, the line moves up by half the difference",
             face, height);
    check(t1 == t0 - cut / 2, what);
    snprintf(what, sizeof what, "%ls %d: and it is cut at the rectangle's bottom, not above it", face, height);
    int want = b0 - cut / 2 < small.bottom - 1 ? b0 - cut / 2 : small.bottom - 1;
    check(b1 == want, what);

    SelectObject(g_dc, old);
    DeleteObject(f);
}

/* the GDI+ font @face @points pt: its height at 96 dpi against the GDI font
 * Wine Mono makes from it */
static void gdiplus_checks(const WCHAR *face, REAL points)
{
    void *fam = 0, *font = 0, *bmp = 0, *g = 0;
    char what[200];
    if (GdipCreateFontFamilyFromName(face, 0, &fam) || GdipCreateFont(fam, points, 0, UnitPoint, &font)) {
        snprintf(what, sizeof what, "GDI+ makes %ls %.2f pt", face, points);
        check(0, what);
        return;
    }
    REAL h = 0;
    GdipGetFontHeightGivenDPI(font, 96, &h);
    LOGFONTW lf = { 0 };
    GdipCreateBitmapFromScan0(1, 1, 0, PixelFormat32bppARGB, 0, &bmp);
    GdipGetImageGraphicsContext(bmp, &g);
    GdipGetLogFontW(font, g, &lf);
    HFONT f = CreateFontIndirectW(&lf);
    HGDIOBJ old = SelectObject(g_dc, f);
    TEXTMETRICW tm;
    GetTextMetricsW(g_dc, &tm);
    SelectObject(g_dc, old);
    DeleteObject(f);
    printf("  GDI+ %ls %.2f pt: height %.2f (Font.Height %d), LOGFONT height %ld, GDI tmHeight %ld\n",
           face, points, h, (int)ceil((double)h), lf.lfHeight, tm.tmHeight);
    snprintf(what, sizeof what, "%ls %.2f pt: the GDI+ font's height covers the GDI font's cell", face, points);
    check((int)ceil((double)h) >= tm.tmHeight, what);
    GdipDeleteGraphics(g);
    GdipDisposeImage(bmp);
    GdipDeleteFont(font);
    GdipDeleteFontFamily(fam);
}

int main(void)
{
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB } };
    g_dc = CreateCompatibleDC(0);
    HBITMAP b = CreateDIBSection(g_dc, &bi, DIB_RGB_COLORS, (void **)&g_bits, 0, 0);
    if (!g_dc || !b || !g_bits) {
        printf("drawtexttest: no memory DC\n");
        return 1;
    }
    SelectObject(g_dc, b);
    SetBkMode(g_dc, TRANSPARENT);
    SetTextColor(g_dc, 0);

    static const WCHAR *faces[] = { L"Microsoft Sans Serif", L"Segoe UI", L"Tahoma" };
    for (int i = 0; i < 3; i++) {
        gdi_checks(faces[i], -11);
        gdi_checks(faces[i], -15);
    }

    ULONG_PTR token;
    GdipIn in = { 1, 0, 0, 0 };
    GdiplusStartup(&token, &in, 0);
    gdiplus_checks(L"Microsoft Sans Serif", 8.25f);
    gdiplus_checks(L"Microsoft Sans Serif", 11);       /* Wine Mono's SystemFonts.MessageBoxFont */
    gdiplus_checks(L"Segoe UI", 9);
    gdiplus_checks(L"Tahoma", 8);

    printf("drawtexttest: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
