#pragma once

#include "../../../include/nova_wm_scene_frames.h"
#include "../../../kernel/wm/frame.h"

void NovaWmPaintDecorations(const NovaWmSceneFrame *snapshot, WmDrawFrameIcon icon, void *context);
/* Called on the compositor thread with the damage clip set. The broker
 * validates the generation and ownership of each canonical surface. */
long NovaWmPaintSurfaceFrame(uint64_t epoch, NovaWmSceneFrame *snapshot);
