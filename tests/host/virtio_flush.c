#include <assert.h>

#undef __unused
#undef __used
#include "../../kernel/drivers/virtio_flush.h"

static void healthy_upload(void)
{
    VgpuUploadPhase phase = VGPU_UPLOAD_QUEUED;
    assert(vgpu_upload_holds_ram(phase));
    assert(vgpu_upload_answer(phase, true, true, false) == phase);

    phase = VGPU_UPLOAD_TRANSFER;
    phase = vgpu_upload_answer(phase, vgpu_backing_ack(true, false, 10, 10), true, false);
    assert(phase == VGPU_UPLOAD_FLUSH_READY && vgpu_upload_holds_ram(phase));
    assert(vgpu_upload_answer(phase, true, true, false) == phase);

    phase = VGPU_UPLOAD_FLUSH;
    phase = vgpu_upload_answer(phase, vgpu_backing_ack(true, false, 12, 12), true, false);
    assert(phase == VGPU_UPLOAD_OK && !vgpu_upload_holds_ram(phase));
}

static void errors_and_quarantine(void)
{
    assert(vgpu_upload_answer(VGPU_UPLOAD_TRANSFER, true, false, true) == VGPU_UPLOAD_ERROR);
    assert(vgpu_upload_answer(VGPU_UPLOAD_FLUSH, true, false, true) == VGPU_UPLOAD_ERROR);
    assert(!vgpu_upload_holds_ram(VGPU_UPLOAD_ERROR));
    assert(vgpu_upload_answer(VGPU_UPLOAD_TRANSFER, true, false, false) == VGPU_UPLOAD_UNKNOWN);

    VgpuUploadPhase unknown = vgpu_upload_answer(
        VGPU_UPLOAD_TRANSFER, vgpu_backing_ack(false, false, 10, 10), true, false);
    assert(unknown == VGPU_UPLOAD_UNKNOWN);
    assert(vgpu_upload_holds_ram(unknown));
    assert(!vgpu_upload_in_flight(unknown));
    assert(vgpu_upload_answer(unknown, true, true, false) == unknown);
    assert(vgpu_upload_answer(VGPU_UPLOAD_FLUSH, vgpu_backing_ack(true, false, 11, 10),
                              true, false) == VGPU_UPLOAD_UNKNOWN);
    assert(vgpu_upload_answer(VGPU_UPLOAD_FLUSH, vgpu_backing_ack(true, true, 11, 11),
                              true, false) == VGPU_UPLOAD_UNKNOWN);
}

int main(void)
{
    healthy_upload();
    errors_and_quarantine();
    return 0;
}
