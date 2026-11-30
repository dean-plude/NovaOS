/* Draw kernel-issued USER surfaces and compositor-owned system frames. */
#include "surface_frame.h"
#include "theme_frame.h"
#include "../../../include/nova_wm.h"

__declspec(dllimport) long __stdcall NtNovaWmCtl(const NovaWmRequest *, unsigned long,
                                                void *, unsigned long);

#define ST_INVALID_DEVICE_STATE ((long)0xC0000184u)

static UINT32 pixels[NOVA_WM_SURFACE_COPY_MAX / sizeof(UINT32)];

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

static long paint_client(uint64_t epoch, const NovaWmSurfaceDesc *surface)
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
    for (int y = top; y < bottom;) {
        int count = bottom - y;
        if ((unsigned)count > rows) count = rows;
        r.slice.y = (y - surface->y) * scale;
        r.slice.height = count * scale;
        unsigned bytes = row_bytes * r.slice.height;
        if (!NovaWmSurfaceSliceFits(surface, &r.slice, bytes))
            return ST_INVALID_DEVICE_STATE;
        long status = NtNovaWmCtl(&r.header, sizeof(r), pixels, bytes);
        if (status) return status;
        if (scale == GdiScale() || scale > 1 || y >= 0) {
            GdiBlitBGRAScaled(RECT(left, y, right - left, count), pixels, width, scale);
        } else {
            /* Preserve logical-row clipping when scaling a 1x source
             * on a 2x target with a negative virtual origin. */
            for (int row = 0; row < count; ++row)
                GdiBlitBGRAScaled(RECT(left, y + row, right - left, 1),
                                pixels + (size_t)row * width, width, scale);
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

    NovaWmDrawFrame(decorations, client, draw_surface_icon, &icon);
    GdiSetClip(client);
    long status = paint_client(epoch, surface);
    GdiResetClip();
    return status;
}
