/* Draw kernel-issued USER surfaces and compositor-owned system frames. */
#include "surface_frame.h"
#include "theme_frame.h"
#include "../../../include/nova_wm.h"
#include <string.h>

/* Keep Win32's windows.h out of the compositor: it conflicts with the
 * kernel ABI typedefs already pulled in by the GDI headers. */
typedef void *GlassThemeHandle;
__declspec(dllimport) unsigned long long __stdcall NovaThemeGeneration(void);
__declspec(dllimport) GlassThemeHandle __stdcall OpenThemeDataForDpi(
    void *, const unsigned short *, unsigned int);
__declspec(dllimport) long __stdcall CloseThemeData(GlassThemeHandle);
__declspec(dllimport) unsigned long __stdcall GetThemeSysColor(GlassThemeHandle, int);

#define COLOR_3DFACE 15
#define COLOR_3DSHADOW 16

__declspec(dllimport) long __stdcall NtNovaWmCtl(const NovaWmRequest *, unsigned long,
                                                void *, unsigned long);

#define ST_INVALID_DEVICE_STATE ((long)0xC0000184u)

static UINT32 pixels[NOVA_WM_SURFACE_COPY_MAX / sizeof(UINT32)];
static GlassThemeHandle glass_theme;
static ULONGLONG glass_theme_generation = ~(ULONGLONG)0;

#define SHELL_GLASS_KEY 0x00FF00FFu

static bool shell_glass_surface(const WmFrame *frame)
{
    return frame->title && (!strcmp(frame->title, "Dock") ||
                            !strcmp(frame->title, "System Tray"));
}

static void paint_shell_glass(GdiRect frame)
{
    unsigned long long generation = NovaThemeGeneration();
    if (generation != glass_theme_generation) {
        if (glass_theme) CloseThemeData(glass_theme);
        glass_theme = OpenThemeDataForDpi(NULL, L"WINDOW", 96 * GdiScale());
        glass_theme_generation = generation;
    }
    GdiColor tint = glass_theme ? (GdiColor)GetThemeSysColor(glass_theme, COLOR_3DFACE) : GDI_C(28, 28, 32);
    GdiColor edge = glass_theme ? (GdiColor)GetThemeSysColor(glass_theme, COLOR_3DSHADOW) : GDI_C(255, 255, 255);
    GdiDropShadowAround(RECT(frame.x, frame.y + 3, frame.w, frame.h), 16, 10, 52,
                        RECT(0, 0, 0, 0), 16);
    GdiBackdrop(frame, 16, 20, tint, 194);
    GdiRoundBorderAlpha(frame, 16, edge, 80);
}

static int lower_corner_inset(int radius, int y, int bottom)
{
    int from_bottom = bottom - y - 1;
    if (from_bottom < 0 || from_bottom >= radius) return 0;
    int dy = radius - from_bottom - 1;
    int remain = radius * radius - dy * dy;
    int inside = radius;
    while (inside * inside > remain) --inside;
    while ((inside + 1) * (inside + 1) <= remain) ++inside;
    return radius - inside;
}

static NovaWmRequest header(unsigned operation, uint64_t epoch, unsigned size)
{
    return (NovaWmRequest){
        .size = size, .operation = operation, .version = NOVA_WM_PROTOCOL_VERSION, .epoch = epoch,
    };
}

static bool draw_surface_icon(void *context, int x, int y, int size)
{
    const NovaWmFrameIcon *icon = context;
    if (icon->kind == NOVA_WM_SCENE_ICON_ARGB) {
        int side = NOVA_WM_SCENE_ICON_SIDE * icon->scale;
        GdiDrawImageDevice(x, y, pixels, side, side);
        return true;
    }
    if (icon->kind == NOVA_WM_SCENE_ICON_TILE) {
        WmDrawProgramIconTile(x, y, size, icon->tint);
        return true;
    }
    return false;
}

