#include <assert.h>
#include "../../include/nova_wm_surface.h"
#include "../../include/nova_wm_scene.h"

int main(void)
{
    const NovaWmSurfaceDesc desc = {
        .generation = 0x100000001ULL, .id = 17, .format = NOVA_WM_SURFACE_COLORREF,
        .x = -80, .y = -40, .width = 128, .height = 32,
        .scale = 2, .stride_bytes = 1104,
        .source_x = 12, .source_y = 2, .content_serial = 1,
    };
    NovaWmSurfaceSlice s = { .width = 256, .height = 64 };
    assert(NovaWmSurfaceSliceFits(&desc, &s, NOVA_WM_SURFACE_COPY_MAX));
    assert(!NovaWmSurfaceSliceFits(&desc, &s, NOVA_WM_SURFACE_COPY_MAX - 1));

    s = (NovaWmSurfaceSlice){ .x = 255, .y = 63, .width = 1, .height = 1 };
    assert(NovaWmSurfaceSliceFits(&desc, &s, 4));
    s.width++;
    assert(!NovaWmSurfaceSliceFits(&desc, &s, 8));
    s = (NovaWmSurfaceSlice){ .width = 256, .height = 65 };
    assert(!NovaWmSurfaceSliceFits(&desc, &s, 256 * 65 * 4));
    s = (NovaWmSurfaceSlice){ .x = UINT32_MAX, .width = 2, .height = 1 };
    assert(!NovaWmSurfaceSliceFits(&desc, &s, 8));
    s = (NovaWmSurfaceSlice){ .width = 1, .height = 0 };
    assert(!NovaWmSurfaceSliceFits(&desc, &s, 0));

    s = (NovaWmSurfaceSlice){ .width = 1, .height = 1 };
    NovaWmSurfaceDesc changed = desc;
    changed.stride_bytes = 1024;
    assert(!NovaWmSurfaceSliceFits(&changed, &s, 4));
    changed.stride_bytes = desc.stride_bytes + 1;
    assert(!NovaWmSurfaceSliceFits(&changed, &s, 4));
    changed = desc;
    changed.width = UINT32_MAX;
    assert(!NovaWmSurfaceSliceFits(&changed, &s, 4));
    changed = desc;
    changed.source_y = UINT32_MAX;
    assert(!NovaWmSurfaceSliceFits(&changed, &s, 4));
    changed = desc;
    changed.scale = 0;
    assert(!NovaWmSurfaceSliceFits(&changed, &s, 4));
    changed = desc;
    changed.generation = 0;
    assert(!NovaWmSurfaceSliceFits(&changed, &s, 4));
    changed = desc;
    changed.content_serial = 0;
    assert(!NovaWmSurfaceSliceFits(&changed, &s, 4));
    changed = desc;
    changed.content_serial++;
    assert(NovaWmSurfaceSliceFits(&changed, &s, 4));
    changed = desc;
    changed.width = changed.height = 0;
    changed.source_x = changed.source_y = 0;
    assert(!NovaWmSurfaceSliceFits(&changed, &s, 4));
    assert(!NovaWmSurfaceSliceFits(&changed, &(NovaWmSurfaceSlice){0}, 0));

    changed = desc;
    changed.height = 33;
    s = (NovaWmSurfaceSlice){ .width = 256, .height = 65 };
    assert(!NovaWmSurfaceSliceFits(&changed, &s, 256 * 65 * 4));
    return 0;
}
