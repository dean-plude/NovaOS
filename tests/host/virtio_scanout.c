#include <assert.h>

#undef __unused
#undef __used
#include "../../kernel/drivers/virtio_scanout.h"

static VgpuScanoutQueue open_queue(void)
{
    VgpuScanoutQueue queue = {0};
    vgpu_scanout_reset(&queue);
    vgpu_scanout_online(&queue);
    return queue;
}

static void out_of_order(void)
{
    VgpuScanoutQueue queue = open_queue();
    VgpuScanoutWrite first = vgpu_scanout_issue(&queue, 65);
    VgpuScanoutWrite second = vgpu_scanout_issue(&queue, 66);
    UINT64 frontier = queue.issued;
    VgpuScanoutWrite later = vgpu_scanout_issue(&queue, 67);

    vgpu_scanout_answer(&queue, &second, true, 66, true);
    assert(!second.issue);
    assert(vgpu_scanout_state(&queue, queue.epoch, frontier, first.issue) == VGPU_SCANOUT_PENDING);
    vgpu_scanout_answer(&queue, &first, true, 65, true);
    assert(vgpu_scanout_state(&queue, queue.epoch, frontier, later.issue) == VGPU_SCANOUT_RETIRED_OK);
    vgpu_scanout_answer(&queue, &later, true, 67, false);
    assert(vgpu_scanout_state(&queue, queue.epoch, frontier, 0) == VGPU_SCANOUT_RETIRED_OK);
    assert(vgpu_scanout_state(&queue, queue.epoch, queue.issued, 0) == VGPU_SCANOUT_RETIRED_ERROR);
}

static void partial_submit(void)
{
    VgpuScanoutQueue queue = open_queue();
    VgpuScanoutWrite earlier = vgpu_scanout_issue(&queue, 100);
    UINT64 earlier_frontier = queue.issued;
    vgpu_scanout_answer(&queue, &earlier, true, 100, true);

    /* The first scanout page was queued. The second failed before publish. */
    VgpuScanoutWrite prefix = vgpu_scanout_issue(&queue, 101);
    UINT64 partial_frontier = queue.issued;
    vgpu_scanout_partial(&queue);
    assert(queue.issued == partial_frontier);
    assert(vgpu_scanout_state(&queue, queue.epoch, earlier_frontier, prefix.issue) == VGPU_SCANOUT_RETIRED_OK);
    assert(vgpu_scanout_state(&queue, queue.epoch, partial_frontier, prefix.issue) == VGPU_SCANOUT_PENDING);
    vgpu_scanout_answer(&queue, &prefix, true, 101, true);
    assert(vgpu_scanout_state(&queue, queue.epoch, partial_frontier, 0) == VGPU_SCANOUT_RETIRED_ERROR);
}

static void malformed_and_reset(void)
{
    VgpuScanoutQueue queue = open_queue();
    UINT64 epoch = queue.epoch;
    VgpuScanoutWrite bad = vgpu_scanout_issue(&queue, 128);
    VgpuScanoutWrite late = vgpu_scanout_issue(&queue, 129);

    /* A short reply, an invalid used descriptor, or a missing fence
     * flag is rejected by the adapter even if its fence bytes match. */
    vgpu_scanout_answer(&queue, &bad, false, 128, true);
    assert(vgpu_scanout_state(&queue, epoch, queue.issued, late.issue) == VGPU_SCANOUT_UNVERIFIED);

    vgpu_scanout_reset(&queue);
    assert(vgpu_scanout_state(&queue, epoch, 1, 0) == VGPU_SCANOUT_INVALIDATED);
    assert(vgpu_scanout_state(&queue, queue.epoch, 0, 0) == VGPU_SCANOUT_INVALIDATED);
    vgpu_scanout_online(&queue);
    VgpuScanoutWrite current = vgpu_scanout_issue(&queue, 130);
    vgpu_scanout_answer(&queue, &late, false, 77, false);
    assert(!late.issue);
    assert(vgpu_scanout_state(&queue, queue.epoch, 1, current.issue) == VGPU_SCANOUT_PENDING);

    /* An old fence echoed in the current queue cannot retire its slot. */
    vgpu_scanout_answer(&queue, &current, true, 129, true);
    assert(vgpu_scanout_state(&queue, queue.epoch, 1, 0) == VGPU_SCANOUT_UNVERIFIED);
    assert(vgpu_scanout_state(&queue, queue.epoch, 2, 0) == VGPU_SCANOUT_INVALIDATED);
}

static void wrapping_identities(void)
{
    VgpuScanoutQueue queue = open_queue();
    queue.issued = UINT64_MAX - 1;
    VgpuScanoutWrite last = vgpu_scanout_issue(&queue, 512);
    assert(last.issue == UINT64_MAX);
    vgpu_scanout_answer(&queue, &last, true, 512, true);
    assert(vgpu_scanout_state(&queue, queue.epoch, UINT64_MAX, 0) == VGPU_SCANOUT_RETIRED_OK);

    VgpuScanoutWrite exhausted = vgpu_scanout_issue(&queue, 513);
    vgpu_scanout_answer(&queue, &exhausted, true, 513, true);
    assert(vgpu_scanout_state(&queue, queue.epoch, UINT64_MAX, 0) == VGPU_SCANOUT_UNVERIFIED);
    assert(vgpu_scanout_state(&queue, queue.epoch, UINT64_MAX - 1, 0) == VGPU_SCANOUT_RETIRED_OK);

    queue.wire_wrapped = true;
    assert(vgpu_scanout_state(&queue, queue.epoch, UINT64_MAX - 1, 0) == VGPU_SCANOUT_UNVERIFIED);
    assert(vgpu_scanout_state(&queue, queue.epoch, 0, 0) == VGPU_SCANOUT_RETIRED_OK);

    queue.epoch = UINT64_MAX - 1;
    vgpu_scanout_reset(&queue);
    vgpu_scanout_online(&queue);
    assert(!queue.online);
    assert(vgpu_scanout_state(&queue, UINT64_MAX - 1, 0, 0) == VGPU_SCANOUT_INVALIDATED);
    vgpu_scanout_reset(&queue);
    vgpu_scanout_online(&queue);
    assert(!queue.online && queue.epoch == UINT64_MAX);
}

int main(void)
{
    out_of_order();
    partial_submit();
    malformed_and_reset();
    wrapping_identities();
    return 0;
}
