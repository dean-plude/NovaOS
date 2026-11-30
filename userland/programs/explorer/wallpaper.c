/* Explorer owns the bitmap and renders it into its USER32 client surface. */
#include "wallpaper.h"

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
GDIP INT WINAPI GdipDrawImageRectI(GpGraphics *, GpImage *, INT, INT, INT, INT);
GDIP INT WINAPI GdipCreateSolidFill(DWORD, GpBrush **);
GDIP INT WINAPI GdipFillRectangleI(GpGraphics *, GpBrush *, INT, INT, INT, INT);
GDIP INT WINAPI GdipDeleteBrush(GpBrush *);

static const WCHAR personalization[] = L"Software\\NovaOS\\Personalization";
static const WCHAR default_wallpaper[] = L"C:\\Windows\\Web\\Wallpaper\\Aurora-Sunrise.png";

static ULONG_PTR g_gdiplus;
static GpImage *g_wallpaper;
static UINT g_width, g_height;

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

static BOOL preview_dimensions(int *width, int *height)
{
    if (GetSystemMetrics(SM_CMONITORS) != 1) return FALSE;
    *width = GetSystemMetrics(SM_CXSCREEN);
    *height = GetSystemMetrics(SM_CYSCREEN);
    /* The desktop preview uses one HWND. The GUI broker caps each backing
     * surface at 2560x1600 device pixels. */
    HDC screen = GetDC(NULL);
    if (!screen) return FALSE;
    int device_width = GetDeviceCaps(screen, HORZRES);
    int device_height = GetDeviceCaps(screen, VERTRES);
    ReleaseDC(NULL, screen);
    return *width > 0 && *height > 0 && *width <= 2560 && *height <= 1600 &&
           device_width > 0 && device_height > 0 && device_width <= 2560 && device_height <= 1600;
}

void ExplorerWallpaperRefresh(HWND desktop)
{
    int width, height;
    if (preview_enabled() && preview_dimensions(&width, &height)) {
        if (!g_gdiplus) {
            GdiplusStartupInput input = {.GdiplusVersion = 1};
            if (GdiplusStartup(&g_gdiplus, &input, NULL) != 0) return;
        }
        UINT picture_width, picture_height;
        GpImage *image = load_wallpaper(&picture_width, &picture_height);
        if (image && SetWindowPos(desktop, NULL, 0, 0, width, height, SWP_NOACTIVATE | SWP_NOZORDER)) {
            if (g_wallpaper) GdipDisposeImage(g_wallpaper);
            g_wallpaper = image;
            g_width = picture_width;
            g_height = picture_height;
            ShowWindow(desktop, SW_SHOWNOACTIVATE);
            InvalidateRect(desktop, NULL, FALSE);
            return;
        }
        if (image) GdipDisposeImage(image);
    }
    if (IsWindowVisible(desktop)) ShowWindow(desktop, SW_HIDE);
    ExplorerWallpaperRelease();
}

BOOL ExplorerWallpaperPaint(HWND desktop)
{
    if (!g_wallpaper) return FALSE;

    PAINTSTRUCT paint;
    HDC hdc = BeginPaint(desktop, &paint);
    if (!hdc) return FALSE;
    RECT client;
    if (GetClientRect(desktop, &client) && client.right > 0 && client.bottom > 0) {
        int width = client.right, height = client.bottom;
        int64_t drawn_width = width, drawn_height = height;
        /* WallpaperPaintCover's centered cover geometry in logical units. */
        if ((int64_t)g_width * height > (int64_t)g_height * width)
            drawn_width = (int64_t)g_width * height / g_height;
        else
            drawn_height = (int64_t)g_height * width / g_width;

        FillRect(hdc, &client, (HBRUSH)GetStockObject(BLACK_BRUSH));
        GpGraphics *graphics = NULL;
        if (drawn_width <= INT_MAX && drawn_height <= INT_MAX &&
            GdipCreateFromHDC(hdc, &graphics) == 0) {
            int dw = (int)drawn_width, dh = (int)drawn_height;
            GdipDrawImageRectI(graphics, g_wallpaper, -(dw - width) / 2, -(dh - height) / 2, dw, dh);
            GpBrush *shade = NULL;
            /* Existing Aurora overlay, straight-alpha ARGB. */
            if (GdipCreateSolidFill(0x30070b18, &shade) == 0) {
                GdipFillRectangleI(graphics, shade, 0, 0, width, height);
                GdipDeleteBrush(shade);
            }
            GdipDeleteGraphics(graphics);
        }
    }
    EndPaint(desktop, &paint);
    return TRUE;
}

void ExplorerWallpaperRelease(void)
{
    if (g_wallpaper) GdipDisposeImage(g_wallpaper);
    g_wallpaper = NULL;
    if (g_gdiplus) GdiplusShutdown(g_gdiplus);
    g_gdiplus = 0;
}
