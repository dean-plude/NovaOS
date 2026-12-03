/* Draw the ordered desktop layers into the current GDI target. */
#pragma once

#include "../gdi/gdi.h"

typedef void (*WmLayerFn)(void);
typedef void (*WmDrawWindowsFn)(bool partial);

typedef enum {
    WM_DRAW_OFFSCREEN,
    WM_DRAW_RETRY_FULL,
    WM_DRAW_READY
} WmDrawResult;

/* NULL damage requests a full redraw. The windows callback receives the
 * frame clip and draws windows and the snap preview in display order. */
WmDrawResult WmDrawScene(const GdiRect *damage, WmLayerFn background,
                        WmDrawWindowsFn windows, WmLayerFn overlay);
