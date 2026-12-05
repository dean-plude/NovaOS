/* Explorer paints each monitor into its own USER32 desktop window. */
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
    WALLPAPER_SECONDARIES = WALLPAPER_MONITORS - 1,
    WALLPAPER_DEVICE_NAME = sizeof(((MONITORINFOEXW *)0)->szDevice) / sizeof(WCHAR),
    GDIP_CLIP_REPLACE = 0,
    GDIP_LINEAR_VERTICAL = 1,
    GDIP_WRAP_TILE = 0,
    GDIP_FILL_ALTERNATE = 0,
};

typedef struct {
    RECT bounds;
    WCHAR device[WALLPAPER_DEVICE_NAME];
    BOOL primary;
} WallpaperMonitor;

typedef struct {
    WallpaperMonitor monitors[WALLPAPER_MONITORS];
    unsigned count;
} WallpaperLayout;

typedef struct {
    HWND window;
    WCHAR device[WALLPAPER_DEVICE_NAME];
} WallpaperOutput;

static const WCHAR wallpaper_class[] = L"NovaExplorerWallpaper";
static HWND g_primary;
static WallpaperOutput g_outputs[WALLPAPER_SECONDARIES];
static ATOM g_class;

static BOOL paint_desktop(HWND window, BOOL primary);

static LRESULT CALLBACK secondary_proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_PAINT && paint_desktop(window, FALSE)) return 0;
    if (message == WM_CONTEXTMENU && g_primary)
        return SendMessageW(g_primary, WM_CONTEXTMENU, (WPARAM)window, lp);
    if (message == WM_CLOSE) return 0;
    return DefWindowProcW(window, message, wp, lp);
}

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
    if (layout->count == WALLPAPER_MONITORS) return FALSE;
    MONITORINFOEXW info = {.cbSize = sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info) || IsRectEmpty(&info.rcMonitor)) return TRUE;

    WallpaperMonitor *output = &layout->monitors[layout->count++];
    output->bounds = info.rcMonitor;
    output->primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
    lstrcpyW(output->device, info.szDevice);
    return TRUE;
}

static BOOL output_fits(const RECT *bounds)
{
    int64_t width = (int64_t)bounds->right - bounds->left;
    int64_t height = (int64_t)bounds->bottom - bounds->top;
    /* This is the USER backing-store limit for one HWND. */
    return width > 0 && width <= WALLPAPER_SURFACE_WIDTH &&
           height > 0 && height <= WALLPAPER_SURFACE_HEIGHT;
}

static const WallpaperMonitor *primary_output(const WallpaperLayout *layout)
{
    for (unsigned i = 0; i < layout->count; ++i) {
        const WallpaperMonitor *monitor = &layout->monitors[i];
        if (monitor->primary && output_fits(&monitor->bounds)) return monitor;
    }
    return NULL;
}

static WallpaperOutput *find_output(LPCWSTR device)
{
    for (unsigned i = 0; i < WALLPAPER_SECONDARIES; ++i)
        if (g_outputs[i].window && !lstrcmpiW(g_outputs[i].device, device)) return &g_outputs[i];
    return NULL;
}

static void destroy_output(WallpaperOutput *output)
{
    HWND window = output->window;
    *output = (WallpaperOutput){0};
    if (window) DestroyWindow(window);
}

static HWND create_output(const RECT *bounds)
{
    HINSTANCE instance = GetModuleHandleW(NULL);
    if (!g_class) {
        WNDCLASSW cls = {
            .lpfnWndProc = secondary_proc, .hInstance = instance, .lpszClassName = wallpaper_class,
        };
        g_class = RegisterClassW(&cls);
        if (!g_class) return NULL;
    }
    HWND window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wallpaper_class, NULL,
                                  WS_POPUP, bounds->left, bounds->top,
                                  bounds->right - bounds->left, bounds->bottom - bounds->top,
                                  NULL, NULL, instance, NULL);
    if (window && !RegisterDesktopWindow(window)) {
        DestroyWindow(window);
        return NULL;
    }
    return window;
}

static BOOL place_output(HWND window, const RECT *bounds)
{
    RECT current;
    if (GetWindowRect(window, &current) && EqualRect(&current, bounds)) return TRUE;
    return SetWindowPos(window, NULL, bounds->left, bounds->top,
                        bounds->right - bounds->left, bounds->bottom - bounds->top,
                        SWP_NOACTIVATE | SWP_NOZORDER);
}

static void refresh_secondaries(const WallpaperLayout *layout)
{
    for (unsigned i = 0; i < WALLPAPER_SECONDARIES; ++i) {
        WallpaperOutput *output = &g_outputs[i];
        if (!output->window) continue;
        BOOL keep = FALSE;
        for (unsigned j = 0; j < layout->count; ++j) {
            const WallpaperMonitor *monitor = &layout->monitors[j];
            if (!monitor->primary && output_fits(&monitor->bounds) &&
                !lstrcmpiW(monitor->device, output->device)) keep = TRUE;
        }
        if (!keep || !IsWindow(output->window)) destroy_output(output);
    }

    for (unsigned i = 0; i < layout->count; ++i) {
        const WallpaperMonitor *monitor = &layout->monitors[i];
        if (monitor->primary || !output_fits(&monitor->bounds)) continue;
        WallpaperOutput *output = find_output(monitor->device);
        if (output) {
            if (!place_output(output->window, &monitor->bounds)) {
                destroy_output(output);
                continue;
            }
        } else {
            for (unsigned slot = 0; slot < WALLPAPER_SECONDARIES; ++slot)
                if (!g_outputs[slot].window) { output = &g_outputs[slot]; break; }
            if (!output) continue;
            output->window = create_output(&monitor->bounds);
            if (!output->window) continue;
            lstrcpyW(output->device, monitor->device);
        }
        if (!IsWindowVisible(output->window)) ShowWindow(output->window, SW_SHOWNOACTIVATE);
        InvalidateRect(output->window, NULL, FALSE);
    }
}

