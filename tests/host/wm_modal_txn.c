#include <assert.h>
#include <stdio.h>

#include "../../kernel/wm/modal_txn.h"
#include "../../kernel/wm/stack_policy.h"

enum { SHOWN = WM_STACK_USED | WM_STACK_VISIBLE };

static void check_target(const NovaWmModalState *state, int root, uint32_t expected)
{
    int native = WmStackModalTarget(state->slots, (int)state->count, root);
    assert((native < 0 ? 0 : (uint32_t)state->slots[native].id) == expected);
    NovaWmModalDecision peer;
    assert(WmModalDecide(state, &peer));
    assert(peer.source == state->source && peer.target == expected);
}

static void check_consume(const NovaWmModalState *state)
{
    WmGeometryTxn lease = {0};
    NovaWmModalDecision peer;
    assert(WmModalDecide(state, &peer));
    assert(WmGeometryTxnBegin(&lease, 7, 8, 100, 10));
    uint64_t token = lease.token;

    assert(!WmModalTxnAccept(&lease, 6, 8, token, 102, state, state, &peer));
    assert(!WmModalTxnAccept(&lease, 7, 9, token, 102, state, state, &peer));
    assert(!WmModalTxnAccept(&lease, 7, 8, token + 1, 102, state, state, &peer));
    assert(!WmModalTxnAccept(&lease, 7, 8, token, 110, state, state, &peer));
    NovaWmModalDecision wrong = { .source = state->source, .target = 12 };
    assert(!WmModalTxnAccept(&lease, 7, 8, token, 102, state, state, &wrong));

    NovaWmModalState current = *state;
    current.slots[3].z++;
    assert(!WmModalTxnAccept(&lease, 7, 8, token, 102, state, &current, &peer));
    current = *state;
    current.slots[3].owner = 0;
    assert(!WmModalTxnAccept(&lease, 7, 8, token, 102, state, &current, &peer));
    current = *state;
    current.slots[9].flags &= ~WM_STACK_DISABLED;
    assert(!WmModalTxnAccept(&lease, 7, 8, token, 102, state, &current, &peer));
    current = *state;
    current.slots[1] = (NovaWmFocusSlot){0};
    assert(!WmModalTxnAccept(&lease, 7, 8, token, 102, state, &current, &peer));
    current.slots[1] = state->slots[1];
    current.slots[1].id = 51;   /* reuse of the same slot */
    assert(!WmModalTxnAccept(&lease, 7, 8, token, 102, state, &current, &peer));
    current = *state;
    current.slots[9] = (NovaWmFocusSlot){0};
    assert(!WmModalTxnAccept(&lease, 7, 8, token, 102, state, &current, &peer));
    assert(lease.token == token);

    assert(WmModalTxnAccept(&lease, 7, 8, token, 103, state, state, &peer));
    assert(!lease.token);
    assert(!WmModalTxnAccept(&lease, 7, 8, token, 103, state, state, &peer));
    assert(WmGeometryTxnBegin(&lease, 7, 8, 104, 10));
    assert(lease.token != token);
    assert(!WmModalTxnAccept(&lease, 7, 8, token, 105, state, state, &peer));
    token = lease.token;
    WmGeometryTxnClear(&lease);  /* dependent input resolved it through native routing */
    assert(!WmModalTxnAccept(&lease, 7, 8, token, 105, state, state, &peer));
}

int main(void)
{
    NovaWmModalState state = {
        .source = 10, .count = NOVA_WM_FOCUS_MAX_SLOTS,
        .slots = {
            [1] = { 13, 11, 90, SHOWN },
            [3] = { 11, 10, 70, SHOWN | WM_STACK_DISABLED },
            [4] = { 12, 10, 70, SHOWN },
            [6] = { 14, 10, 99, SHOWN | WM_STACK_POPUP },
            [7] = { 15, 10, 99, SHOWN | WM_STACK_MINIMIZED },
            [8] = { 16, 17, 102, SHOWN },
            [9] = { 10,  0, 20, SHOWN | WM_STACK_DISABLED },
            [10] = { 17, 0, 101, SHOWN },
        },
    };
    check_target(&state, 9, 13);
    NovaWmModalState projected = state;
    projected.slots[8] = (NovaWmFocusSlot){0};
    projected.slots[10] = (NovaWmFocusSlot){0};
    check_target(&projected, 9, 13);
    check_consume(&state);

    state.slots[4].z++;
    check_target(&state, 9, 12);
    state.slots[4].z--;
    state.slots[1].flags &= ~WM_STACK_VISIBLE;
    check_target(&state, 9, 0);     /* highest owned window is disabled with no shown child */

    state = (NovaWmModalState){ .source = 1, .count = NOVA_WM_FOCUS_MAX_SLOTS };
    for (int i = 0; i < 10; i++)
        state.slots[i] = (NovaWmFocusSlot){ i + 1, i, i, SHOWN | WM_STACK_DISABLED };
    check_target(&state, 0, 9);    /* native selector stops after eight ownership links */

    NovaWmModalDecision peer;
    state.slots[0].flags &= ~WM_STACK_DISABLED;
    assert(!WmModalDecide(&state, &peer));
    puts("WM modal targeting and lease assertions passed");
    return 0;
}
