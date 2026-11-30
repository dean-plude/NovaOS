/* The software composition order, shared by desktop renderers. */
#include "scene.h"

WmDrawResult WmDrawScene(const GdiRect *damage, WmLayerFn background,
                        WmDrawWindowsFn windows, WmLayerFn overlay)
{
    if (!GdiSetBounds(damage)) return WM_DRAW_OFFSCREEN;

    if (!GdiCacheRestore()) {
        if (damage) return WM_DRAW_RETRY_FULL;
        if (background) {
            background();
            GdiCacheSave();
        }
    }

    windows(damage != NULL);

    GdiResetClip();
    if (overlay) overlay();

    if (damage && GdiBoundsSpoiled()) return WM_DRAW_RETRY_FULL;
    return WM_DRAW_READY;
}
