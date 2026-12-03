/* Driver-internal bookkeeping for scanout writes. All state is under g_lock. */
#pragma once
#include "virtio_gpu.h"

typedef struct {
    UINT64 epoch, issued, first_error, first_unverified;
    bool online, wire_wrapped;
} VgpuScanoutQueue;

typedef struct {
    UINT64 epoch, issue, fence;
} VgpuScanoutWrite;

static inline void vgpu_scanout_reset(VgpuScanoutQueue *queue)
{
    UINT64 epoch = queue->epoch;
    *queue = (VgpuScanoutQueue){ .epoch = epoch < UINT64_MAX ? epoch + 1 : epoch };
}

static inline void vgpu_scanout_online(VgpuScanoutQueue *queue)
{
    queue->online = queue->epoch && queue->epoch != UINT64_MAX;
}

static inline void vgpu_scanout_first(UINT64 *first, UINT64 issue)
{
    if (!*first || issue < *first) *first = issue;
}

static inline VgpuScanoutWrite vgpu_scanout_issue(VgpuScanoutQueue *queue, UINT64 fence)
{
    if (queue->issued < UINT64_MAX) queue->issued++;
    else vgpu_scanout_first(&queue->first_unverified, queue->issued);
    return (VgpuScanoutWrite){ queue->epoch, queue->issued, fence };
}

/* A producer which already submitted a prefix could not finish its batch. */
static inline void vgpu_scanout_partial(VgpuScanoutQueue *queue)
{
    if (queue->issued) vgpu_scanout_first(&queue->first_error, queue->issued);
}

static inline void vgpu_scanout_answer(VgpuScanoutQueue *queue, VgpuScanoutWrite *write,
                                       bool fenced, UINT64 fence, bool ok)
{
    if (!write->issue) return;
    if (write->epoch != queue->epoch) {
        *write = (VgpuScanoutWrite){0};
        return;
    }
    if (!fenced || !write->fence || write->fence != fence)
        vgpu_scanout_first(&queue->first_unverified, write->issue);
    else if (!ok)
        vgpu_scanout_first(&queue->first_error, write->issue);
    *write = (VgpuScanoutWrite){0};
}

static inline VgpuScanoutRetirement vgpu_scanout_state(const VgpuScanoutQueue *queue,
                                                       UINT64 epoch, UINT64 through, UINT64 oldest_pending)
{
    if (!queue->online || !epoch || epoch != queue->epoch || through > queue->issued)
        return VGPU_SCANOUT_INVALIDATED;
    if (through && (queue->wire_wrapped ||
        (queue->first_unverified && queue->first_unverified <= through)))
        return VGPU_SCANOUT_UNVERIFIED;
    if (oldest_pending && oldest_pending <= through)
        return VGPU_SCANOUT_PENDING;
    if (queue->first_error && queue->first_error <= through)
        return VGPU_SCANOUT_RETIRED_ERROR;
    return VGPU_SCANOUT_RETIRED_OK;
}
