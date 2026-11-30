#include <assert.h>
#include <stdint.h>

#include "../../kernel/wm/visibility_txn.h"
#include "../../kernel/wm/geometry_txn.h"

static void verify_transition(uint32_t action)
{
    const uint32_t shown = WM_STACK_USED | WM_STACK_VISIBLE;
    NovaWmVisibilityState state = {
        .focus = { .source = 13, .count = NOVA_WM_FOCUS_MAX_SLOTS },
        .action = action,
    };
    state.focus.slots[4] = (NovaWmFocusSlot){13, 0, 73, shown};
    state.focus.slots[8] = (NovaWmFocusSlot){44, 0, 54, shown};
    state.focus.slots[12] = (NovaWmFocusSlot){20, 0, 54, shown};
    state.focus.slots[13] = (NovaWmFocusSlot){67, 0, 62, shown | WM_STACK_NO_ACTIVATE};

    NovaWmVisibilityDecision d;
    assert(WmVisibilityDecide(&state, &d));
    assert(d.source == 13 && d.target == 44 && d.action == action);
    assert(WmVisibilityVerifyDecision(&state, &d));
    d.action = action == NOVA_WM_VISIBILITY_HIDE ? NOVA_WM_VISIBILITY_MINIMIZE : NOVA_WM_VISIBILITY_HIDE;
    assert(!WmVisibilityVerifyDecision(&state, &d));
    d.action = action;
    d.target = 20;  /* equal z keeps original slot order */
    assert(!WmVisibilityVerifyDecision(&state, &d));
    d.target = 44;
    d.reserved = 1;
    assert(!WmVisibilityVerifyDecision(&state, &d));

    state.focus.slots[8] = state.focus.slots[12] = (NovaWmFocusSlot){0};
    assert(WmVisibilityDecide(&state, &d) && d.target == 0);
    state.focus.slots[13].flags |= WM_STACK_POPUP;
    assert(!WmVisibilityDecide(&state, &d));
    state.focus.slots[13].flags = shown | WM_STACK_DISABLED;
    assert(!WmVisibilityDecide(&state, &d));
    state.focus.slots[13] = (NovaWmFocusSlot){0};
    state.focus.slots[4].owner = 44;
    assert(!WmVisibilityDecide(&state, &d));
    state.focus.slots[4].owner = 0;
    state.action = NOVA_WM_VISIBILITY_DESTROY_HIDE + 1;
    assert(!WmVisibilityDecide(&state, &d));
}

static void verify_wait_lease(void)
{
    WmGeometryTxn txn = {0};
    const uint64_t epoch = UINT64_C(0x10f0f0001);
    assert(WmGeometryTxnBegin(&txn, 6, epoch, 7, WM_VISIBILITY_TIMEOUT_TICKS));
    uint64_t visibility = txn.token;
    assert(!WmGeometryTxnBegin(&txn, 6, epoch, 8, WM_GEOMETRY_TIMEOUT_TICKS));
    assert(WmGeometryTxnLive(&txn, 6, epoch, 8));
    assert(!WmGeometryTxnLive(&txn, 6, epoch, 9));
    assert(!WmGeometryTxnLive(&txn, 7, epoch, 8));
    assert(!WmGeometryTxnLive(&txn, 6, epoch + 1, 8));
    WmGeometryTxnClear(&txn);
    assert(!WmGeometryTxnLive(&txn, 6, epoch, 8));
    assert(WmGeometryTxnBegin(&txn, 6, epoch, 8, WM_GEOMETRY_TIMEOUT_TICKS));
    assert(txn.token != visibility);
}

int main(void)
{
    verify_transition(NOVA_WM_VISIBILITY_HIDE);
    verify_transition(NOVA_WM_VISIBILITY_MINIMIZE);
    verify_transition(NOVA_WM_VISIBILITY_DESTROY_HIDE);
    verify_wait_lease();
    return 0;
}
