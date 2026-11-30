/* Explorer owns the bitmap and renders it into its USER32 client surface. */
#include "wallpaper.h"
#include "preview.h"
#include "desktop_icons.h"
#include "../../../include/nova_wallpaper_theme.h"

#include <limits.h>
#include <stdint.h>

typedef struct GpImage GpImage;
typedef struct GpGraphics GpGraphics;
typedef struct GpBrush GpBrush;
typedef struct { INT X, Y; } GpPoint;
typedef struct { INT X, Y, Width, Height; } GpRect;
typedef struct {
    UINT32 GdiplusVersion;
    void *DebugEventCallback;
    BOOL SuppressBackgroundThread, SuppressExternalCodecs;
} GdiplusStartupInput;

#define GDIP __declspec(dllimport)
GDIP INT WINAPI GdiplusStartup(ULONG_PTR *, const GdiplusStartupInput *, void *);
GDIP void WINAPI GdiplusShutdown(ULONG_PTR);
GDIP INT WINAPI GdipLoadImageFromFile(const WCHAR *, GpImage **);
GDIP INT WINAPI GdipDisposeImage(GpImage *);
GDIP INT WINAPI GdipGetImageWidth(GpImage *, UINT *);
GDIP INT WINAPI GdipGetImageHeight(GpImage *, UINT *);
GDIP INT WINAPI GdipCreateFromHDC(HDC, GpGraphics **);
GDIP INT WINAPI GdipDeleteGraphics(GpGraphics *);
GDIP INT WINAPI GdipSetClipRectI(GpGraphics *, INT, INT, INT, INT, INT);
GDIP INT WINAPI GdipDrawImageRectI(GpGraphics *, GpImage *, INT, INT, INT, INT);
GDIP INT WINAPI GdipCreateSolidFill(DWORD, GpBrush **);
GDIP INT WINAPI GdipSetSolidFillColor(GpBrush *, DWORD);
GDIP INT WINAPI GdipCreateLineBrushFromRectI(const GpRect *, DWORD, DWORD, INT, INT, GpBrush **);
GDIP INT WINAPI GdipFillEllipseI(GpGraphics *, GpBrush *, INT, INT, INT, INT);
GDIP INT WINAPI GdipFillPolygonI(GpGraphics *, GpBrush *, const GpPoint *, INT, INT);
GDIP INT WINAPI GdipFillRectangleI(GpGraphics *, GpBrush *, INT, INT, INT, INT);
GDIP INT WINAPI GdipDeleteBrush(GpBrush *);

static const WCHAR default_wallpaper[] = L"C:\\Windows\\Web\\Wallpaper\\Aurora-Sunrise.png";

static ULONG_PTR g_gdiplus;
static GpImage *g_wallpaper;
static UINT g_width, g_height;
static unsigned g_theme = NOVA_WM_WALLPAPER_AURORA;

enum {
    WALLPAPER_MONITORS = 4,
    WALLPAPER_SURFACE_WIDTH = 2560,
    WALLPAPER_SURFACE_HEIGHT = 1600,
    WAVE_SAMPLE_STEP = 8,
    GDIP_CLIP_REPLACE = 0,
    GDIP_LINEAR_VERTICAL = 1,
    GDIP_WRAP_TILE = 0,
    GDIP_FILL_ALTERNATE = 0,
};

typedef struct {
    RECT bounds;
    RECT monitors[WALLPAPER_MONITORS];
    unsigned count;
    BOOL invalid;
} WallpaperLayout;

static WallpaperLayout g_layout;

static unsigned desktop_theme(void)
{
    char name[32] = {0};
    DWORD bytes = sizeof(name);
    if (RegGetValueA(HKEY_CURRENT_USER, "Software\\NovaOS\\Personalization", "Theme",
                     RRF_RT_REG_SZ, NULL, name, &bytes) == ERROR_SUCCESS) {
        name[sizeof(name) - 1] = '\0';
        for (unsigned theme = 0; theme < NOVA_WM_WALLPAPER_THEME_COUNT; ++theme)
            if (!lstrcmpiA(name, nova_wallpaper_themes[theme].name)) return theme;
    }
    return NOVA_WM_WALLPAPER_AURORA;
}

BOOL ExplorerWallpaperIsAurora(void)
{
    return g_theme == NOVA_WM_WALLPAPER_AURORA;
}

static GpImage *load_picture(const WCHAR *path, UINT *width, UINT *height)
{
    GpImage *image = NULL;
    if (GdipLoadImageFromFile(path, &image) != 0 || !image) return NULL;
    if (GdipGetImageWidth(image, width) != 0 || GdipGetImageHeight(image, height) != 0 ||
        !*width || !*height || *width > INT_MAX || *height > INT_MAX) {
        GdipDisposeImage(image);
        return NULL;
    }
    return image;
}

