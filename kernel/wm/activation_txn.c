#include "activation_txn.h"

#define SLOTS NOVA_WM_FOCUS_MAX_SLOTS
#define UNSHOWN_TARGET (NOVA_WM_ACTIVATION_HIDDEN_TARGET | NOVA_WM_ACTIVATION_RESTORE_TARGET)

static int find_id(const NovaWmActivationState *s, uint32_t id)
{
    for (int i = 0; i < SLOTS; i++)
        if ((uint32_t)s->slots[i].id == id) return i;
    return -1;
}

static bool can_raise(const NovaWmFocusSlot *w)
{
    return !(w->flags & (WM_STACK_POPUP | WM_STACK_DISABLED | WM_STACK_NO_ACTIVATE));
}

static bool is_shown(const NovaWmFocusSlot *w)
{
    return (w->flags & (WM_STACK_VISIBLE | WM_STACK_MINIMIZED)) == WM_STACK_VISIBLE;
}

static bool valid_state(const NovaWmActivationState *s)
{
    if (!s->target || s->target > INT32_MAX || s->count != SLOTS ||
        s->next_z <= 0 || s->next_z > INT32_MAX - SLOTS)
        return false;
    for (int i = 0; i < SLOTS; i++) {
        const NovaWmFocusSlot *w = &s->slots[i];
        if (!w->id) {
            if (w->owner || w->z || w->flags) return false;
            continue;
        }
        if (w->id < 0 || w->owner < 0 || w->z >= s->next_z ||
            !(w->flags & WM_STACK_USED) ||
            w->flags & ~(WM_STACK_USED | WM_STACK_VISIBLE | WM_STACK_MINIMIZED |
                         WM_STACK_POPUP | WM_STACK_DISABLED | WM_STACK_NO_ACTIVATE |
                         UNSHOWN_TARGET) ||
            ((w->flags & UNSHOWN_TARGET) && (uint32_t)w->id != s->target) ||
            find_id(s, (uint32_t)w->id) != i)
            return false;
    }
    int active = s->active ? find_id(s, s->active) : -1;
    return !s->active || (active >= 0 && is_shown(&s->slots[active]));
}

bool WmActivationCanOffer(const NovaWmActivationState *s)
{
    if (!valid_state(s)) return false;
    int target = find_id(s, s->target);
    if (target < 0 || !can_raise(&s->slots[target])) return false;
    const NovaWmFocusSlot *w = &s->slots[target];
    uint32_t intent = w->flags & UNSHOWN_TARGET;
    uint32_t visible = w->flags & (WM_STACK_VISIBLE | WM_STACK_MINIMIZED);
    if ((intent && w->owner) || intent == UNSHOWN_TARGET ||
        (intent == NOVA_WM_ACTIVATION_HIDDEN_TARGET && visible) ||
        (intent == NOVA_WM_ACTIVATION_RESTORE_TARGET && visible != (WM_STACK_VISIBLE | WM_STACK_MINIMIZED)) ||
        (!intent && !is_shown(w)))
        return false;

    /* Reject missing, cyclic, or unusually deep owner chains before asking
     * the peer to plan a raise. Only the target's family must be raisable. */
    for (int i = 0; i < SLOTS; i++) {
        int owner = s->slots[i].owner;
        for (int depth = 0; owner; depth++) {
            int slot = find_id(s, (uint32_t)owner);
            if (slot < 0 || depth == 8) return false;
            if (i == target && (!can_raise(&s->slots[slot]) || !is_shown(&s->slots[slot])))
                return false;
            if (slot == target && (intent || !can_raise(&s->slots[i]))) return false;
            owner = s->slots[slot].owner;
        }
    }
    return true;
}

static void plan_raise(const NovaWmActivationState *s, int slot, uint32_t flags,
                       NovaWmActivationDecision *d, uint64_t *raised)
{
    d->raises[d->count++] = (NovaWmActivationRaise){ (uint32_t)s->slots[slot].id, flags };
    d->next_z++;
    *raised |= UINT64_C(1) << slot;
}

static void plan_owned(const NovaWmActivationState *s, int parent,
                       NovaWmActivationDecision *d, uint64_t *raised)
{
    for (;;) {
        int low = -1;
        for (int i = 0; i < SLOTS; i++) {
            const NovaWmFocusSlot *w = &s->slots[i];
            if (!w->id || w->owner != s->slots[parent].id || (*raised & (UINT64_C(1) << i))) continue;
            if (low < 0 || w->z < s->slots[low].z) low = i;
        }
        if (low < 0) return;
        plan_raise(s, low, 0, d, raised);
        plan_owned(s, low, d, raised);
    }
}

bool WmActivationDecide(const NovaWmActivationState *s, NovaWmActivationDecision *out)
{
    if (!WmActivationCanOffer(s)) return false;
    int target = find_id(s, s->target);
    int chain[8], count = 0, owner = s->slots[target].owner;
    while (owner) {
        int slot = find_id(s, (uint32_t)owner);
        chain[count++] = slot;
        owner = s->slots[slot].owner;
    }

    NovaWmActivationDecision d = { .target = s->target, .next_z = s->next_z };
    uint64_t raised = 0;
    while (count)
        plan_raise(s, chain[--count], NOVA_WM_ACTIVATION_SHOW, &d, &raised);
    plan_raise(s, target, NOVA_WM_ACTIVATION_SHOW, &d, &raised);
    /* Fresh ranks exceed every captured z. The legacy lowest-child
     * search therefore visits the remaining children in old slot order
     * for equal z, and visits each child's subtree before the next one. */
    plan_owned(s, target, &d, &raised);
    *out = d;
    return true;
}

bool WmActivationVerifyDecision(const NovaWmActivationState *s, const NovaWmActivationDecision *d)
{
    NovaWmActivationDecision expected;
    return WmActivationDecide(s, &expected) && !__builtin_memcmp(&expected, d, sizeof(expected));
}
