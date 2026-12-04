/* Draw the existing stock artwork into a canonical GDI+ bitmap. */
#include "icon_set.h"
#include <stdbool.h>
#include "../../../include/nova_wm_icon.h"

typedef struct GpBitmap GpBitmap;
typedef struct GpGraphics GpGraphics;
typedef struct GpBrush GpBrush;
typedef struct GpPen GpPen;
typedef struct GpPath GpPath;
typedef struct GpFontFamily GpFontFamily;
typedef struct GpFont GpFont;
typedef struct GpStringFormat GpStringFormat;
typedef struct { float x, y; } GpPointF;
typedef struct { float x, y, w, h; } GpRectF;

typedef struct {
    UINT32 version;
    void *debug_callback;
    BOOL suppress_threads, suppress_codecs;
} IconGdiplusStartupInput;

#define GDIP __declspec(dllimport) INT WINAPI
GDIP GdiplusStartup(ULONG_PTR *, const IconGdiplusStartupInput *, void *);
__declspec(dllimport) void WINAPI GdiplusShutdown(ULONG_PTR);
GDIP GdipCreateBitmapFromScan0(INT, INT, INT, INT, BYTE *, GpBitmap **);
GDIP GdipGetImageGraphicsContext(GpBitmap *, GpGraphics **);
GDIP GdipCreateHICONFromBitmap(GpBitmap *, HICON *);
GDIP GdipDisposeImage(GpBitmap *);
GDIP GdipDeleteGraphics(GpGraphics *);
GDIP GdipCreatePen1(DWORD, float, INT, GpPen **);
GDIP GdipSetPenColor(GpPen *, DWORD);
GDIP GdipSetPenWidth(GpPen *, float);
GDIP GdipSetPenStartCap(GpPen *, INT);
GDIP GdipSetPenEndCap(GpPen *, INT);
GDIP GdipDeletePen(GpPen *);
GDIP GdipDrawLine(GpGraphics *, GpPen *, float, float, float, float);
GDIP GdipCreatePath(INT, GpPath **);
GDIP GdipAddPathArcI(GpPath *, INT, INT, INT, INT, float, float);
GDIP GdipClosePathFigure(GpPath *);
GDIP GdipDeletePath(GpPath *);
GDIP GdipFillPath(GpGraphics *, GpBrush *, GpPath *);
GDIP GdipCreateSolidFill(DWORD, GpBrush **);
GDIP GdipSetSolidFillColor(GpBrush *, DWORD);
GDIP GdipCreateLineBrushFromRectI(const void *, DWORD, DWORD, INT, INT, GpBrush **);
GDIP GdipFillEllipseI(GpGraphics *, GpBrush *, INT, INT, INT, INT);
GDIP GdipFillRectangleI(GpGraphics *, GpBrush *, INT, INT, INT, INT);
GDIP GdipFillPolygon(GpGraphics *, GpBrush *, const GpPointF *, INT, INT);
GDIP GdipDeleteBrush(GpBrush *);
GDIP GdipGetGenericFontFamilySansSerif(GpFontFamily **);
GDIP GdipCreateFont(const GpFontFamily *, float, INT, INT, GpFont **);
GDIP GdipDeleteFontFamily(GpFontFamily *);
GDIP GdipDeleteFont(GpFont *);
GDIP GdipCreateStringFormat(INT, LANGID, GpStringFormat **);
GDIP GdipSetStringFormatAlign(GpStringFormat *, INT);
GDIP GdipDeleteStringFormat(GpStringFormat *);
GDIP GdipDrawString(GpGraphics *, const WCHAR *, INT, const GpFont *, const GpRectF *,
                    const GpStringFormat *, GpBrush *);
#undef GDIP

typedef COLORREF GdiColor;
typedef struct { int x, y; } GdiPoint;
typedef struct { int x, y, w, h; } GdiRect;
#define RECT(x, y, w, h) ((GdiRect){(x), (y), (w), (h)})
#define GDI_C RGB
#define GDI_WHITE RGB(255, 255, 255)
#define GDI_BLACK RGB(0, 0, 0)
#define GDI_TRANSPARENT 0
#define GDI_FONT_H 16

enum { UNIT_PIXEL = 2, CAP_ROUND = 2, ALIGN_CENTER = 1, LINEAR_VERTICAL = 1,
       WRAP_TILE = 0, FILL_ALTERNATE = 0, PIXEL_FORMAT_32BPP_ARGB = 0x0026200a };

static GpGraphics *graphics;
static GpPen *pen;
static GpBrush *solid;

