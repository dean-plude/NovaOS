#include "geometry_txn.h"
#include "geometry.h"

static bool same_rect(NovaWmGeometryRect a, NovaWmGeometryRect b)
{
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static bool valid_rect(NovaWmGeometryRect r)
{
    /* The compositor handles logical desktop rectangles. Bounds also keep
     * all signed coordinate arithmetic in WmGeometryClampTitle defined. */
    const int32_t bound = INT32_MAX / 4;
    return r.x >= -bound && r.x <= bound && r.y >= -bound && r.y <= bound &&
           r.w > 0 && r.w <= bound && r.h > 0 && r.h <= bound;
}

static bool valid_state(const NovaWmGeometryState *s)
{
    return s->window && !(s->flags & ~(NOVA_WM_GEOMETRY_MAXIMIZED | NOVA_WM_GEOMETRY_SNAPPED)) &&
           s->flags != (NOVA_WM_GEOMETRY_MAXIMIZED | NOVA_WM_GEOMETRY_SNAPPED) &&
           valid_rect(s->frame) && valid_rect(s->restore) && valid_rect(s->work);
}

bool WmGeometryDecide(const NovaWmGeometryState *s, NovaWmGeometryDecision *d)
{
    if (!valid_state(s)) return false;
    GdiRect work = { s->work.x, s->work.y, s->work.w, s->work.h };
    GdiRect frame = work;
    uint32_t action = NOVA_WM_GEOMETRY_MAXIMIZE;
    if (s->flags & NOVA_WM_GEOMETRY_MAXIMIZED) {
        NovaWmGeometryRect r = s->restore;
        frame = WmGeometryClampTitle(RECT(r.x, r.y, r.w, r.h), work);
        action = NOVA_WM_GEOMETRY_RESTORE;
    }
    *d = (NovaWmGeometryDecision){
        .window = s->window, .action = action,
        .frame = { frame.x, frame.y, frame.w, frame.h },
    };
    return true;
}

bool WmGeometryVerifyDecision(const NovaWmGeometryState *s, const NovaWmGeometryDecision *d)
{
    NovaWmGeometryDecision expected;
    return WmGeometryDecide(s, &expected) && expected.window == d->window &&
           expected.action == d->action && same_rect(expected.frame, d->frame);
}

bool WmGeometryTxnOffer(WmGeometryTxn *txn, const NovaWmGeometryState *s,
                        uint32_t session, uint64_t epoch, uint64_t now)
{
    if (txn->token || !session || !epoch || now > UINT64_MAX - WM_GEOMETRY_TIMEOUT_TICKS || !valid_state(s))
        return false;
    if (++txn->serial == 0) ++txn->serial;
    txn->token = txn->serial;
    txn->session = session;
    txn->epoch = epoch;
    txn->deadline = now + WM_GEOMETRY_TIMEOUT_TICKS;
    txn->notified = false;
    txn->state = *s;
    return true;
}

bool WmGeometryTxnLive(const WmGeometryTxn *txn, uint32_t session, uint64_t epoch, uint64_t now)
{
    return txn->token && txn->session == session && txn->epoch == epoch && now < txn->deadline;
}

bool WmGeometryTxnSameState(const WmGeometryTxn *txn, uint32_t session, const NovaWmGeometryState *s)
{
    const NovaWmGeometryState *old = &txn->state;
    return txn->token && txn->session == session && old->window == s->window && old->flags == s->flags &&
           same_rect(old->frame, s->frame) && same_rect(old->restore, s->restore) && same_rect(old->work, s->work);
}

void WmGeometryTxnClear(WmGeometryTxn *txn)
{
    txn->token = 0;
    txn->notified = false;
}
