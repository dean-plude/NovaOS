#include "geometry_txn.h"
#include "geometry.h"

static bool same_rect(NovaWmGeometryRect a, NovaWmGeometryRect b)
{
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static bool valid_coord(int32_t n)
{
    /* Leave headroom for deltas and sums in the existing geometry policy. */
    const int32_t bound = INT32_MAX / 16;
    return n >= -bound && n <= bound;
}

static bool valid_rect(NovaWmGeometryRect r)
{
    return valid_coord(r.x) && valid_coord(r.y) &&
           r.w > 0 && valid_coord(r.w) && r.h > 0 && valid_coord(r.h);
}

static bool keyboard_snap(uint32_t kind)
{
    return kind >= NOVA_WM_GEOMETRY_SNAP_LEFT && kind <= NOVA_WM_GEOMETRY_SNAP_DOWN;
}

static bool valid_state(const NovaWmGeometryState *s)
{
    const NovaWmGeometryRect empty = {0};
    if (!s->window || !valid_rect(s->frame) || !valid_rect(s->restore) || !valid_rect(s->work))
        return false;
    bool keyboard = keyboard_snap(s->kind);
    if (s->kind == NOVA_WM_GEOMETRY_CAPTION || keyboard)
        return (s->flags == 0 || s->flags == NOVA_WM_GEOMETRY_MAXIMIZED ||
                s->flags == NOVA_WM_GEOMETRY_SNAPPED) &&
               (s->kind != NOVA_WM_GEOMETRY_SNAP_DOWN || s->flags) &&
               (!keyboard || s->work.w >= 2) &&
               (keyboard ? valid_rect(s->start) : same_rect(s->start, empty)) &&
               !s->edges && !s->x && !s->y && !s->anchor_x && !s->anchor_y;
    if (s->flags || !valid_coord(s->x) || !valid_coord(s->y) ||
        !valid_coord(s->anchor_x) || !valid_coord(s->anchor_y))
        return false;
    if (s->kind == NOVA_WM_GEOMETRY_DRAG_SAMPLE)
        return !s->edges && same_rect(s->start, empty);
    return s->kind == NOVA_WM_GEOMETRY_RESIZE_SAMPLE && valid_rect(s->start) &&
           s->edges && !(s->edges & ~(WM_EDGE_L | WM_EDGE_R | WM_EDGE_T | WM_EDGE_B));
}

static GdiRect gdi_rect(NovaWmGeometryRect r)
{
    return RECT(r.x, r.y, r.w, r.h);
}

bool WmGeometryDecide(const NovaWmGeometryState *s, NovaWmGeometryDecision *d)
{
    if (!valid_state(s)) return false;
    GdiRect work = gdi_rect(s->work);
    GdiRect frame = work;
    uint32_t action = NOVA_WM_GEOMETRY_MAXIMIZE;
    uint32_t snap = 0;
    if (s->kind == NOVA_WM_GEOMETRY_DRAG_SAMPLE) {
        WmDragGeometry drag = WmGeometryDrag(gdi_rect(s->frame), work, s->x, s->y,
                                             s->anchor_x, s->anchor_y, true);
        frame = drag.frame;
        snap = drag.snap;
        action = NOVA_WM_GEOMETRY_MOVE;
    } else if (s->kind == NOVA_WM_GEOMETRY_RESIZE_SAMPLE) {
        frame = WmGeometryResize(gdi_rect(s->start), work, s->edges, s->x - s->anchor_x, s->y - s->anchor_y);
        action = NOVA_WM_GEOMETRY_RESIZE;
    } else if (keyboard_snap(s->kind)) {
        if (s->kind == NOVA_WM_GEOMETRY_SNAP_LEFT)
            snap = (s->flags & NOVA_WM_GEOMETRY_SNAPPED) && s->frame.x > work.x ? WM_SNAP_RESTORE : WM_SNAP_LEFT;
        else if (s->kind == NOVA_WM_GEOMETRY_SNAP_RIGHT)
            snap = (s->flags & NOVA_WM_GEOMETRY_SNAPPED) && s->frame.x == work.x ? WM_SNAP_RESTORE : WM_SNAP_RIGHT;
        else
            snap = s->kind == NOVA_WM_GEOMETRY_SNAP_UP ? WM_SNAP_MAX : WM_SNAP_RESTORE;
        if (snap == WM_SNAP_RESTORE) {
            frame = WmGeometryClampTitle(gdi_rect(s->restore), gdi_rect(s->start));
            action = NOVA_WM_GEOMETRY_RESTORE;
        } else if (snap != WM_SNAP_MAX) {
            frame = WmGeometrySnapTarget(work, snap);
            action = NOVA_WM_GEOMETRY_TILE;
        }
        if (action != NOVA_WM_GEOMETRY_TILE) snap = 0;
    } else if (s->flags & NOVA_WM_GEOMETRY_MAXIMIZED) {
        frame = WmGeometryClampTitle(gdi_rect(s->restore), work);
        action = NOVA_WM_GEOMETRY_RESTORE;
    }
    *d = (NovaWmGeometryDecision){
        .window = s->window, .action = action,
        .frame = { frame.x, frame.y, frame.w, frame.h },
        .snap = snap,
    };
    return true;
}

bool WmGeometryVerifyDecision(const NovaWmGeometryState *s, const NovaWmGeometryDecision *d)
{
    NovaWmGeometryDecision expected;
    return WmGeometryDecide(s, &expected) && expected.window == d->window &&
           expected.action == d->action && expected.snap == d->snap && !d->reserved &&
           same_rect(expected.frame, d->frame);
}

bool WmGeometryTxnBegin(WmGeometryTxn *txn, uint32_t session, uint64_t epoch,
                        uint64_t now, uint64_t timeout)
{
    if (txn->token || !session || !epoch || !timeout || now > UINT64_MAX - timeout)
        return false;
    if (++txn->serial == 0) ++txn->serial;
    txn->token = txn->serial;
    txn->session = session;
    txn->epoch = epoch;
    txn->deadline = now + timeout;
    txn->notified = false;
    return true;
}

bool WmGeometryTxnOffer(WmGeometryTxn *txn, const NovaWmGeometryState *s,
                        uint32_t session, uint64_t epoch, uint64_t now)
{
    if (!valid_state(s)) return false;
    uint64_t timeout = s->kind == NOVA_WM_GEOMETRY_CAPTION || keyboard_snap(s->kind)
                     ? WM_GEOMETRY_TIMEOUT_TICKS : WM_GEOMETRY_MOTION_TICKS;
    if (!WmGeometryTxnBegin(txn, session, epoch, now, timeout)) return false;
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
           same_rect(old->frame, s->frame) && same_rect(old->restore, s->restore) && same_rect(old->work, s->work) &&
           old->kind == s->kind && old->edges == s->edges && same_rect(old->start, s->start) &&
           old->x == s->x && old->y == s->y && old->anchor_x == s->anchor_x && old->anchor_y == s->anchor_y;
}

void WmGeometryTxnClear(WmGeometryTxn *txn)
{
    txn->token = 0;
    txn->notified = false;
}
