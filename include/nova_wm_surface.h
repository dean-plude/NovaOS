/* Private description of a client bitmap exposed to the desktop compositor. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NOVA_WM_SURFACE_COLORREF 1
#define NOVA_WM_SURFACE_COPY_MAX (64u * 1024u)

typedef struct NovaWmSurfaceDesc {
    uint64_t generation;                 /* lifetime of the GUI bitmap and its scale */
    uint32_t id, format;
    int32_t  x, y;                       /* destination in desktop logical pixels */
    uint32_t width, height;               /* logical pixels, both zero for a frame with no client pixels */
    uint32_t scale;                      /* bitmap pixels per logical pixel */
    uint32_t stride_bytes;               /* producer bitmap pitch */
    uint32_t source_x, source_y;          /* origin in producer bitmap pixels */
    uint64_t content_serial;              /* published pixel content within this backing generation */
} NovaWmSurfaceDesc;

/* A rectangle in bitmap pixels relative to the exposed origin. Copies return
 * tightly packed COLORREF rows regardless of the producer's stride. */
typedef struct NovaWmSurfaceSlice {
    uint32_t x, y, width, height;
} NovaWmSurfaceSlice;

_Static_assert(sizeof(NovaWmSurfaceDesc) == 56, "WM surface descriptor ABI");
_Static_assert(offsetof(NovaWmSurfaceDesc, source_x) == 40, "WM surface origin ABI");
_Static_assert(offsetof(NovaWmSurfaceDesc, content_serial) == 48, "WM surface content serial ABI");
_Static_assert(sizeof(NovaWmSurfaceSlice) == 16, "WM surface slice ABI");

static inline bool NovaWmSurfaceSliceFits(const NovaWmSurfaceDesc *desc,
                                         const NovaWmSurfaceSlice *slice, size_t bytes)
{
    uint32_t scale = desc->scale;
    if (!desc->id || !desc->generation || !desc->content_serial || desc->format != NOVA_WM_SURFACE_COLORREF ||
        (scale != 1 && scale != 2) || desc->width > UINT32_MAX / scale ||
        desc->height > UINT32_MAX / scale || (desc->stride_bytes & 3u))
        return false;
    uint32_t width = desc->width * scale, height = desc->height * scale;
    uint32_t pitch = desc->stride_bytes / 4;
    if (desc->source_x > pitch || width > pitch - desc->source_x ||
        height > UINT32_MAX - desc->source_y ||
        slice->x > width || slice->width > width - slice->x ||
        slice->y > height || slice->height > height - slice->y ||
        !slice->width || !slice->height || slice->width > NOVA_WM_SURFACE_COPY_MAX / 4)
        return false;
    uint32_t row_bytes = slice->width * 4;
    return slice->height <= NOVA_WM_SURFACE_COPY_MAX / row_bytes &&
           bytes == (size_t)row_bytes * slice->height;
}
