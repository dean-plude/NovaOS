#include <assert.h>
#include <stdint.h>

#include "../../kernel/wm/focus_txn.h"
#include "../../kernel/wm/geometry_txn.h"

static const uint32_t shown = WM_STACK_USED | WM_STACK_VISIBLE;

static void test_focus_pick(void)
{
    NovaWmFocusState s = { .source = 12, .count = NOVA_WM_FOCUS_MAX_SLOTS };
    s.slots[4] = (NovaWmFocusSlot){ .id = 1, .z = 16, .flags = shown };
    s.slots[7] = (NovaWmFocusSlot){ .id = 12, .z = 29, .flags = shown };
    s.slots[9] = (NovaWmFocusSlot){ .id = 7, .z = 27, .flags = shown };
    s.slots[12] = (NovaWmFocusSlot){ .id = 5, .z = 27, .flags = shown };
    s.slots[14] = (NovaWmFocusSlot){ .id = 99, .z = 40, .flags = shown | WM_STACK_NO_ACTIVATE };

    NovaWmFocusDecision d;
    assert(WmFocusDecide(&s, &d));
    assert(d.source == 12 && d.target == 7 && WmFocusVerifyDecision(&s, &d));
    d.source = 7;
    assert(!WmFocusVerifyDecision(&s, &d));
    d.source = 12;
    d.target = 5;                     /* equal z uses earlier slot */
    assert(!WmFocusVerifyDecision(&s, &d));

    s.slots[9] = (NovaWmFocusSlot){0};
    assert(WmFocusDecide(&s, &d) && d.target == 5);
    s.slots[4] = s.slots[12] = (NovaWmFocusSlot){0};
    assert(WmFocusDecide(&s, &d) && !d.target);
    assert(WmFocusVerifyDecision(&s, &d));
    s.slots[14].flags |= WM_STACK_DISABLED;
    assert(!WmFocusDecide(&s, &d));
    s.slots[14] = (NovaWmFocusSlot){0};
    s.slots[7].flags |= WM_STACK_POPUP;
    assert(!WmFocusDecide(&s, &d));
    s.slots[7].flags = shown;
    s.slots[7].owner = 14;
    assert(!WmFocusDecide(&s, &d));
    s.slots[7].owner = 0;
    s.slots[6] = s.slots[7];
    assert(!WmFocusDecide(&s, &d));
    s.slots[6] = (NovaWmFocusSlot){0};
    s.count--;
    assert(!WmFocusDecide(&s, &d));
}

static void test_shared_lease(void)
{
    const uint64_t epoch = UINT64_C(0x101020304);
    const uint32_t session = 14;
    WmGeometryTxn txn = {0};
    assert(WmGeometryTxnBegin(&txn, session, epoch, 91, WM_GEOMETRY_TIMEOUT_TICKS));
    uint64_t focus = txn.token;
    assert(WmGeometryTxnLive(&txn, session, epoch, 100));
    assert(!WmGeometryTxnLive(&txn, session, epoch, 101));
    assert(!WmGeometryTxnLive(&txn, session + 1, epoch, 91));
    assert(!WmGeometryTxnLive(&txn, session, epoch + 1, 91));
    NovaWmGeometryState geometry = {
        .window = 8, .frame = {1, 1, 200, 200}, .restore = {1, 1, 200, 200}, .work = {0, 0, 800, 600},
    };
    assert(!WmGeometryTxnOffer(&txn, &geometry, session, epoch, 92));
    WmGeometryTxnClear(&txn);      /* ordered input/timeout consumes focus before the next offer */
    assert(!WmGeometryTxnLive(&txn, session, epoch, 92));
    assert(WmGeometryTxnOffer(&txn, &geometry, session, epoch, 92));
    assert(focus != txn.token);
    assert(!WmGeometryTxnBegin(&txn, session, epoch, 93, WM_GEOMETRY_TIMEOUT_TICKS));
}

int main(void)
{
    test_focus_pick();
    test_shared_lease();
    return 0;
}
