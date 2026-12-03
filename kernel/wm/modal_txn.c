#include "modal_txn.h"
#include "stack_policy.h"

bool WmModalDecide(const NovaWmModalState *s, NovaWmModalDecision *d)
{
    if (!s->source || s->source > INT32_MAX || s->count != NOVA_WM_FOCUS_MAX_SLOTS)
        return false;

    const uint32_t required = WM_STACK_USED | WM_STACK_VISIBLE | WM_STACK_DISABLED;
    const uint32_t relevant = required | WM_STACK_MINIMIZED | WM_STACK_POPUP;
    int source = -1;
    for (int i = 0; i < NOVA_WM_FOCUS_MAX_SLOTS; i++) {
        if ((uint32_t)s->slots[i].id != s->source) continue;
        if (source >= 0 || s->slots[i].owner || (s->slots[i].flags & relevant) != required)
            return false;
        source = i;
    }
    if (source < 0) return false;

    int next = WmStackModalTarget(s->slots, NOVA_WM_FOCUS_MAX_SLOTS, source);
    *d = (NovaWmModalDecision){ .source = s->source, .target = next < 0 ? 0 : (uint32_t)s->slots[next].id };
    return true;
}

static bool same_state(const NovaWmModalState *a, const NovaWmModalState *b)
{
    if (a->source != b->source || a->count != b->count) return false;
    for (int i = 0; i < NOVA_WM_FOCUS_MAX_SLOTS; i++) {
        const NovaWmFocusSlot *x = &a->slots[i], *y = &b->slots[i];
        if (x->id != y->id || x->owner != y->owner || x->z != y->z || x->flags != y->flags)
            return false;
    }
    return true;
}

bool WmModalTxnAccept(WmGeometryTxn *txn, uint32_t session, uint64_t epoch,
                      uint64_t token, uint64_t now, const NovaWmModalState *offered,
                      const NovaWmModalState *current, const NovaWmModalDecision *decision)
{
    NovaWmModalDecision expected;
    if (txn->token != token || !WmGeometryTxnLive(txn, session, epoch, now) ||
        !same_state(offered, current) || !WmModalDecide(offered, &expected) ||
        decision->source != expected.source || decision->target != expected.target)
        return false;
    WmGeometryTxnClear(txn);
    return true;
}
