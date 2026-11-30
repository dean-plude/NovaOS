/* Explorer owns the bitmap and renders it into its USER32 client surface. */
#include "wallpaper.h"
#include "desktop_icons.h"

#include <limits.h>
#include <stdint.h>

typedef struct GpImage GpImage;
typedef struct GpGraphics GpGraphics;
typedef struct GpBrush GpBrush;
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
GDIP INT WINAPI GdipFillRectangleI(GpGraphics *, GpBrush *, INT, INT, INT, INT);
GDIP INT WINAPI GdipDeleteBrush(GpBrush *);

static const WCHAR personalization[] = L"Software\\NovaOS\\Personalization";
static const WCHAR default_wallpaper[] = L"C:\\Windows\\Web\\Wallpaper\\Aurora-Sunrise.png";

static ULONG_PTR g_gdiplus;
static GpImage *g_wallpaper;
static UINT g_width, g_height;

enum {
    WALLPAPER_MONITORS = 4,
    WALLPAPER_SURFACE_WIDTH = 2560,
    WALLPAPER_SURFACE_HEIGHT = 1600,
    GDIP_CLIP_REPLACE = 0,
};

typedef struct {
    RECT bounds;
    RECT monitors[WALLPAPER_MONITORS];
    unsigned count;
    BOOL invalid;
} WallpaperLayout;

static WallpaperLayout g_layout;

static BOOL preview_enabled(void)
{
    DWORD enabled = 0, bytes = sizeof(enabled);
    if (RegGetValueW(HKEY_CURRENT_USER, personalization, L"ExplorerWallpaperPreview",
                     RRF_RT_REG_DWORD, NULL, &enabled, &bytes) != ERROR_SUCCESS || enabled != 1)
        return FALSE;

    WCHAR theme[32];
    bytes = sizeof(theme);
    LSTATUS result = RegGetValueW(HKEY_CURRENT_USER, personalization, L"Theme",
                                 RRF_RT_REG_SZ, NULL, theme, &bytes);
    return result == ERROR_FILE_NOT_FOUND ||
           (result == ERROR_SUCCESS && !lstrcmpiW(theme, L"Aurora"));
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
    if (preview_enabled() && preview_layout(desktop, &layout)) {
        const RECT *bounds = &layout.bounds;
        int width = bounds->right - bounds->left, height = bounds->bottom - bounds->top;
        if (!g_gdiplus) {
            GdiplusStartupInput input = {.GdiplusVersion = 1};
            if (GdiplusStartup(&g_gdiplus, &input, NULL) != 0) return;
        }
        UINT picture_width, picture_height;
        GpImage *image = load_wallpaper(&picture_width, &picture_height);
        if (image && SetWindowPos(desktop, NULL, bounds->left, bounds->top,
                                  width, height, SWP_NOACTIVATE | SWP_NOZORDER)) {
            if (g_wallpaper) GdipDisposeImage(g_wallpaper);
            g_wallpaper = image;
            g_width = picture_width;
            g_height = picture_height;
            g_layout = layout;
            ShowWindow(desktop, SW_SHOWNOACTIVATE);
            InvalidateRect(desktop, NULL, FALSE);
            return;
        }
        if (image) GdipDisposeImage(image);
    }
    if (IsWindowVisible(desktop)) ShowWindow(desktop, SW_HIDE);
    ExplorerWallpaperRelease();
}

static void paint_monitor(GpGraphics *graphics, GpBrush *shade, RECT monitor, const RECT *dirty)
{
    RECT clip;
    if (!IntersectRect(&clip, &monitor, dirty)) return;

    int width = monitor.right - monitor.left, height = monitor.bottom - monitor.top;
    int64_t drawn_width = width, drawn_height = height;
    /* WallpaperPaintCover's centered cover geometry in the monitor's own bounds. */
    if ((int64_t)g_width * height > (int64_t)g_height * width)
        drawn_width = (int64_t)g_width * height / g_height;
    else
        drawn_height = (int64_t)g_height * width / g_width;
    if (drawn_width > INT_MAX || drawn_height > INT_MAX) return;

    if (GdipSetClipRectI(graphics, clip.left, clip.top, clip.right - clip.left,
                        clip.bottom - clip.top, GDIP_CLIP_REPLACE) != 0)
        return;
    int dw = (int)drawn_width, dh = (int)drawn_height;
    GdipDrawImageRectI(graphics, g_wallpaper, monitor.left - (dw - width) / 2,
                       monitor.top - (dh - height) / 2, dw, dh);
    if (shade) GdipFillRectangleI(graphics, shade, monitor.left, monitor.top, width, height);
}

BOOL ExplorerWallpaperPaint(HWND desktop)
{
    if (!g_wallpaper) return FALSE;

    PAINTSTRUCT paint;
    HDC hdc = BeginPaint(desktop, &paint);
    if (!hdc) return FALSE;
    FillRect(hdc, &paint.rcPaint, (HBRUSH)GetStockObject(BLACK_BRUSH));
    GpGraphics *graphics = NULL;
    if (GdipCreateFromHDC(hdc, &graphics) == 0) {
        GpBrush *shade = NULL;
        /* Existing Aurora overlay, straight-alpha ARGB. */
        GdipCreateSolidFill(0x30070b18, &shade);
        for (unsigned i = 0; i < g_layout.count; ++i) {
            RECT monitor = g_layout.monitors[i];
            OffsetRect(&monitor, -g_layout.bounds.left, -g_layout.bounds.top);
            paint_monitor(graphics, shade, monitor, &paint.rcPaint);
        }
        if (shade) GdipDeleteBrush(shade);
        GdipDeleteGraphics(graphics);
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
