/* An owned direct job advances only on the exact positive prior fence. */
#pragma once
#include "virtio_gpu.h"

typedef enum {
    VGPU_DIRECT_IDLE,
    VGPU_DIRECT_DRAW_READY,
    VGPU_DIRECT_DRAW,
    VGPU_DIRECT_WRITE_READY,
    VGPU_DIRECT_WRITE,
    VGPU_DIRECT_OK,
    VGPU_DIRECT_ERROR,
    VGPU_DIRECT_UNKNOWN,
} VgpuDirectPhase;

static inline VgpuDirectPhase vgpu_direct_answer(VgpuDirectPhase phase, bool verified,
                                                  bool success, bool error)
{
    if (phase != VGPU_DIRECT_DRAW && phase != VGPU_DIRECT_WRITE)
        return phase;
    if (!verified || (!success && !error)) return VGPU_DIRECT_UNKNOWN;
    if (error) return VGPU_DIRECT_ERROR;
    return phase == VGPU_DIRECT_DRAW ? VGPU_DIRECT_WRITE_READY : VGPU_DIRECT_OK;
}
