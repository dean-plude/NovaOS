#pragma once

#include "../include/types.h"
#include "dxgk.h"

/* Opaque pin for a device's native allocation. A kernel DMA producer keeps
 * the pin until retirement. If reset could not stop DMA, release with safe
 * false to quarantine the VRAM range and its native allocation. */
typedef struct DxgkAlloc DxgkLegacyPin;

void DxgkRenderUnpinLegacyAllocation(DxgkLegacyPin *pin, bool safe);


typedef enum {
    DXGK_LEGACY_CPU_READBACK,
    DXGK_LEGACY_CPU_WRITEBACK,
    DXGK_LEGACY_CPU_CANCEL,
} DxgkLegacyCpuOp;

/* Legacy CPU locks expose owned system pages. Copy from/to VRAM only
 * while the allocation is idle. No-op on modern render adapters. */
NT_STATUS DxgkRenderLegacyCpuAccess(UINT64 luid, UINT32 allocation, const PADDR *frames,
                                    UINT64 count, DxgkLegacyCpuOp op);
