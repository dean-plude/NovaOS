#include "client_surface.h"

UINT64 WmPaintClientSurface(const WmClientSurface *surface, UINT32 *rows, size_t capacity,
                            WmReadClientPixels read_pixels, void *context)
{
    GdiRect cr = surface->destination;
    int k = surface->scale, sx = surface->src_x, sy = surface->src_y;
    int w = cr.w < surface->client_w - sx ? cr.w : surface->client_w - sx;
    int h = cr.h < surface->client_h - sy ? cr.h : surface->client_h - sy;
    if ((w + sx) * k > surface->bitmap_w) w = surface->bitmap_w / k - sx;
    if ((h + sy) * k > surface->bitmap_h) h = surface->bitmap_h / k - sy;

    /* Read only what the clip lets through in a partial frame. */
    GdiRect c = GdiClipRect();
    int x0 = c.x - cr.x, x1 = c.x + c.w - cr.x, y0 = c.y - cr.y, y1 = c.y + c.h - cr.y;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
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