static DWORD argb(GdiColor color)
{
    return 0xff000000u | (GetRValue(color) << 16) | (GetGValue(color) << 8) | GetBValue(color);
}

static GdiColor GdiLerp(GdiColor a, GdiColor b, int t)
{
    return RGB((GetRValue(a) * (256 - t) + GetRValue(b) * t) >> 8,
               (GetGValue(a) * (256 - t) + GetGValue(b) * t) >> 8,
               (GetBValue(a) * (256 - t) + GetBValue(b) * t) >> 8);
}

static void GdiLine(GdiPoint a, GdiPoint b, int width, GdiColor color)
{
    GdipSetPenColor(pen, argb(color));
    GdipSetPenWidth(pen, width / 16.0f);
    GdipDrawLine(graphics, pen, a.x / 16.0f, a.y / 16.0f, b.x / 16.0f, b.y / 16.0f);
}

static void fill_round(GdiRect r, int radius, GpBrush *brush)
{
    if (r.w <= 0 || r.h <= 0) return;
    int d = radius * 2;
    if (d > r.w) d = r.w;
    if (d > r.h) d = r.h;
    if (d <= 0) {
        GdipFillRectangleI(graphics, brush, r.x, r.y, r.w, r.h);
        return;
    }
    GpPath *path;
    if (GdipCreatePath(FILL_ALTERNATE, &path) != 0) return;
    if (GdipAddPathArcI(path, r.x + r.w - d, r.y, d, d, 270, 90) == 0 &&
        GdipAddPathArcI(path, r.x + r.w - d, r.y + r.h - d, d, d, 0, 90) == 0 &&
        GdipAddPathArcI(path, r.x, r.y + r.h - d, d, d, 90, 90) == 0 &&
        GdipAddPathArcI(path, r.x, r.y, d, d, 180, 90) == 0 &&
        GdipClosePathFigure(path) == 0)
        GdipFillPath(graphics, brush, path);
    GdipDeletePath(path);
}

static void GdiRoundGradV(GdiRect r, int radius, GdiColor top, GdiColor bottom)
{
    GpBrush *gradient;
    if (r.w <= 0 || r.h <= 0 ||
        GdipCreateLineBrushFromRectI(&r, argb(top), argb(bottom), LINEAR_VERTICAL, WRAP_TILE, &gradient) != 0)
        return;
    fill_round(r, radius, gradient);
    GdipDeleteBrush(gradient);
}

static void GdiRoundRect(GdiRect r, int radius, GdiColor color, GdiColor outside)
{
    (void)outside;
    GdipSetSolidFillColor(solid, argb(color));
    fill_round(r, radius, solid);
}

static void GdiFillRect(GdiRect r, GdiColor color)
{
    GdipSetSolidFillColor(solid, argb(color));
    GdipFillRectangleI(graphics, solid, r.x, r.y, r.w, r.h);
}

static void GdiFillCircle(int x, int y, int radius, GdiColor color)
{
    if (radius <= 0) return;
    GdipSetSolidFillColor(solid, argb(color));
    GdipFillEllipseI(graphics, solid, x - radius, y - radius, radius * 2, radius * 2);
}

static void GdiFillPolygon(const GdiPoint *p, int count, GdiColor color)
{
    GpPointF points[8];
    if (count <= 0 || count > (int)ARRAYSIZE(points)) return;
    for (int i = 0; i < count; ++i) points[i] = (GpPointF){p[i].x / 16.0f, p[i].y / 16.0f};
    GdipSetSolidFillColor(solid, argb(color));
    GdipFillPolygon(graphics, solid, points, count, FILL_ALTERNATE);
}

static void GdiTextCenter(int x, int y, int width, const char *text, GdiColor color)
{
    WCHAR label[8];
    if (!MultiByteToWideChar(CP_UTF8, 0, text, -1, label, ARRAYSIZE(label))) return;
    GpFontFamily *family;
    if (GdipGetGenericFontFamilySansSerif(&family) != 0) return;
    GpFont *font = NULL;
    GpStringFormat *format = NULL;
    if (GdipCreateFont(family, GDI_FONT_H - 2, 0, UNIT_PIXEL, &font) == 0 &&
        GdipCreateStringFormat(0, 0, &format) == 0) {
        GdipSetStringFormatAlign(format, ALIGN_CENTER);
        GdipSetSolidFillColor(solid, argb(color));
        const GpRectF layout = {(float)x, (float)y, (float)width, GDI_FONT_H + 4};
        GdipDrawString(graphics, label, -1, font, &layout, format, solid);
    }
    if (format) GdipDeleteStringFormat(format);
    if (font) GdipDeleteFont(font);
    GdipDeleteFontFamily(family);
}

