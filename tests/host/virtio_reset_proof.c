#include <assert.h>

#undef __unused
#undef __used
#include "../../kernel/drivers/virtio_reset_proof.h"

int main(void)
{
    VgpuScanoutQueue prior = { .online = true, .epoch = 8, .issued = 30 };
    VgpuBackingLifetime allocation = { .generation = 4, .readers = 1, .writes = {1, 1} };
    VgpuRamIdentity old = { .allocation = 4, .binding = 7, .device = 0, .output = 0 };
    VgpuRamIdentity live = { .allocation = 4, .binding = 9, .device = 0, .output = 0 };
    VgpuScanoutCheckpoint frontier = { .epoch = 8, .through = 29, .device = 0 };
    VgpuRamResetStamp stamp = {0};

    /* A poll failure can advance the software epoch without reset proof. */
    assert(!vgpu_reset_releases(&stamp, old, &frontier, live, 9, &allocation));
    assert(!vgpu_stamp_reset(&prior, 4, 7, 6).epoch);
    vgpu_scanout_reset(&prior);
    assert(!vgpu_stamp_reset(&prior, 4, 7, 8).epoch);
    prior = (VgpuScanoutQueue){ .online = true, .epoch = 8, .issued = 30 };

    stamp = vgpu_stamp_reset(&prior, 4, 7, 8);
    vgpu_backing_reset(&allocation, 0, false);
    assert(!vgpu_reset_releases(&stamp, old, &frontier, live, 9, &allocation)); /* no rebind ACK */
    stamp.rebound = true;
    assert(!vgpu_reset_releases(&stamp, old, &frontier, live, 9, &allocation)); /* other writer */
    vgpu_backing_reset(&allocation, 1, false);
    assert(vgpu_reset_releases(&stamp, old, &frontier, live, 9, &allocation));

    assert(!vgpu_reset_releases(&stamp, old, &frontier, live, 8, &allocation)); /* same epoch */
    frontier.through = 31;
    assert(!vgpu_reset_releases(&stamp, old, &frontier, live, 9, &allocation));
    frontier.through = 30;
    frontier.epoch = 7;
    assert(!vgpu_reset_releases(&stamp, old, &frontier, live, 9, &allocation));
    frontier.epoch = 8;
    frontier.device = 1;
    assert(!vgpu_reset_releases(&stamp, old, &frontier, live, 9, &allocation));
    frontier.device = 0;
    live.output = 1;
    assert(!vgpu_reset_releases(&stamp, old, &frontier, live, 9, &allocation));
    live.output = 0;
    live.device = 1;
    assert(!vgpu_reset_releases(&stamp, old, &frontier, live, 9, &allocation));
    live.device = 0;
    live.binding = 7;
    assert(!vgpu_reset_releases(&stamp, old, &frontier, live, 9, &allocation));
    live.binding = 9;
    live.allocation = 5;
    assert(!vgpu_reset_releases(&stamp, old, &frontier, live, 9, &allocation));
    live.allocation = 4;
    allocation.readers = 0;
    assert(!vgpu_reset_releases(&stamp, old, &frontier, live, 9, &allocation));
    return 0;
}
