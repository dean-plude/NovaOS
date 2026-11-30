/* Completion states for an owned RAM scanout's 3D resource alias. */
#pragma once
#include "virtio_backing.h"

typedef enum {
    VGPU_ALIAS_FREE,
    VGPU_ALIAS_NEW,
    VGPU_ALIAS_CREATING,
    VGPU_ALIAS_CONTEXT,
    VGPU_ALIAS_BINDING,
    VGPU_ALIAS_READY,
    VGPU_ALIAS_ATTACHING,
    VGPU_ALIAS_ATTACHED,
    VGPU_ALIAS_DETACHING,
    VGPU_ALIAS_DETACHED,
    VGPU_ALIAS_UNREFING,
    VGPU_ALIAS_QUARANTINED,
} VgpuAliasPhase;

typedef struct {
    UINT64 serial, epoch, fence;
    unsigned index;
} VgpuAliasRequest;

typedef enum {
    VGPU_ALIAS_IDLE,
    VGPU_ALIAS_CREATE,
    VGPU_ALIAS_DROP_UNUSED,
    VGPU_ALIAS_BIND,
    VGPU_ALIAS_ATTACH,
    VGPU_ALIAS_DETACH,
    VGPU_ALIAS_UNREF,
} VgpuAliasAction;

static inline VgpuAliasAction vgpu_alias_action(VgpuAliasPhase phase, bool current, bool drained)
{
    switch (phase) {
    case VGPU_ALIAS_NEW: return current ? VGPU_ALIAS_CREATE : VGPU_ALIAS_DROP_UNUSED;
    case VGPU_ALIAS_CONTEXT: return current ? VGPU_ALIAS_BIND : VGPU_ALIAS_UNREF;
    case VGPU_ALIAS_READY: return current ? VGPU_ALIAS_ATTACH : VGPU_ALIAS_UNREF;
    case VGPU_ALIAS_ATTACHED: return !current && drained ? VGPU_ALIAS_DETACH : VGPU_ALIAS_IDLE;
    case VGPU_ALIAS_DETACHED: return VGPU_ALIAS_UNREF;
    default: return VGPU_ALIAS_IDLE;
    }
}

static inline VgpuAliasPhase vgpu_alias_answer(VgpuAliasPhase phase, VgpuAliasRequest request,
                                               UINT64 serial, UINT64 epoch, bool confirmed)
{
    if (request.serial != serial || request.epoch != epoch) return phase;
    if (!confirmed) return VGPU_ALIAS_QUARANTINED;
    switch (phase) {
    case VGPU_ALIAS_CREATING: return VGPU_ALIAS_CONTEXT;
    case VGPU_ALIAS_BINDING: return VGPU_ALIAS_READY;
    case VGPU_ALIAS_ATTACHING: return VGPU_ALIAS_ATTACHED;
    case VGPU_ALIAS_DETACHING: return VGPU_ALIAS_DETACHED;
    case VGPU_ALIAS_UNREFING: return VGPU_ALIAS_FREE;
    default: return phase;
    }
}
