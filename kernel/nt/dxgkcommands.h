#pragma once

#include "dxgkdma.h"

/* Owned by the VidMm producer. The DMA buffer, allocation work list and
 * output patch list stay resident and exclusively owned until release. */
typedef struct DxgkLegacyCommands {
    DxgkPhysicalDma dma;
    const void *command;
    UINT32 command_bytes;
    const DXGK_ALLOCATIONLIST *resident;
    DXGK_ALLOCATIONLIST *work_list;
    UINT32 allocations;
    D3DDDI_PATCHLOCATIONLIST *input_patches, *output_patches;
    UINT32 input_count, output_capacity;
} DxgkLegacyCommands;

#include "dxgkrender.h"
typedef struct DxgkLegacyRenderSnapshot {
    void *command;
    UINT32 command_bytes;
    DxgkLegacyInputAllocation *allocations;
    UINT32 allocation_count;
    D3DDDI_PATCHLOCATIONLIST *patches;
    UINT32 patch_count;
} DxgkLegacyRenderSnapshot;

NT_STATUS DxgkBuildLegacyCommands(const DRIVER_INITIALIZATION_DATA *ddi, void *context,
                                  const DxgkLegacyCommands *commands, DxgkPhysicalDma *prepared);
