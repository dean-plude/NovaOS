#include "focus_txn.h"
#include "stack_policy.h"

bool WmFocusDecide(const NovaWmFocusState *s, NovaWmFocusDecision *d)
{
    if (!s->source || s->source > INT32_MAX || s->count != NOVA_WM_FOCUS_MAX_SLOTS) return false;
    int source = -1;
    for (int i = 0; i < NOVA_WM_FOCUS_MAX_SLOTS; i++) {
        const NovaWmFocusSlot *slot = &s->slots[i];
        if (!slot->id) {
            if (slot->owner || slot->z || slot->flags) return false;
            continue;
        }
        const uint32_t shown = WM_STACK_USED | WM_STACK_VISIBLE;
        if (slot->id < 0 || slot->owner ||
            (slot->flags & ~WM_STACK_NO_ACTIVATE) != shown)
            return false;
        if ((uint32_t)slot->id == s->source) {
            if (source >= 0 || (slot->flags & WM_STACK_NO_ACTIVATE)) return false;
            source = i;
        }
    }
    if (source < 0) return false;
    int next = WmStackFocusAfterRemoval(s->slots, NOVA_WM_FOCUS_MAX_SLOTS, source, 0);
    *d = (NovaWmFocusDecision){ .source = s->source, .target = next >= 0 ? (uint32_t)s->slots[next].id : 0 };
    return true;
}

bool WmFocusVerifyDecision(const NovaWmFocusState *s, const NovaWmFocusDecision *d)
{
    NovaWmFocusDecision expected;
    return WmFocusDecide(s, &expected) && d->source == expected.source && d->target == expected.target;
}
