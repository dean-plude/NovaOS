#include <assert.h>
#include <stddef.h>

#undef __unused
#undef __used
#include "../../kernel/wm/geometry_txn.h"
#include "../../kernel/wm/geometry.h"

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

static GdiRect unpack(NovaWmGeometryRect r)
{
    return RECT(r.x, r.y, r.w, r.h);
}

static NovaWmGeometryRect pack(GdiRect r)
{
    return (NovaWmGeometryRect){ r.x, r.y, r.w, r.h };
}

static void equal(GdiRect a, GdiRect b)
{
    assert(a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h);
}

static void verify_keyboard_snap(NovaWmGeometryState state)
{
    /* A tile uses the current monitor; restore clamps on the former monitor. */
    state.start = (NovaWmGeometryRect){ -1920, 0, 840, 970 };
    state.kind = NOVA_WM_GEOMETRY_SNAP_LEFT;
    NovaWmGeometryDecision decision;
    assert(WmGeometryDecide(&state, &decision) && decision.action == NOVA_WM_GEOMETRY_TILE);
    assert(decision.snap == WM_SNAP_LEFT);
    equal(unpack(decision.frame), RECT(-1080, -70, 540, 730));
    assert(WmGeometryVerifyDecision(&state, &decision));

    state.kind = NOVA_WM_GEOMETRY_SNAP_RIGHT;
    assert(WmGeometryDecide(&state, &decision) && decision.action == NOVA_WM_GEOMETRY_TILE);
    assert(decision.snap == WM_SNAP_RIGHT);
    equal(unpack(decision.frame), RECT(-540, -70, 541, 730));

    state.flags = NOVA_WM_GEOMETRY_SNAPPED;
    state.frame = decision.frame;
    state.kind = NOVA_WM_GEOMETRY_SNAP_LEFT;
    assert(WmGeometryDecide(&state, &decision) && decision.action == NOVA_WM_GEOMETRY_RESTORE);
    equal(unpack(decision.frame), RECT(-1560, 0, 500, 340));
    decision.snap = WM_SNAP_LEFT;
    assert(!WmGeometryVerifyDecision(&state, &decision));

    state.kind = NOVA_WM_GEOMETRY_SNAP_UP;
    assert(WmGeometryDecide(&state, &decision) && decision.action == NOVA_WM_GEOMETRY_MAXIMIZE);
    equal(unpack(decision.frame), unpack(state.work));
    state.kind = NOVA_WM_GEOMETRY_SNAP_DOWN;
    assert(WmGeometryDecide(&state, &decision) && decision.action == NOVA_WM_GEOMETRY_RESTORE);
    state.flags = 0;
    assert(!WmGeometryDecide(&state, &decision)); /* untiled Win+Down is minimize */
}

