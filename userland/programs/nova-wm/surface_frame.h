#pragma once

#include "../../../include/nova_wm_surface.h"
#include "../../../kernel/wm/frame.h"

typedef struct {
    uint32_t kind, scale;
    GdiColor tint;
} NovaWmFrameIcon;

/* Called on the compositor thread with the damage clip set. The broker
 * validates the generation and ownership of each canonical surface. */
long NovaWmPaintSurfaceFrame(uint64_t epoch, const WmFrame *decorations, GdiRect client,
                            const NovaWmSurfaceDesc *surface, NovaWmFrameIcon icon);