static GpImage *load_wallpaper(UINT *width, UINT *height)
{
    WCHAR path[MAX_PATH];
    DWORD bytes = sizeof(path);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"Wallpaper",
                     RRF_RT_REG_SZ, NULL, path, &bytes) == ERROR_SUCCESS &&
        (path[0] == L'C' || path[0] == L'c') && path[1] == L':' && path[2] == L'\\') {
        GpImage *image = load_picture(path, width, height);
        if (image) return image;
    }
    return load_picture(default_wallpaper, width, height);
}

static BOOL CALLBACK collect_monitor(HMONITOR monitor, HDC dc, LPRECT rect, LPARAM context)
{
    (void)dc;
    (void)rect;
    WallpaperLayout *layout = (WallpaperLayout *)context;
    MONITORINFO info = {.cbSize = sizeof(info)};
    if (layout->count == WALLPAPER_MONITORS || !GetMonitorInfoW(monitor, &info) ||
        IsRectEmpty(&info.rcMonitor)) {
        layout->invalid = TRUE;
        return FALSE;
    }
    if (layout->count) UnionRect(&layout->bounds, &layout->bounds, &info.rcMonitor);
    else layout->bounds = info.rcMonitor;
    layout->monitors[layout->count++] = info.rcMonitor;
    return TRUE;
}

static BOOL preview_layout(HWND desktop, WallpaperLayout *layout)
{
    /* Explorer's DPI-unaware HWND uses desktop-logical coordinates. USER
     * and the compositor scale its surface independently on each output. */
    HANDLE awareness = GetWindowDpiAwarenessContext(desktop);
    if (!AreDpiAwarenessContextsEqual(awareness, DPI_AWARENESS_CONTEXT_UNAWARE) ||
        !EnumDisplayMonitors(NULL, NULL, collect_monitor, (LPARAM)layout) ||
        layout->invalid || !layout->count)
        return FALSE;

    int64_t width = (int64_t)layout->bounds.right - layout->bounds.left;
    int64_t height = (int64_t)layout->bounds.bottom - layout->bounds.top;
    /* All monitors share one HWND's backing bitmap during the preview. */
    return width > 0 && width <= WALLPAPER_SURFACE_WIDTH &&
           height > 0 && height <= WALLPAPER_SURFACE_HEIGHT;
}

void ExplorerWallpaperRefresh(HWND desktop)
{
    WallpaperLayout layout = {0};
    if (ExplorerPreviewEnabled(L"ExplorerWallpaperPreview") && preview_layout(desktop, &layout)) {
        const RECT *bounds = &layout.bounds;
        int width = bounds->right - bounds->left, height = bounds->bottom - bounds->top;
        if (SetWindowPos(desktop, NULL, bounds->left, bounds->top, width, height,
                         SWP_NOACTIVATE | SWP_NOZORDER)) {
            if (!g_gdiplus) {
                GdiplusStartupInput input = {.GdiplusVersion = 1};
                if (GdiplusStartup(&g_gdiplus, &input, NULL) != 0) g_gdiplus = 0;
            }
            if (g_wallpaper) GdipDisposeImage(g_wallpaper);
            g_theme = desktop_theme();
            g_wallpaper = g_gdiplus && ExplorerWallpaperIsAurora() ?
                load_wallpaper(&g_width, &g_height) : NULL;
            g_layout = layout;
            ShowWindow(desktop, SW_SHOWNOACTIVATE);
            InvalidateRect(desktop, NULL, FALSE);
            return;
        }
    }
    if (IsWindowVisible(desktop)) ShowWindow(desktop, SW_HIDE);
    ExplorerWallpaperRelease();
}

typedef struct {
    GpGraphics *graphics;
    GpBrush *solid;
} WallpaperDrawing;

static DWORD argb(uint32_t color, unsigned opacity)
{
    return (opacity << 24) | (GetRValue(color) << 16) | (GetGValue(color) << 8) | GetBValue(color);
}

static void paint_gradient(void *context, NovaWallpaperRect r, uint32_t top, uint32_t bottom)
{
    WallpaperDrawing *draw = context;
    if (r.w <= 0 || r.h <= 0) return;

    GpRect bounds = {r.x, r.y, r.w, r.h};
    GpBrush *gradient = NULL;
    if (!GdipCreateLineBrushFromRectI(&bounds, argb(top, 255), argb(bottom, 255),
                                      GDIP_LINEAR_VERTICAL, GDIP_WRAP_TILE, &gradient)) {
        GdipFillRectangleI(draw->graphics, gradient, r.x, r.y, r.w, r.h);
        GdipDeleteBrush(gradient);
    }
}

static void paint_fill(void *context, NovaWallpaperRect r, uint32_t color, unsigned opacity)
{
    WallpaperDrawing *draw = context;
    GdipSetSolidFillColor(draw->solid, argb(color, opacity));
    GdipFillRectangleI(draw->graphics, draw->solid, r.x, r.y, r.w, r.h);
}

