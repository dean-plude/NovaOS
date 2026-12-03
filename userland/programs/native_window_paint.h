/* Canonical GDI32 bindings for shared native application chrome. */
#pragma once

typedef struct { int x, y, w, h; } GdiRect;
typedef COLORREF GdiColor;
#define NATIVE_RECT(x,y,w,h) ((GdiRect){(x),(y),(w),(h)})
#define GDI_C RGB
#define GDI_FONT_H 16
#define GDI_WHITE RGB(255,255,255)
#define GDI_TRANSPARENT 0
#ifdef NOVA_NATIVE_SYSTEM_PALETTE
static GdiColor GdiMixColor(GdiColor base, GdiColor tint, int opacity)
{
    int rest = 255 - opacity;
    return RGB((GetRValue(base) * rest + GetRValue(tint) * opacity) / 255,
               (GetGValue(base) * rest + GetGValue(tint) * opacity) / 255,
               (GetBValue(base) * rest + GetBValue(tint) * opacity) / 255);
}
#define UI_BG GetSysColor(COLOR_WINDOW)
#define UI_PANEL GetSysColor(COLOR_BTNFACE)
#define UI_CARD UI_BG
#define UI_TEXT GetSysColor(COLOR_WINDOWTEXT)
#define UI_TEXT2 GdiMixColor(UI_TEXT, UI_BG, 55)
#define UI_TEXT3 GdiMixColor(UI_TEXT, UI_BG, 100)
#define UI_HOVER GdiMixColor(UI_PANEL, UI_TEXT, 30)
#define UI_SELECT GdiMixColor(UI_BG, UI_ACCENT, 65)
#define UI_LINE GdiMixColor(UI_PANEL, UI_TEXT, 50)
#define UI_ACCENT GetSysColor(COLOR_HIGHLIGHT)
#else
#define UI_BG RGB(39,39,39)
#define UI_PANEL RGB(32,32,32)
#define UI_CARD RGB(47,47,47)
#define UI_HOVER RGB(58,58,58)
#define UI_SELECT RGB(61,74,87)
#define UI_LINE UI_HOVER
#define UI_TEXT GDI_WHITE
#define UI_TEXT2 RGB(197,197,197)
#define UI_TEXT3 RGB(138,138,138)
#define UI_ACCENT RGB(76,194,255)
#endif

static UINT dpi = 96;
static HDC dc;
static HFONT font;
static RECT update;
static GdiRect active_clip;

static int px(int v) { return MulDiv(v, dpi, 96); }
static int logical(int v) { return MulDiv(v, 96, dpi); }

static RECT bounds(GdiRect r)
{
    return (RECT){px(r.x), px(r.y), px(r.x + r.w), px(r.y + r.h)};
}

static GdiRect client(HWND w)
{
    RECT r;
    GetClientRect(w, &r);
    return NATIVE_RECT(0, 0, logical(r.right), logical(r.bottom));
}

static void GdiFillRect(GdiRect r, GdiColor color)
{
    if (r.w <= 0 || r.h <= 0) return;
    RECT rect = bounds(r);
    HBRUSH brush = CreateSolidBrush(color);
    if (!brush) return;
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

static void GdiSetClip(GdiRect r)
{
    active_clip = r;
    RECT rect = bounds(r);
    SelectClipRgn(dc, NULL);
    IntersectClipRect(dc, update.left, update.top, update.right, update.bottom);
    IntersectClipRect(dc, rect.left, rect.top, rect.right, rect.bottom);
}

static void GdiAlphaFill(GdiRect r, GdiColor c, int opacity)
{
    int base = GetRValue(UI_BG) * (255 - opacity);
    GdiFillRect(r, RGB((GetRValue(c) * opacity + base) / 255,
                       (GetGValue(c) * opacity + base) / 255,
                       (GetBValue(c) * opacity + base) / 255));
}

static void GdiRoundRect(GdiRect r, int radius, GdiColor color, GdiColor outside)
{
    (void)outside;
    if (r.w <= 0 || r.h <= 0) return;
    RECT rect = bounds(r);
    HBRUSH brush = CreateSolidBrush(color);
    if (!brush) return;
    HGDIOBJ old_brush = SelectObject(dc, brush), old_pen = SelectObject(dc, GetStockObject(NULL_PEN));
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, px(radius * 2), px(radius * 2));
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);
    DeleteObject(brush);
}

static void GdiRoundBorderAlpha(GdiRect r, int radius, GdiColor color, int opacity)
{
    if (r.w <= 0 || r.h <= 0) return;
    RECT rect = bounds(r);
    int base = GetRValue(UI_CARD) * (255 - opacity);
    HPEN pen = CreatePen(PS_SOLID, 1, RGB((GetRValue(color) * opacity + base) / 255,
                                         (GetGValue(color) * opacity + base) / 255,
                                         (GetBValue(color) * opacity + base) / 255));
    if (!pen) return;
    HGDIOBJ old_pen = SelectObject(dc, pen), old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, px(radius * 2), px(radius * 2));
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(pen);
}

static int utf16(const char *s, WCHAR *text)
{
    int count = MultiByteToWideChar(CP_UTF8, 0, s, -1, text, MAX_PATH);
    return count ? count - 1 : 0;
}

static void GdiTextT(int x, int y, const char *s, GdiColor color)
{
    WCHAR text[MAX_PATH];
    int count = utf16(s, text);
    SetTextColor(dc, color);
    TextOutW(dc, px(x), px(y), text, count);
}

static int GdiTextW(const char *s)
{
    WCHAR text[MAX_PATH];
    SIZE size = {0, 0};
    int count = utf16(s, text);
    GetTextExtentPoint32W(dc, text, count, &size);
    return logical(size.cx);
}

static void GdiTextCenter(int x, int y, int width, const char *s, GdiColor color)
{
    GdiTextT(x + (width - GdiTextW(s)) / 2, y, s, color);
}

typedef struct { int x, y; } GdiPoint;

static void GdiLine(GdiPoint start, GdiPoint end, int width, GdiColor color)
{
    int thickness = MulDiv(width, dpi, 96 * 16);
    HPEN pen = CreatePen(PS_SOLID, thickness > 0 ? thickness : 1, color);
    if (!pen) return;
    HGDIOBJ old = SelectObject(dc, pen);
    POINT line[] = {
        {MulDiv(start.x, dpi, 96 * 16), MulDiv(start.y, dpi, 96 * 16)},
        {MulDiv(end.x, dpi, 96 * 16), MulDiv(end.y, dpi, 96 * 16)},
    };
    Polyline(dc, line, 2);
    SelectObject(dc, old);
    DeleteObject(pen);
}
