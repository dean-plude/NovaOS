/* Ordinary desktop wallpaper and the logical rectangles it fills. */
#pragma once

#include "nova_wm_scene_frames.h"
#include "nova_wm_target.h"
#include "nova_wm_wallpaper.h"

#define NOVA_WM_BACKDROP_MAX_HEADS 4

typedef struct NovaWmBackdropPaint {
    NovaWmWallpaperPaint wallpaper;
    uint32_t count, scale;
    NovaWmSceneRect heads[NOVA_WM_BACKDROP_MAX_HEADS];
} NovaWmBackdropPaint;

_Static_assert(sizeof(NovaWmBackdropPaint) == 104, "WM backdrop paint ABI");

/* Each logical head maps to an in-bounds region of the unified raster.
 * Non-overlapping heads may leave unscanned gaps in the raster. */
static inline int NovaWmBackdropFits(const NovaWmBackdropPaint *paint,
                                    const NovaWmTargetMode *mode)
{
    if (!paint->count || paint->count > NOVA_WM_BACKDROP_MAX_HEADS ||
        paint->scale != mode->scale || (paint->scale != 1 && paint->scale != 2) ||
        !mode->width || !mode->height || mode->width > 32768 || mode->height > 32768 ||
        paint->heads[0].x || paint->heads[0].y)
        return 0;

    int64_t right = (int64_t)mode->x + mode->width;
    int64_t bottom = (int64_t)mode->y + mode->height;
    int64_t min_x = right, min_y = bottom, max_x = mode->x, max_y = mode->y;
    for (uint32_t i = 0; i < paint->count; ++i) {
        const NovaWmSceneRect *h = &paint->heads[i];
        int64_t x = (int64_t)h->x * paint->scale, y = (int64_t)h->y * paint->scale;
        int64_t x1 = x + (int64_t)h->w * paint->scale, y1 = y + (int64_t)h->h * paint->scale;
        if (h->w <= 0 || h->h <= 0 || x < mode->x || y < mode->y || x1 > right || y1 > bottom)
            return 0;
        for (uint32_t j = 0; j < i; ++j) {
            const NovaWmSceneRect *p = &paint->heads[j];
            if ((int64_t)h->x < (int64_t)p->x + p->w && (int64_t)p->x < (int64_t)h->x + h->w &&
                (int64_t)h->y < (int64_t)p->y + p->h && (int64_t)p->y < (int64_t)h->y + h->h)
                return 0;
        }
        if (x < min_x) min_x = x;
        if (y < min_y) min_y = y;
        if (x1 > max_x) max_x = x1;
        if (y1 > max_y) max_y = y1;
    }
    return min_x == mode->x && min_y == mode->y && max_x == right && max_y == bottom;
}
