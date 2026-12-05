#include "dxgkcommands.h"
#include "../lib/string.h"

#define MAX_LEGACY_COMMAND_BYTES (4u * 1024u * 1024u)
#define MAX_LEGACY_LIST 4096u

static bool patch_indices_valid(const D3DDDI_PATCHLOCATIONLIST *patches, UINT32 count,
                                UINT32 allocations, UINT32 limit)
{
    for (UINT32 i = 0; i < count; i++)
        if (patches[i].AllocationIndex >= allocations || patches[i].PatchOffset >= limit)
            return false;
    return true;
}

NT_STATUS DxgkBuildLegacyCommands(const DRIVER_INITIALIZATION_DATA *ddi, void *context,
                                  const DxgkLegacyCommands *c, DxgkPhysicalDma *prepared)
{
    if (!ddi->DxgkDdiRender) return NT_STATUS_NOT_SUPPORTED;
    const DXGKARG_PATCH *dma = &c->dma.patch;
    if (!c->command || !c->command_bytes || c->command_bytes > MAX_LEGACY_COMMAND_BYTES ||
        !dma->pDmaBuffer || !dma->DmaBufferSize || dma->DmaBufferSize > MAX_LEGACY_COMMAND_BYTES ||
        !dma->DmaBufferPhysicalAddress || c->allocations > MAX_LEGACY_LIST || c->input_count > MAX_LEGACY_LIST ||
        c->output_capacity > MAX_LEGACY_LIST ||
        (c->allocations && (!c->resident || !c->work_list || c->resident == c->work_list)) ||
        (c->input_count && !c->input_patches) || (c->output_capacity && !c->output_patches))
        return NT_STATUS_INVALID_PARAMETER;

    if (!patch_indices_valid(c->input_patches, c->input_count, c->allocations, c->command_bytes))
        return NT_STATUS_INVALID_PARAMETER;
    if (c->allocations)
        memcpy(c->work_list, c->resident, sizeof(*c->work_list) * c->allocations);

    DXGKARG_RENDER args = {
        .pCommand = c->command,
        .CommandLength = c->command_bytes,
        .pDmaBuffer = dma->pDmaBuffer,
        .DmaSize = dma->DmaBufferSize,
        .pDmaBufferPrivateData = dma->pDmaBufferPrivateData,
        .DmaBufferPrivateDataSize = dma->DmaBufferPrivateDataSize,
        .pAllocationList = c->work_list,
        .AllocationListSize = c->allocations,
        .pPatchLocationListIn = c->input_patches,
        .PatchLocationListInSize = c->input_count,
        .pPatchLocationListOut = c->output_patches,
        .PatchLocationListOutSize = c->output_capacity,
        .DmaBufferSegmentId = dma->DmaBufferSegmentId,
        .DmaBufferPhysicalAddress = dma->DmaBufferPhysicalAddress,
    };
    NT_STATUS st = ddi->DxgkDdiRender(context, &args);
    if (!NT_SUCCESS_(st)) return st;             /* an incomplete command stream never reaches the GPU */
    uintptr_t bytes = (uintptr_t)args.pDmaBuffer - (uintptr_t)dma->pDmaBuffer;
    uintptr_t patch_bytes = (uintptr_t)args.pPatchLocationListOut - (uintptr_t)c->output_patches;
    if (!bytes || bytes > dma->DmaBufferSize || patch_bytes % sizeof(*c->output_patches) ||
        patch_bytes / sizeof(*c->output_patches) > c->output_capacity || args.MultipassOffset)
        return NT_STATUS_INVALID_PARAMETER;
    UINT32 np = (UINT32)(patch_bytes / sizeof(*c->output_patches));
    if (!patch_indices_valid(c->output_patches, np, c->allocations, (UINT32)bytes))
        return NT_STATUS_INVALID_PARAMETER;

    /* Preserve driver-chosen order and write intent. Addresses and segment
     * IDs come from VidMm's resident allocation snapshot. */
    for (UINT32 i = 0; i < c->allocations; i++) {
        DXGK_ALLOCATIONLIST *out = &c->work_list[i];
        const DXGK_ALLOCATIONLIST *known = &c->resident[i];
        if (out->hDeviceSpecificAllocation != known->hDeviceSpecificAllocation) {
            UINT32 j = 0;
            while (j < c->allocations && c->resident[j].hDeviceSpecificAllocation != out->hDeviceSpecificAllocation)
                j++;
            if (j == c->allocations) return NT_STATUS_INVALID_PARAMETER;
            known = &c->resident[j];
        }
        if (out->Flags & ~known->Flags & 1u) return NT_STATUS_INVALID_PARAMETER;
        out->Flags = (out->Flags & 1u) | (known->Flags & 0x3eu);
        out->PhysicalAddress = known->PhysicalAddress;
    }

    *prepared = c->dma;
    prepared->patch.DmaBufferSubmissionStartOffset = 0;
    prepared->patch.DmaBufferSubmissionEndOffset = (UINT32)bytes;
    prepared->patch.DmaBufferPrivateDataSubmissionStartOffset = 0;
    prepared->patch.DmaBufferPrivateDataSubmissionEndOffset = dma->DmaBufferPrivateDataSize;
    prepared->patch.pAllocationList = c->work_list;
    prepared->patch.AllocationListSize = c->allocations;
    prepared->patch.pPatchLocationList = c->output_patches;
    prepared->patch.PatchLocationListSize = np;
    prepared->patch.PatchLocationListSubmissionStart = 0;
    prepared->patch.PatchLocationListSubmissionLength = np;
    return NT_STATUS_SUCCESS;
}
