#include "client_surface.h"

GdiRect WmClientSurfaceExtent(const WmClientSurface *surface)
{
    GdiRect r = surface->destination;
    int sx = surface->src_x, sy = surface->src_y, k = surface->scale;
    int w = MIN(surface->client_w, surface->bitmap_w / k) - sx;
    int h = MIN(surface->client_h, surface->bitmap_h / k) - sy;
    r.w = MIN(r.w, w);
    r.h = MIN(r.h, h);
    if (r.w <= 0 || r.h <= 0) r.w = r.h = 0;
    return r;
}

UINT64 WmPaintClientSurface(const WmClientSurface *surface, UINT32 *rows, size_t capacity,
                            WmReadClientPixels read_pixels, void *context)
{
    GdiRect cr = WmClientSurfaceExtent(surface);
    if (!cr.w) return 0;
    int k = surface->scale, sx = surface->src_x, sy = surface->src_y;

    /* Read only what the clip lets through in a partial frame. */
    GdiRect c = GdiClipRect();
    int x0 = c.x - cr.x, x1 = c.x + c.w - cr.x, y0 = c.y - cr.y, y1 = c.y + c.h - cr.y;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > cr.w) x1 = cr.w;
    if (y1 > cr.h) y1 = cr.h;
    int n = x1 - x0;
    if (n <= 0 || (size_t)n * k * k > capacity) return 0;

    int line_pixels = n * k;
    UINT64 painted = 0;
    for (int y = y0; y < y1; y++) {
        for (int j = 0; j < k; j++) {
            UINT64 offset = (((UINT64)y + sy) * k + j) * surface->stride + ((UINT64)sx + x0) * k;
            if (!read_pixels(context, offset, rows + j * line_pixels, line_pixels)) return painted;
        }
        /* One logical row at a time, including at a negative desktop origin. */
        GdiBlitBGRAScaled(RECT(cr.x + x0, cr.y + y, n, 1), rows, line_pixels, k);
        painted += (UINT64)line_pixels * k * sizeof(*rows);
    }
    return painted;
}
