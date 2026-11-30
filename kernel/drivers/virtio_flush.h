/* Owned 2D RAM upload. The driver serializes transitions under g_lock. */
#pragma once
#include "virtio_backing.h"

typedef enum {
    VGPU_UPLOAD_IDLE,
    VGPU_UPLOAD_QUEUED,
    VGPU_UPLOAD_TRANSFER,
    VGPU_UPLOAD_FLUSH_READY,
    VGPU_UPLOAD_FLUSH,
    VGPU_UPLOAD_OK,
    VGPU_UPLOAD_ERROR,
    VGPU_UPLOAD_UNKNOWN,
} VgpuUploadPhase;

static inline bool vgpu_upload_in_flight(VgpuUploadPhase phase)
{
    return phase >= VGPU_UPLOAD_QUEUED && phase <= VGPU_UPLOAD_FLUSH;
}

static inline VgpuUploadPhase vgpu_upload_answer(VgpuUploadPhase phase, bool verified,
                                                 bool success, bool error)
{
    if (phase != VGPU_UPLOAD_TRANSFER && phase != VGPU_UPLOAD_FLUSH) return phase;
    if (!verified || (!success && !error)) return VGPU_UPLOAD_UNKNOWN;
    if (error) return VGPU_UPLOAD_ERROR;
    return phase == VGPU_UPLOAD_TRANSFER ? VGPU_UPLOAD_FLUSH_READY : VGPU_UPLOAD_OK;
}

static inline bool vgpu_upload_holds_ram(VgpuUploadPhase phase)
{
    return vgpu_upload_in_flight(phase) || phase == VGPU_UPLOAD_UNKNOWN;
}
