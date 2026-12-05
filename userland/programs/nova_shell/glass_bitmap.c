#include "glass_bitmap.h"
#include "../../../kernel/gdi/raster.h"
#include "../../../include/nova_shell_glass_view.h"

void NovaShellGlassOnBitmap(void *pixels, int stride, int width, int height,
                            int x, int y, int w, int h, int radius)
{
    /* A DPI-unaware desktop paints into a logical COLORREF USER surface. */
    GdiRenderTarget target = {
        .base = pixels, .stride = stride, .x1 = width, .y1 = height,
        .scale = 1, .screen_w = width, .screen_h = height, .bgr = false,
    };
    GdiRasterSetTarget(&target);
    PaintThemedShellGlass(RECT(x, y, w, h), radius);
    GdiRasterSetTarget(NULL);
}
