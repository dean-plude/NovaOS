/* Driver-internal proof for one RAM binding across an acknowledged reset. */
#pragma once
#include "virtio_backing.h"
#include "virtio_scanout.h"

typedef struct {
    UINT64 allocation, binding, epoch, through;
    bool rebound;
} VgpuRamResetStamp;

/* Caller observed device status zero. An offline or already replaced
 * binding cannot establish which queue originally owned its work. */
static inline VgpuRamResetStamp vgpu_stamp_reset(const VgpuScanoutQueue *prior,
                                                 UINT64 allocation, UINT64 binding, UINT64 bind_epoch)
{
    if (!prior->online || !prior->epoch || bind_epoch != prior->epoch || !allocation || !binding)
        return (VgpuRamResetStamp){0};
    return (VgpuRamResetStamp){ allocation, binding, prior->epoch, prior->issued, false };
}

static inline bool vgpu_reset_releases(const VgpuRamResetStamp *stamp, VgpuRamIdentity old,
                                        const VgpuScanoutCheckpoint *checkpoint,
                                        VgpuRamIdentity live, UINT64 live_epoch,
                                        const VgpuBackingLifetime *lifetime)
{
    return stamp->rebound && old.allocation && old.binding && checkpoint->epoch &&
           old.device == checkpoint->device && live.device == old.device && live.output == old.output &&
           old.allocation == stamp->allocation && old.binding == stamp->binding &&
           checkpoint->epoch == stamp->epoch && checkpoint->through <= stamp->through &&
           live.allocation == old.allocation && live.binding > old.binding && live_epoch > stamp->epoch &&
           lifetime->readers && vgpu_backing_current(lifetime, live.binding, live) &&
           !vgpu_backing_writing(lifetime);
}