static long paint_client(uint64_t epoch, const WmFrame *decorations,
                         const NovaWmSurfaceDesc *surface, bool glass)
{
    if (!surface->width || !surface->height) return 0;

    GdiRect clip = GdiClipRect();
    int left = clip.x > surface->x ? clip.x : surface->x;
    int top = clip.y > surface->y ? clip.y : surface->y;
    int right = clip.x + clip.w, bottom = clip.y + clip.h;
    int64_t surface_right = (int64_t)surface->x + surface->width;
    int64_t surface_bottom = (int64_t)surface->y + surface->height;
    if (surface_right < right) right = (int)surface_right;
    if (surface_bottom < bottom) bottom = (int)surface_bottom;
    if (left >= right || top >= bottom) return 0;

    unsigned scale = surface->scale;
    if (scale != 1 && scale != 2) return ST_INVALID_DEVICE_STATE;
    unsigned width = (right - left) * scale;
    unsigned row_bytes = width * sizeof(UINT32);
    unsigned rows = NOVA_WM_SURFACE_COPY_MAX / row_bytes / scale;
    if (!rows) return ST_INVALID_DEVICE_STATE;

    NovaWmCopySurfaceRequest r = {
        .header = header(NOVA_WM_COPY_SURFACE, epoch, sizeof(r)),
        .expected = *surface,
        .slice = {.x = (left - surface->x) * scale, .width = width},
    };
    const WmFrameMetrics *metrics = &decorations->metrics;
    int radius = decorations->maximized || decorations->popup ? 0 : metrics->corner_radius;
    if (radius > 32) radius = 32;
    int frame_bottom = decorations->rect.y + decorations->rect.h;
    for (int y = top; y < bottom;) {
        int count = bottom - y;
        if ((unsigned)count > rows) count = rows;
        int row_left = left, row_right = right;
        if (radius && y + count > frame_bottom - radius) count = 1;
        if (radius && y >= frame_bottom - radius) {
            int inset = lower_corner_inset(radius, y, frame_bottom);
            int min_x = decorations->rect.x + inset;
            int max_x = decorations->rect.x + decorations->rect.w - inset;
            if (row_left < min_x) row_left = min_x;
            if (row_right > max_x) row_right = max_x;
        }
        if (row_left >= row_right) { y += count; continue; }
        r.slice.x = (row_left - surface->x) * scale;
        r.slice.y = (y - surface->y) * scale;
        r.slice.width = (row_right - row_left) * scale;
        r.slice.height = count * scale;
        unsigned bytes = r.slice.width * sizeof(UINT32) * r.slice.height;
        if (!NovaWmSurfaceSliceFits(surface, &r.slice, bytes))
            return ST_INVALID_DEVICE_STATE;
        long status = NtNovaWmCtl(&r.header, sizeof(r), pixels, bytes);
        if (status) return status;
        unsigned source_width = r.slice.width;
        if (scale == GdiScale() || scale > 1 || y >= 0) {
            if (glass) GdiBlitBGRAScaledKeyed(RECT(row_left, y, row_right - row_left, count),
                                              pixels, source_width, scale, SHELL_GLASS_KEY);
            else GdiBlitBGRAScaled(RECT(row_left, y, row_right - row_left, count), pixels, source_width, scale);
        } else {
            /* Preserve logical-row clipping when scaling a 1x source
             * on a 2x target with a negative virtual origin. */
            for (int row = 0; row < count; ++row)
                if (glass) GdiBlitBGRAScaledKeyed(RECT(row_left, y + row, row_right - row_left, 1),
                                                  pixels + (size_t)row * source_width, source_width,
                                                  scale, SHELL_GLASS_KEY);
                else GdiBlitBGRAScaled(RECT(row_left, y + row, row_right - row_left, 1),
                                       pixels + (size_t)row * source_width, source_width, scale);
        }
        y += count;
    }
    return 0;
}

long NovaWmPaintSurfaceFrame(uint64_t epoch, const WmFrame *decorations, GdiRect client,
                            const NovaWmSurfaceDesc *surface, NovaWmFrameIcon icon)
{
    GdiRect frame = decorations->rect;
    if (!GdiInClip(RECT(frame.x - 24, frame.y - 24, frame.w + 48, frame.h + 48)))
        return 0;

    if (icon.kind == NOVA_WM_SCENE_ICON_ARGB) {
        unsigned scale = icon.scale;
        if (!scale || scale > NOVA_WM_SCENE_ICON_SCALE_MAX)
            return ST_INVALID_DEVICE_STATE;
        unsigned side = NOVA_WM_SCENE_ICON_SIDE * scale;
        NovaWmCopySurfaceRequest request = {
            .header = header(NOVA_WM_SCENE_ICON, epoch, sizeof(request)),
            .expected = *surface,
            .slice = {.width = side, .height = side},
        };
        long status = NtNovaWmCtl(&request.header, sizeof(request), pixels, side * side * sizeof(UINT32));
        if (status) return status;
    }

    bool glass = shell_glass_surface(decorations);
    if (glass) paint_shell_glass(frame);
    else NovaWmDrawFrame(decorations, client, draw_surface_icon, &icon);
    GdiSetClip(client);
    long status = paint_client(epoch, decorations, surface, glass);
    GdiResetClip();
    return status;
}
