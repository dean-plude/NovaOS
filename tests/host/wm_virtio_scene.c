#include <assert.h>
#include "../../kernel/drivers/virtio_scene_upload.h"

enum { FENCE = 1 };
typedef struct {
    bool exact, success;
    uint32_t flags;
    uint64_t fence;
    uint32_t context;
    uint8_t reserved;
} Answer;

typedef struct {
    Answer answers[2];
    unsigned count;
} Upload;

static bool complete_command(void *context, bool flush)
{
    Upload *test = context;
    unsigned i = test->count++;
    assert(i < 2 && flush == (i == 1));
    Answer answer = test->answers[i];
    return vgpu_control_ack(answer.exact, answer.success, FENCE, 20 + i,
                            answer.flags, answer.fence, answer.context, answer.reserved);
}

int main(void)
{
    const Answer transfer = { true, true, FENCE, 20, 0, 0 };
    const Answer flush = { true, true, FENCE, 21, 0, 0 };
    const Answer bad_transfers[] = {
        { false, true, FENCE, 20, 0, 0 },     /* short, oversized or wrong descriptor */
        { true, false, FENCE, 20, 0, 0 },     /* device error or no completion */
        { true, true, 0, 20, 0, 0 },          /* unfenced success */
        { true, true, FENCE | 2, 20, 0, 0 },  /* unexpected ring flag */
        { true, true, FENCE, 19, 0, 0 },      /* stale completion */
        { true, true, FENCE, 21, 0, 0 },      /* unrelated completion */
        { true, true, FENCE, 20, 1, 0 },
        { true, true, FENCE, 20, 0, 1 },
    };
    for (unsigned i = 0; i < sizeof(bad_transfers) / sizeof(bad_transfers[0]); i++) {
        Upload pending = { .answers = { bad_transfers[i], flush } };
        assert(!vgpu_scene_upload(&pending, complete_command));
        assert(pending.count == 1);  /* no RESOURCE_FLUSH command */
    }

    Upload stale_flush = { .answers = { transfer, transfer } };
    assert(!vgpu_scene_upload(&stale_flush, complete_command));
    assert(stale_flush.count == 2);  /* flush used the transfer's old fence */
    Upload success = { .answers = { transfer, flush } };
    assert(vgpu_scene_upload(&success, complete_command) && success.count == 2);

    /* Existing unfenced baseline and reset confirmations remain valid. */
    assert(vgpu_control_ack(true, true, 0, 0, 0, 0, 0, 0));
    assert(!vgpu_control_ack(true, true, 0, 0, FENCE, 20, 0, 0));
    return 0;
}
