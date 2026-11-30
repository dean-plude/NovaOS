#include "render.h"

#include <stdlib.h>
#include "../../../kernel/gdi/memory.h"
#include "../../../kernel/gdi/raster.h"

void *GdiAlloc(size_t size)     { return malloc(size); }
void *GdiAllocZero(size_t size) { return calloc(1, size); }
void  GdiFree(void *memory)    { free(memory); }

void NovaWmPaintTestFrame(uint32_t *pixels)
{
    const int size = NOVA_WM_DISPLAY_SIDE, half = size / 2;
    GdiRenderTarget target = {
        .base = pixels, .stride = size,
        .x1 = size, .y1 = size,
        .scale = 1, .screen_w = size, .screen_h = size,
    };
    GdiRasterSetTarget(&target);
    GdiFillRect(RECT(0,    0,    half, half), GDI_C(255,   0,   0));
    GdiFillRect(RECT(half, 0,    half, half), GDI_C(  0, 255,   0));
    GdiFillRect(RECT(0,    half, half, half), GDI_C(  0,   0, 255));
    GdiFillRect(RECT(half, half, half, half), GDI_WHITE);
    GdiRasterSetTarget(NULL);
}
