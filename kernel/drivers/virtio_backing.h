/* Lifetime of one owned RAM allocation, serialized by the driver lock. */
#pragma once
#include "virtio_gpu.h"

#define VGPU_RAM_BACKING_MAX_BYTES (64ULL * 1024 * 1024)

typedef struct {
    UINT64 generation;
    UINT32 readers;
    UINT32 writes[VGPU_MAX_DEVICES];
    UINT32 aliases[VGPU_MAX_DEVICES];
    bool detached;
} VgpuBackingLifetime;

static inline UINT64 vgpu_backing_next(UINT64 *sequence)
{
    return *sequence == UINT64_MAX ? 0 : ++*sequence;
}

static inline UINT64 vgpu_backing_bytes(int width, int height)
{
    if (width <= 0 || height <= 0) return 0;
    UINT64 bytes = (UINT64)width * height * sizeof(UINT32);
    return bytes <= VGPU_RAM_BACKING_MAX_BYTES ? bytes : 0;
}

static inline bool vgpu_backing_current(const VgpuBackingLifetime *backing, UINT64 binding,
                                       VgpuRamIdentity identity)
{
    return binding && binding == identity.binding && backing->generation == identity.allocation;
}

static inline bool vgpu_backing_ack(bool complete, bool wrapped, UINT64 sent, UINT64 received)
{
    return complete && !wrapped && sent && sent == received;
}

static inline bool vgpu_backing_pin(UINT32 *pins)
{
    if (*pins == UINT32_MAX) return false;
    ++*pins;
    return true;
}

static inline void vgpu_backing_unpin(UINT32 *pins)
{
    if (*pins) --*pins;
}

static inline void vgpu_backing_reply(VgpuBackingLifetime *backing, unsigned writer, bool verified)
{
    if (verified) vgpu_backing_unpin(&backing->writes[writer]);
}

static inline void vgpu_backing_reset(VgpuBackingLifetime *backing, unsigned writer, bool owner)
{
    backing->writes[writer] = 0;
    backing->aliases[writer] = 0;
    if (owner) backing->detached = true;
}

static inline bool vgpu_backing_writing(const VgpuBackingLifetime *backing)
{
    for (unsigned i = 0; i < VGPU_MAX_DEVICES; i++)
        if (backing->writes[i]) return true;
    return false;
}

static inline bool vgpu_backing_reclaimable(const VgpuBackingLifetime *backing)
{
    if (!backing->generation || !backing->detached || backing->readers ||
        vgpu_backing_writing(backing))
        return false;
    for (unsigned i = 0; i < VGPU_MAX_DEVICES; i++)
        if (backing->aliases[i]) return false;
    return true;
}