static void verify_motion_sequence(NovaWmGeometryState state, UINT32 kind, bool peer_first)
{
    const UINT32 session = 7;
    const UINT64 epoch = UINT64_C(0x100001234);
    GdiRect work = unpack(state.work), base = unpack(state.frame);
    state.kind = kind;
    state.x = work.x + 105;
    state.y = work.y + 170;
    if (kind == NOVA_WM_GEOMETRY_DRAG_SAMPLE) {
        state.anchor_x = 45;
        state.anchor_y = 13;
    } else {
        state.start = state.frame;
        state.edges = WM_EDGE_R | WM_EDGE_B;
        state.anchor_x = base.x + base.w;
        state.anchor_y = base.y + base.h;
    }

    WmGeometryTxn txn = {0};
    assert(WmGeometryTxnOffer(&txn, &state, session, epoch, 4));
    UINT64 previous_token = txn.token;
    assert(!WmGeometryTxnOffer(&txn, &state, session, epoch, 5));
    assert(WmGeometryTxnSameState(&txn, session, &state));
    assert(WmGeometryTxnLive(&txn, session, epoch, 5) == true);
    assert(WmGeometryTxnLive(&txn, session, epoch, 6) == false);

    NovaWmGeometryState changed = state;
    changed.anchor_x++;
    assert(!WmGeometryTxnSameState(&txn, session, &changed));
    changed = state;
    changed.start.y++;
    assert(!WmGeometryTxnSameState(&txn, session, &changed));
    changed = state;
    changed.edges ^= WM_EDGE_T;
    assert(!WmGeometryTxnSameState(&txn, session, &changed));

    NovaWmGeometryDecision proposal;
    assert(WmGeometryDecide(&state, &proposal));
    assert(WmGeometryVerifyDecision(&state, &proposal));
    proposal.reserved = 1;
    assert(!WmGeometryVerifyDecision(&state, &proposal));
    proposal.reserved = 0;
    proposal.snap ^= WM_SNAP_RIGHT;
    assert(!WmGeometryVerifyDecision(&state, &proposal));
    proposal.snap ^= WM_SNAP_RIGHT;

    /* Either the peer commits sample A before the next record, or its
     * fence commits A through the same policy before routing the record.
     * The mixed move/release record B then uses synchronous geometry. */
    UINT64 resolve = peer_first ? 5 : 6;
    assert(WmGeometryTxnLive(&txn, session, epoch, resolve) == peer_first);
    WmGeometryTxnClear(&txn);
    GdiRect a = unpack(proposal.frame);
    int release_x = work.x + 1, release_y = work.y + 180;
    GdiRect final, reference;
    if (kind == NOVA_WM_GEOMETRY_DRAG_SAMPLE) {
        assert(proposal.action == NOVA_WM_GEOMETRY_MOVE);
        WmDragGeometry first = WmGeometryDrag(base, work, state.x, state.y, state.anchor_x, state.anchor_y, true);
        equal(a, first.frame);
        assert(proposal.snap == (UINT32)first.snap);
        WmDragGeometry release = WmGeometryDrag(a, work, release_x, release_y, state.anchor_x, state.anchor_y, true);
        WmDragGeometry immediate = WmGeometryDrag(first.frame, work, release_x, release_y,
                                                   state.anchor_x, state.anchor_y, true);
        equal(release.frame, immediate.frame);
        assert(release.snap == immediate.snap && release.snap == WM_SNAP_LEFT);
        final = WmGeometrySnapTarget(work, release.snap);
        reference = WmGeometrySnapTarget(work, immediate.snap);
    } else {
        assert(proposal.action == NOVA_WM_GEOMETRY_RESIZE && proposal.snap == 0);
        GdiRect first = WmGeometryResize(base, work, state.edges, state.x - state.anchor_x, state.y - state.anchor_y);
        equal(a, first);
        final = WmGeometryResize(unpack(state.start), work, state.edges,
                                   release_x - state.anchor_x, release_y - state.anchor_y);
        reference = WmGeometryResize(base, work, state.edges, release_x - state.anchor_x, release_y - state.anchor_y);
    }
    equal(final, reference);
    assert(!WmGeometryTxnLive(&txn, session, epoch, 7));
    assert(!WmGeometryTxnSameState(&txn, session, &state));

    state.frame = pack(final);
    assert(WmGeometryTxnOffer(&txn, &state, session, epoch, 8));
    assert(txn.token != previous_token);   /* a late A cannot be the new gesture */
}

int main(void)
{
    NovaWmGeometryState state = {
        .window = 42, .frame = { -790, -63, 470, 354 },
        .restore = { -1560, -120, 500, 340 }, .work = { -1080, -70, 1081, 730 },
    };
    verify_decisions(state);
    verify_lifecycle(&state);
    verify_keyboard_snap(state);
    for (int peer = 0; peer <= 1; peer++) {
        verify_motion_sequence(state, NOVA_WM_GEOMETRY_DRAG_SAMPLE, peer);
        verify_motion_sequence(state, NOVA_WM_GEOMETRY_RESIZE_SAMPLE, peer);
    }
    return 0;
}
