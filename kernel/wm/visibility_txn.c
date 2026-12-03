#include "visibility_txn.h"
#include "focus_txn.h"

bool WmVisibilityDecide(const NovaWmVisibilityState *s, NovaWmVisibilityDecision *d)
{
    if (s->reserved || !WmVisibilityActionValid(s->action))
        return false;
    NovaWmFocusDecision focus;
    if (!WmFocusDecide(&s->focus, &focus)) return false;
    *d = (NovaWmVisibilityDecision){ .source = focus.source, .target = focus.target, .action = s->action };
    return true;
}

bool WmVisibilityVerifyDecision(const NovaWmVisibilityState *s, const NovaWmVisibilityDecision *d)
{
    NovaWmVisibilityDecision expected;
    return WmVisibilityDecide(s, &expected) && !d->reserved &&
           expected.source == d->source && expected.target == d->target && expected.action == d->action;
}
