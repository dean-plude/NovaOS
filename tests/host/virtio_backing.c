#include <assert.h>

#undef __unused
#undef __used
#include "../../kernel/drivers/virtio_backing.h"
#include "../../kernel/drivers/virtio_scanout.h"

static void stale_descriptor_and_cpu_pin(void)
{
    UINT64 sequence = 0;
    UINT64 allocation = vgpu_backing_next(&sequence);
    VgpuBackingLifetime backing = { .generation = allocation };
    VgpuRamIdentity old = { .allocation = allocation, .binding = allocation, .device = 0, .output = 0 };
    assert(vgpu_backing_current(&backing, allocation, old));
    assert(vgpu_backing_pin(&backing.readers));

    UINT64 replacement_binding = vgpu_backing_next(&sequence);
    assert(!vgpu_backing_current(&backing, replacement_binding, old));
    assert(!vgpu_backing_current(&backing, 0, old));
    VgpuRamIdentity current = old;
    current.binding = replacement_binding;
    assert(vgpu_backing_current(&backing, replacement_binding, current));

    backing.detached = true;
    assert(!vgpu_backing_reclaimable(&backing));
    vgpu_backing_unpin(&backing.readers);
    assert(vgpu_backing_reclaimable(&backing));
    backing.generation = vgpu_backing_next(&sequence);
    assert(!vgpu_backing_current(&backing, replacement_binding, current));
}

static void reply_and_alias_lifetime(void)
{
    VgpuBackingLifetime backing = { .generation = 1, .detached = true };
    VgpuScanoutQueue queue = {0};
    vgpu_scanout_reset(&queue);
    vgpu_scanout_online(&queue);
    backing.aliases[0] = 1;
    backing.aliases[1] = 1;

    /* One producer queued two writes, the other submitted a partial prefix. */
    assert(vgpu_backing_pin(&backing.writes[0]));
    assert(vgpu_backing_pin(&backing.writes[0]));
    assert(vgpu_backing_pin(&backing.writes[1]));
    VgpuScanoutWrite prefix = vgpu_scanout_issue(&queue, 101);
    vgpu_scanout_partial(&queue);
    assert(vgpu_scanout_state(&queue, queue.epoch, 1, prefix.issue) == VGPU_SCANOUT_PENDING);
    assert(!vgpu_backing_reclaimable(&backing));

    /* Matching error replies retire DMA while reporting a failed present. */
    vgpu_scanout_answer(&queue, &prefix, true, 101, false);
    vgpu_backing_reply(&backing, 1, true);
    assert(vgpu_scanout_state(&queue, queue.epoch, 1, 0) == VGPU_SCANOUT_RETIRED_ERROR);
    assert(!backing.writes[1] && !vgpu_backing_reclaimable(&backing));

    assert(!vgpu_backing_ack(false, false, 40, 40)); /* malformed short reply */
    assert(!vgpu_backing_ack(true, false, 40, 39));  /* late reply */
    assert(!vgpu_backing_ack(true, true, 40, 40));   /* ambiguous after wrap */
    vgpu_backing_reply(&backing, 0, vgpu_backing_ack(true, false, 40, 39));
    vgpu_backing_reply(&backing, 0, vgpu_backing_ack(true, false, 41, 41));
    assert(backing.writes[0] == 1);
    vgpu_backing_reset(&backing, 1, false);
    assert(backing.aliases[0] == 1 && !backing.aliases[1] && backing.writes[0] == 1);
    vgpu_backing_reset(&backing, 0, false);
    assert(vgpu_backing_reclaimable(&backing));
}

static void failed_2d_detach(void)
{
    VgpuBackingLifetime backing = { .generation = 1 };
    assert(!vgpu_backing_reclaimable(&backing));
    vgpu_backing_reset(&backing, 1, false);   /* another device does not own 2D */
    assert(!vgpu_backing_reclaimable(&backing));
    assert(vgpu_backing_pin(&backing.readers));
    vgpu_backing_reset(&backing, 0, true);   /* the owning device acknowledged reset */
    assert(!vgpu_backing_reclaimable(&backing));
    vgpu_backing_unpin(&backing.readers);
    assert(vgpu_backing_reclaimable(&backing));
}

static void limits(void)
{
    assert(vgpu_backing_bytes(3840, 2160) == 3840ULL * 2160 * 4);
    assert(vgpu_backing_bytes(4096, 4096) == VGPU_RAM_BACKING_MAX_BYTES);
    assert(!vgpu_backing_bytes(4096, 4097));
    assert(!vgpu_backing_bytes(INT32_MAX, INT32_MAX));
    assert(!vgpu_backing_bytes(0, INT32_MAX));
    UINT64 sequence = UINT64_MAX - 1;
    assert(vgpu_backing_next(&sequence) == UINT64_MAX);
    assert(!vgpu_backing_next(&sequence) && sequence == UINT64_MAX);
    UINT32 pins = UINT32_MAX;
    assert(!vgpu_backing_pin(&pins) && pins == UINT32_MAX);
}

int main(void)
{
    stale_descriptor_and_cpu_pin();
    reply_and_alias_lifetime();
    failed_2d_detach();
    limits();
    return 0;
}
