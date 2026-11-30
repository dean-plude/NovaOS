#include <assert.h>
#include <stddef.h>

#undef __unused
#undef __used
#include "../../kernel/wm/geometry_txn.h"

static void verify_decisions(NovaWmGeometryState state)
{
    NovaWmGeometryDecision decision;
    assert(WmGeometryDecide(&state, &decision));
    assert(decision.window == state.window);
    assert(decision.action == NOVA_WM_GEOMETRY_MAXIMIZE);
    assert(decision.frame.x == -1080 && decision.frame.y == -70);
    assert(decision.frame.w == 1081 && decision.frame.h == 730);
    assert(WmGeometryVerifyDecision(&state, &decision));
    decision.frame.x++;
    assert(!WmGeometryVerifyDecision(&state, &decision));

    state.flags = NOVA_WM_GEOMETRY_SNAPPED;
    assert(WmGeometryDecide(&state, &decision) && decision.action == NOVA_WM_GEOMETRY_MAXIMIZE);

    state.flags = NOVA_WM_GEOMETRY_MAXIMIZED;
    assert(WmGeometryDecide(&state, &decision) && decision.action == NOVA_WM_GEOMETRY_RESTORE);
    assert(decision.frame.x == -1460 && decision.frame.y == -70);
    assert(decision.frame.w == 500 && decision.frame.h == 340);
    decision.action = NOVA_WM_GEOMETRY_MAXIMIZE;
    assert(!WmGeometryVerifyDecision(&state, &decision));

    state.work.w = 0;
    assert(!WmGeometryDecide(&state, &decision));
    state.work.w = 640;
    state.restore.x = INT32_MAX;
    assert(!WmGeometryDecide(&state, &decision));
}

static void verify_lifecycle(const NovaWmGeometryState *state)
{
    const uint64_t epoch = UINT64_C(0x100001234);
    WmGeometryTxn txn = {0};
    assert(!WmGeometryTxnOffer(&txn, state, 0, epoch, 4));
    assert(!WmGeometryTxnOffer(&txn, state, 7, 0, 4));
    assert(!WmGeometryTxnOffer(&txn, state, 7, epoch, UINT64_MAX));
    assert(WmGeometryTxnOffer(&txn, state, 7, epoch, 4));
    uint64_t token = txn.token;
    assert(token && !txn.notified);
    assert(!WmGeometryTxnOffer(&txn, state, 7, epoch, 5));
    assert(txn.token == token);
    assert(WmGeometryTxnLive(&txn, 7, epoch, 4));
    assert(WmGeometryTxnLive(&txn, 7, epoch, 13));
    assert(!WmGeometryTxnLive(&txn, 7, epoch, 14));
    assert(!WmGeometryTxnLive(&txn, 7, epoch - 1, 10));
    assert(!WmGeometryTxnLive(&txn, 8, epoch, 10));
    assert(WmGeometryTxnSameState(&txn, 7, state));

    NovaWmGeometryState changed = *state;
    changed.frame.w++;
    assert(!WmGeometryTxnSameState(&txn, 7, &changed));
    changed = *state;
    changed.restore.x++;
    assert(!WmGeometryTxnSameState(&txn, 7, &changed));
    changed = *state;
    changed.work.y++;
    assert(!WmGeometryTxnSameState(&txn, 7, &changed));
    changed = *state;
    changed.window++;
    assert(!WmGeometryTxnSameState(&txn, 7, &changed));
    changed = *state;
    changed.flags ^= NOVA_WM_GEOMETRY_SNAPPED;
    assert(!WmGeometryTxnSameState(&txn, 7, &changed));
    assert(!WmGeometryTxnSameState(&txn, 8, state));

    txn.notified = true;
    WmGeometryTxnClear(&txn);
    assert(!txn.token && !txn.notified && !WmGeometryTxnSameState(&txn, 7, state));
    assert(WmGeometryTxnOffer(&txn, state, 7, epoch + 1, 12));
    assert(txn.token != token && !WmGeometryTxnLive(&txn, 7, epoch, 13));
    WmGeometryTxnClear(&txn);
    txn.serial = UINT64_MAX;
    assert(WmGeometryTxnOffer(&txn, state, 7, epoch + 1, 12) && txn.token == 1);
}

int main(void)
{
    NovaWmGeometryState state = {
        .window = 42, .frame = { -790, -63, 470, 354 },
        .restore = { -1560, -120, 500, 340 }, .work = { -1080, -70, 1081, 730 },
    };
    verify_decisions(state);
    verify_lifecycle(&state);
    return 0;
}