#define NOVA_GLYPH_WIN32
#include "../../../include/nova_icon_glyph_view.h"
#include "../../../include/nova_icon_file_browser_points.h"

static void AppDrawGlyph(Glyph g, int x, int y, int s, GdiColor c)
{
    switch (g) {
#include "../../../include/nova_icon_file_browser_glyphs.inc"
    default: break;
    }
}

#include "../calendar/calendar_icon.inc"
#include "../../../include/nova_icon_stock_art.inc"

static const struct {
    LPCWSTR name;
    unsigned kind, id;
} stock_icons[] = {
    {L"terminal.ico", NOVA_WM_ICON_APP, APP_TERMINAL},
    {L"file-explorer.ico", NOVA_WM_ICON_APP, APP_EXPLORER},
    {L"notepad.ico", NOVA_WM_ICON_APP, APP_NOTEPAD},
    {L"settings.ico", NOVA_WM_ICON_APP, APP_SETTINGS},
    {L"calendar.ico", NOVA_WM_ICON_APP, APP_CALENDAR},
    {L"web.ico", NOVA_WM_ICON_APP, APP_FIREFOX},
    {L"app-store.ico", NOVA_WM_ICON_APP, APP_STORE},
    {L"photos.ico", NOVA_WM_ICON_APP, APP_PHOTOS},
    {L"install-novaos.ico", NOVA_WM_ICON_APP, APP_SETUP},
    {L"welcome.ico", NOVA_WM_ICON_APP, APP_WELCOME},
    {L"folder.ico", NOVA_WM_ICON_FOLDER, FOLDER_PLAIN},
    {L"folder-documents.ico", NOVA_WM_ICON_FOLDER, FOLDER_DOCUMENTS},
    {L"folder-downloads.ico", NOVA_WM_ICON_FOLDER, FOLDER_DOWNLOADS},
    {L"folder-pictures.ico", NOVA_WM_ICON_FOLDER, FOLDER_PICTURES},
    {L"folder-projects.ico", NOVA_WM_ICON_FOLDER, FOLDER_PROJECTS},
    {L"file.ico", NOVA_WM_ICON_FILE, 0},
    {L"this-pc.ico", NOVA_WM_ICON_PC, 0},
};

/* Settings and Explorer request stock icons on their own UI threads. */
HICON ShellIconSetBuiltin(LPCWSTR name, int size)
{
    if (size <= 0 || size > 256) return NULL;
    unsigned i = 0;
    while (i < ARRAYSIZE(stock_icons) && lstrcmpiW(name, stock_icons[i].name)) ++i;
    if (i == ARRAYSIZE(stock_icons)) return NULL;

    const IconGdiplusStartupInput startup = {.version = 1};
    ULONG_PTR token;
    if (GdiplusStartup(&token, &startup, NULL) != 0) return NULL;
    GpBitmap *bitmap = NULL;
    HICON icon = NULL;
    if (GdipCreateBitmapFromScan0(size, size, 0, PIXEL_FORMAT_32BPP_ARGB, NULL, &bitmap) == 0 &&
        GdipGetImageGraphicsContext(bitmap, &graphics) == 0 &&
        GdipCreatePen1(0xffffffffu, 1, UNIT_PIXEL, &pen) == 0 &&
        GdipCreateSolidFill(0xffffffffu, &solid) == 0) {
        GdipSetPenStartCap(pen, CAP_ROUND);
        GdipSetPenEndCap(pen, CAP_ROUND);
        unsigned id = stock_icons[i].id;
        switch (stock_icons[i].kind) {
        case NOVA_WM_ICON_APP: {
            NovaWmIconPaint app = {.app_id = id};
            paint_builtin(&app, 0, 0, size);
            break;
        }
        case NOVA_WM_ICON_FOLDER: paint_folder((FolderKind)id, 0, 0, size); break;
        case NOVA_WM_ICON_FILE: paint_file(0, 0, size); break;
        case NOVA_WM_ICON_PC: paint_pc(0, 0, size); break;
        }
        GdipCreateHICONFromBitmap(bitmap, &icon);
    }
    if (solid) GdipDeleteBrush(solid);
    if (pen) GdipDeletePen(pen);
    if (graphics) GdipDeleteGraphics(graphics);
    if (bitmap) GdipDisposeImage(bitmap);
    solid = NULL;
    pen = NULL;
    graphics = NULL;
    GdiplusShutdown(token);
    return icon;
}