static void paint_circle(void *context, int cx, int cy, int radius, uint32_t color)
{
    WallpaperDrawing *draw = context;
    GdipSetSolidFillColor(draw->solid, argb(color, 255));
    GdipFillEllipseI(draw->graphics, draw->solid, cx - radius, cy - radius, radius * 2, radius * 2);
}

static BOOL paint_picture(GpGraphics *graphics, NovaWallpaperRect r)
{
    if (!g_wallpaper) return FALSE;
    int64_t width = r.w, height = r.h;
    if ((int64_t)g_width * r.h > (int64_t)g_height * r.w)
        width = (int64_t)g_width * r.h / g_height;
    else
        height = (int64_t)g_height * r.w / g_width;
    if (width > INT_MAX || height > INT_MAX) return FALSE;

    int dw = (int)width, dh = (int)height;
    return !GdipDrawImageRectI(graphics, g_wallpaper, r.x - (dw - r.w) / 2, r.y - (dh - r.h) / 2, dw, dh);
}

static void paint_waves(WallpaperDrawing *draw, NovaWallpaperRect r, int logical_left)
{
    const NovaWallpaperTheme *theme = &nova_wallpaper_themes[g_theme];
    paint_gradient(draw, r, theme->sky_top, theme->sky_mid);

    NovaWallpaperWaveBounds bounds = {r.w, r.h, r.y};
    GpPoint points[WALLPAPER_SURFACE_WIDTH / WAVE_SAMPLE_STEP + 4];
    for (unsigned layer = 0; layer < sizeof(theme->wave) / sizeof(theme->wave[0]); ++layer) {
        int count = 0;
        for (int x = 0; x < r.w; x += WAVE_SAMPLE_STEP)
            points[count++] = (GpPoint){r.x + x, NovaWallpaperWaveTop(bounds, layer, (logical_left + x) * 256) / 256};
        points[count++] = (GpPoint){r.x + r.w, NovaWallpaperWaveTop(bounds, layer, (logical_left + r.w) * 256) / 256};
        points[count++] = (GpPoint){r.x + r.w, r.y + r.h};
        points[count++] = (GpPoint){r.x, r.y + r.h};
        GdipSetSolidFillColor(draw->solid, argb(theme->wave[layer], 255));
        GdipFillPolygonI(draw->graphics, draw->solid, points, count, GDIP_FILL_ALTERNATE);
    }
}

static void paint_monitor(WallpaperDrawing *draw, RECT monitor, const RECT *dirty)
{
    int logical_left = monitor.left;
    OffsetRect(&monitor, -g_layout.bounds.left, -g_layout.bounds.top);
    RECT clip;
    if (!IntersectRect(&clip, &monitor, dirty) ||
        GdipSetClipRectI(draw->graphics, clip.left, clip.top, clip.right - clip.left,
                        clip.bottom - clip.top, GDIP_CLIP_REPLACE) != 0) return;

    NovaWallpaperRect r = {monitor.left, monitor.top, monitor.right - monitor.left, monitor.bottom - monitor.top};
    if (ExplorerWallpaperIsAurora()) {
        if (!paint_picture(draw->graphics, r)) {
            const NovaWallpaperDrawing recipe = {draw, paint_gradient, paint_fill, paint_circle};
            NovaWallpaperDrawAurora(r, &recipe);
        }
        paint_fill(draw, r, NOVA_WALLPAPER_AURORA_SHADE, NOVA_WALLPAPER_AURORA_SHADE_OPACITY);
    } else {
        paint_waves(draw, r, logical_left);
    }
}

BOOL ExplorerWallpaperPaint(HWND desktop)
{
    if (!g_layout.count) return FALSE;

    PAINTSTRUCT paint;
    HDC hdc = BeginPaint(desktop, &paint);
    if (!hdc) return FALSE;
    FillRect(hdc, &paint.rcPaint, (HBRUSH)GetStockObject(BLACK_BRUSH));
    WallpaperDrawing drawing = {0};
    if (g_gdiplus && !GdipCreateFromHDC(hdc, &drawing.graphics)) {
        if (!GdipCreateSolidFill(0, &drawing.solid)) {
            for (unsigned i = 0; i < g_layout.count; ++i)
                paint_monitor(&drawing, g_layout.monitors[i], &paint.rcPaint);
            GdipDeleteBrush(drawing.solid);
        }
        GdipDeleteGraphics(drawing.graphics);
    }
    ExplorerDesktopIconsPaint(desktop, hdc);
    EndPaint(desktop, &paint);
    return TRUE;
}

void ExplorerWallpaperRelease(void)
{
    if (g_wallpaper) GdipDisposeImage(g_wallpaper);
    g_wallpaper = NULL;
    g_layout.count = 0;
    if (g_gdiplus) GdiplusShutdown(g_gdiplus);
    g_gdiplus = 0;
}