void ExplorerWallpaperRefresh(HWND desktop)
{
    WallpaperLayout layout = {0};
    const WallpaperMonitor *primary = NULL;
    HANDLE awareness = GetWindowDpiAwarenessContext(desktop);
    if (ExplorerPreviewEnabled(L"ExplorerWallpaperPreview") &&
        AreDpiAwarenessContextsEqual(awareness, DPI_AWARENESS_CONTEXT_UNAWARE) &&
        EnumDisplayMonitors(NULL, NULL, collect_monitor, (LPARAM)&layout))
        primary = primary_output(&layout);

    if (!primary || !place_output(desktop, &primary->bounds)) {
        if (IsWindowVisible(desktop)) ShowWindow(desktop, SW_HIDE);
        ExplorerWallpaperRelease();
        return;
    }

    if (!g_gdiplus) {
        GdiplusStartupInput input = {.GdiplusVersion = 1};
        if (GdiplusStartup(&g_gdiplus, &input, NULL) != 0) g_gdiplus = 0;
    }
    if (g_wallpaper) GdipDisposeImage(g_wallpaper);
    g_theme = desktop_theme();
    g_wallpaper = g_gdiplus && ExplorerWallpaperIsAurora() ?
        load_wallpaper(&g_width, &g_height) : NULL;
    g_primary = desktop;
    if (!IsWindowVisible(desktop)) ShowWindow(desktop, SW_SHOWNOACTIVATE);
    InvalidateRect(desktop, NULL, FALSE);
    refresh_secondaries(&layout);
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
    int step = WAVE_SAMPLE_STEP;
    if (r.w > WALLPAPER_SURFACE_WIDTH)
        step = (r.w - 1) / (WALLPAPER_SURFACE_WIDTH / WAVE_SAMPLE_STEP) + 1;
    for (unsigned layer = 0; layer < sizeof(theme->wave) / sizeof(theme->wave[0]); ++layer) {
        int count = 0;
        for (int x = 0; x < r.w; x += step)
            points[count++] = (GpPoint){r.x + x, NovaWallpaperWaveTop(bounds, layer, (logical_left + x) * 256) / 256};
        points[count++] = (GpPoint){r.x + r.w, NovaWallpaperWaveTop(bounds, layer, (logical_left + r.w) * 256) / 256};
        points[count++] = (GpPoint){r.x + r.w, r.y + r.h};
        points[count++] = (GpPoint){r.x, r.y + r.h};
        GdipSetSolidFillColor(draw->solid, argb(theme->wave[layer], 255));
        GdipFillPolygonI(draw->graphics, draw->solid, points, count, GDIP_FILL_ALTERNATE);
    }
}

static void paint_monitor(WallpaperDrawing *draw, const RECT *client, const RECT *dirty, int logical_left)
{
    RECT clip;
    if (!IntersectRect(&clip, client, dirty) ||
        GdipSetClipRectI(draw->graphics, clip.left, clip.top, clip.right - clip.left,
                        clip.bottom - clip.top, GDIP_CLIP_REPLACE) != 0) return;

    NovaWallpaperRect r = {client->left, client->top, client->right - client->left, client->bottom - client->top};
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

static BOOL paint_desktop(HWND window, BOOL primary)
{
    /* Restore clean wallpaper around every panel before sampling the blur.
     * Undamaged pixels in the USER buffer still contain the previous glass. */
    if (primary && NovaWorkspaceUsesGlass(window) && GetUpdateRect(window, NULL, FALSE))
        InvalidateRect(window, NULL, FALSE);
    PAINTSTRUCT paint;
    HDC hdc = BeginPaint(window, &paint);
    if (!hdc) return FALSE;
    FillRect(hdc, &paint.rcPaint, (HBRUSH)GetStockObject(BLACK_BRUSH));

    RECT client;
    POINT origin = {0};
    WallpaperDrawing drawing = {0};
    if (g_gdiplus && GetClientRect(window, &client) &&
        ClientToScreen(window, &origin) && !GdipCreateFromHDC(hdc, &drawing.graphics)) {
        if (!GdipCreateSolidFill(0, &drawing.solid)) {
            paint_monitor(&drawing, &client, &paint.rcPaint, origin.x);
            GdipDeleteBrush(drawing.solid);
        }
        GdipDeleteGraphics(drawing.graphics);
    }
    if (primary) ExplorerDesktopIconsPaint(window, hdc);
    EndPaint(window, &paint);
    return TRUE;
}

BOOL ExplorerWallpaperPaint(HWND desktop)
{
    return desktop == g_primary && paint_desktop(desktop, TRUE);
}

void ExplorerWallpaperRelease(void)
{
    g_primary = NULL;
    for (unsigned i = 0; i < WALLPAPER_SECONDARIES; ++i) destroy_output(&g_outputs[i]);
    if (g_wallpaper) GdipDisposeImage(g_wallpaper);
    g_wallpaper = NULL;
    if (g_gdiplus) GdiplusShutdown(g_gdiplus);
    g_gdiplus = 0;
}
