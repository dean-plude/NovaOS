#include <assert.h>

#undef __unused
#undef __used
#include "../../kernel/drivers/virtio_alias.h"

static VgpuAliasPhase answer(VgpuAliasPhase state, UINT64 sent, UINT64 received, bool ok)
{
    const VgpuAliasRequest request = { .serial = 21, .epoch = 3, .fence = sent };
    return vgpu_alias_answer(state, request, 21, 3,
                             ok && vgpu_backing_ack(true, false, request.fence, received));
}

static void healthy_cycle(void)
{
    VgpuBackingLifetime old = { .generation = 7, .detached = true };
    assert(vgpu_alias_action(VGPU_ALIAS_NEW, true, false) == VGPU_ALIAS_CREATE);
    VgpuAliasPhase context = answer(VGPU_ALIAS_CREATING, 10, 10, true);
    assert(context == VGPU_ALIAS_CONTEXT && vgpu_alias_action(context, true, false) == VGPU_ALIAS_BIND);
    VgpuAliasPhase ready = answer(VGPU_ALIAS_BINDING, 11, 11, true);
    assert(ready == VGPU_ALIAS_READY && vgpu_alias_action(ready, true, false) == VGPU_ALIAS_ATTACH);
    assert(vgpu_backing_pin(&old.aliases[0]));
    VgpuAliasPhase attached = answer(VGPU_ALIAS_ATTACHING, 12, 12, true);
    assert(attached == VGPU_ALIAS_ATTACHED);

    assert(vgpu_alias_action(attached, true, true) == VGPU_ALIAS_IDLE);
    assert(vgpu_backing_pin(&old.writes[1]));
    assert(vgpu_alias_action(attached, false, !vgpu_backing_writing(&old)) == VGPU_ALIAS_IDLE);
    assert(!vgpu_backing_reclaimable(&old));
    vgpu_backing_reply(&old, 1, true);
    assert(vgpu_alias_action(attached, false, !vgpu_backing_writing(&old)) == VGPU_ALIAS_DETACH);
    VgpuAliasPhase detached = answer(VGPU_ALIAS_DETACHING, 13, 13, true);
    assert(detached == VGPU_ALIAS_DETACHED && vgpu_alias_action(detached, false, true) == VGPU_ALIAS_UNREF);
    assert(!vgpu_backing_reclaimable(&old));

    VgpuAliasPhase retired = answer(VGPU_ALIAS_UNREFING, 14, 14, true);
    assert(retired == VGPU_ALIAS_FREE);
    vgpu_backing_unpin(&old.aliases[0]);
    assert(vgpu_backing_reclaimable(&old));
}

static void malformed_and_stale(void)
{
    assert(answer(VGPU_ALIAS_DETACHING, 58, 58, false) == VGPU_ALIAS_QUARANTINED);
    assert(answer(VGPU_ALIAS_UNREFING, 59, 58, true) == VGPU_ALIAS_QUARANTINED);
    assert(vgpu_alias_action(VGPU_ALIAS_QUARANTINED, false, true) == VGPU_ALIAS_IDLE);
    VgpuAliasRequest late = { .serial = 21, .epoch = 3, .fence = 59 };
    assert(vgpu_alias_answer(VGPU_ALIAS_UNREFING, late, 22, 3, true) == VGPU_ALIAS_UNREFING);
    assert(vgpu_alias_answer(VGPU_ALIAS_UNREFING, late, 21, 4, true) == VGPU_ALIAS_UNREFING);

    VgpuBackingLifetime quarantined = { .generation = 7, .detached = true, .aliases = {1} };
    vgpu_backing_reset(&quarantined, 1, false);
    assert(!vgpu_backing_reclaimable(&quarantined));
    vgpu_backing_reset(&quarantined, 0, true);
    assert(vgpu_backing_reclaimable(&quarantined));
}

static void replacement_during_attachment(void)
{
    assert(vgpu_alias_action(VGPU_ALIAS_NEW, false, false) == VGPU_ALIAS_DROP_UNUSED);
    assert(vgpu_alias_action(VGPU_ALIAS_CONTEXT, false, false) == VGPU_ALIAS_UNREF);
    assert(vgpu_alias_action(VGPU_ALIAS_READY, false, false) == VGPU_ALIAS_UNREF);
    assert(vgpu_alias_action(VGPU_ALIAS_ATTACHING, false, true) == VGPU_ALIAS_IDLE);
    VgpuAliasPhase attached = answer(VGPU_ALIAS_ATTACHING, 12, 12, true);
    assert(vgpu_alias_action(attached, false, true) == VGPU_ALIAS_DETACH);
}

int main(void)
{
    healthy_cycle();
    malformed_and_stale();
    replacement_during_attachment();
    return 0;
}
