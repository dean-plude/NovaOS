#include <assert.h>

#undef __unused
#undef __used
#include "../../kernel/drivers/virtio_direct.h"
#include "../../kernel/drivers/virtio_backing.h"

int main(void)
{
    assert(vgpu_direct_answer(VGPU_DIRECT_DRAW, true, true, false) == VGPU_DIRECT_WRITE_READY);
    assert(vgpu_direct_answer(VGPU_DIRECT_WRITE, true, true, false) == VGPU_DIRECT_OK);
    assert(vgpu_direct_answer(VGPU_DIRECT_DRAW, true, false, true) == VGPU_DIRECT_ERROR);
    assert(vgpu_direct_answer(VGPU_DIRECT_WRITE, true, false, true) == VGPU_DIRECT_ERROR);
    assert(vgpu_direct_answer(VGPU_DIRECT_DRAW, true, false, false) == VGPU_DIRECT_UNKNOWN);
    assert(vgpu_direct_answer(VGPU_DIRECT_DRAW_READY, true, true, false) == VGPU_DIRECT_DRAW_READY);
    assert(vgpu_direct_answer(VGPU_DIRECT_WRITE, vgpu_backing_ack(true, false, 3, 2),
                              true, false) == VGPU_DIRECT_UNKNOWN);
    assert(vgpu_direct_answer(VGPU_DIRECT_WRITE, vgpu_backing_ack(true, true, 3, 3),
                              true, false) == VGPU_DIRECT_UNKNOWN);
    return 0;
}
