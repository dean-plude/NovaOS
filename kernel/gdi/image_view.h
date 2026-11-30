/* Paint an already decoded straight-alpha image without an icon resolver. */
#pragma once

#include "gdi.h"

static inline GdiRect GdiImageFitRect(GdiRect box, int scale, int width, int height)
{
    /* Start at one image pixel per device pixel, then shrink to fit. */
    int w = (width + scale - 1) / scale, h = (height + scale - 1) / scale;
    if (w > box.w) { h = h * box.w / w; w = box.w; }
    if (h > box.h) { w = w * box.h / h; h = box.h; }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    return RECT(box.x + (box.w - w) / 2, box.y + (box.h - h) / 2, w, h);
}

static inline void GdiPaintImageFit(GdiRect box, const UINT32 *pixels, int width, int height)
{
    int scale = GdiScale();
    GdiRect r = GdiImageFitRect(box, scale, width, height);
    if (r.w * scale == width && r.h * scale == height)
        GdiDrawImageDevice(r.x, r.y, pixels, width, height);
    else
        GdiDrawImage(r, pixels, width, height);
}
