#pragma once

#include "dxgklegacy.h"
#include "dxgkdma.h"

#define DXGK_STATUS_PAGING_BUFFER_FULL ((NT_STATUS)0xC01E0001u)

typedef NT_STATUS (NT_API *DxgkBuildPagingDdi)(void *ctx, DXGKARG_BUILDPAGINGBUFFER *args);

/* Prepare one WDDM 1.x transfer or aperture operation. The caller holds
 * the adapter lock and owns resident, page-aligned paging DMA memory and
 * the allocations/MDLs it describes through the packet's retirement.
 * Resume a split transfer in a fresh buffer only after submitting the
 * emitted packet. An operation that emits no bytes ran on the CPU. */
NT_STATUS DxgkBuildLegacyPaging(const DxgkLegacyMemory *mem, DxgkBuildPagingDdi build, void *ctx,
                               const DXGKARG_BUILDPAGINGBUFFER *op, UINT32 *written, UINT32 *priv_written, UINT32 *next);

/* Build and queue one page-transfer or aperture operation. On successful
 * queueing the producer receives completion through dma->release. A
 * CPU-only operation completes inline and transfers no ownership. For a
 * split transfer, more is true and the next cursor is returned. */
NT_STATUS DxgkRenderSubmitPaging(UINT64 luid, const DXGKARG_BUILDPAGINGBUFFER *op,
                                const DxgkPhysicalDma *dma, UINT32 *next, bool *queued, bool *more);
