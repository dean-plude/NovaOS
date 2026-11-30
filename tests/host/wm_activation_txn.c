#include <assert.h>
#include <stdint.h>
#include <string.h>

#include "../../kernel/wm/activation_txn.h"
#include "../../kernel/wm/geometry_txn.h"

enum { SLOTS = NOVA_WM_FOCUS_MAX_SLOTS };

static int find_id(const NovaWmActivationState *s, uint32_t id)
{
    for (int i = 0; i < SLOTS; i++)
        if ((uint32_t)s->slots[i].id == id) return i;
    return -1;
}

/* Original wm.c selection after assigning the parent a fresh z. */
static void legacy_owned(NovaWmActivationState *s, int parent, int depth)
{
    if (depth > 8) return;
    for (;;) {
        int low = -1;
        for (int i = 0; i < SLOTS; i++) {
            NovaWmFocusSlot *w = &s->slots[i];
            if (!(w->flags & WM_STACK_USED) || w->owner != s->slots[parent].id ||
                i == parent || w->z > s->slots[parent].z) continue;
            if (low < 0 || w->z < s->slots[low].z) low = i;
        }
        if (low < 0) return;
        s->slots[low].z = s->next_z++;
        legacy_owned(s, low, depth + 1);
    }
}

static void show(NovaWmFocusSlot *w)
{
    w->flags |= WM_STACK_VISIBLE;
    w->flags &= ~WM_STACK_MINIMIZED;
}

static void legacy_activate(NovaWmActivationState *s)
{
    int target = find_id(s, s->target);
    int chain[8], count = 0;
    for (int id = s->slots[target].owner; id && count < 8; id = s->slots[chain[count-1]].owner)
        chain[count++] = find_id(s, (uint32_t)id);
    while (count) {
        NovaWmFocusSlot *w = &s->slots[chain[--count]];
        show(w);
        w->z = s->next_z++;
    }
    show(&s->slots[target]);
    s->slots[target].z = s->next_z++;
    s->active = s->target;
    legacy_owned(s, target, 0);
}

static void apply(NovaWmActivationState *s, const NovaWmActivationDecision *d)
{
    for (uint32_t i = 0; i < d->count; i++) {
        NovaWmFocusSlot *w = &s->slots[find_id(s, d->raises[i].window)];
        if (d->raises[i].flags & NOVA_WM_ACTIVATION_SHOW) show(w);
        w->z = s->next_z++;
    }
    assert(s->next_z == d->next_z);
    s->active = d->target;
}

static void verify(NovaWmActivationState s)
{
    NovaWmActivationDecision decision;
    assert(WmActivationCanOffer(&s));
    assert(WmActivationDecide(&s, &decision));
    assert(WmActivationVerifyDecision(&s, &decision));
    NovaWmActivationState a = s, b = s;
    apply(&a, &decision);
    legacy_activate(&b);
    assert(!memcmp(&a, &b, sizeof(a)));
    decision.next_z--;
    assert(!WmActivationVerifyDecision(&s, &decision));
}

static void test_family(void)
{
    const uint32_t shown = WM_STACK_USED | WM_STACK_VISIBLE;
    NovaWmActivationState s = { .target = 19, .active = 8, .next_z = 30, .count = SLOTS };
    s.slots[0] = (NovaWmFocusSlot){ .id = 8, .z = 13, .flags = shown };
    s.slots[1] = (NovaWmFocusSlot){ .id = 9, .z = 9, .flags = shown };
    s.slots[3] = (NovaWmFocusSlot){ .id = 19, .owner = 9, .z = 7, .flags = shown };
    s.slots[5] = (NovaWmFocusSlot){ .id = 20, .owner = 19, .z = 10, .flags = shown };
    s.slots[6] = (NovaWmFocusSlot){ .id = 23, .owner = 19, .z = 10, .flags = shown };
    s.slots[8] = (NovaWmFocusSlot){ .id = 30, .owner = 20, .z = 24, .flags = WM_STACK_USED };
    s.slots[13] = (NovaWmFocusSlot){ .id = 33, .owner = 19, .z = 11, .flags = shown | WM_STACK_MINIMIZED };
    verify(s);
    NovaWmActivationDecision d;
    assert(WmActivationDecide(&s, &d) && d.count == 6);
    assert(d.raises[0].window == 9 && d.raises[0].flags == NOVA_WM_ACTIVATION_SHOW);
    assert(d.raises[1].window == 19 && d.raises[1].flags == NOVA_WM_ACTIVATION_SHOW);
    assert(d.raises[2].window == 20 && !d.raises[2].flags);
    assert(d.raises[3].window == 30 && !d.raises[3].flags);
    assert(d.raises[4].window == 23 && !d.raises[4].flags);
    assert(d.raises[5].window == 33 && !d.raises[5].flags);
    d.raises[3].flags = NOVA_WM_ACTIVATION_SHOW;
    assert(!WmActivationVerifyDecision(&s, &d));

    s.slots[8].flags |= WM_STACK_POPUP;
    assert(!WmActivationCanOffer(&s));
    s.slots[8].flags = WM_STACK_USED;
    s.slots[1].flags |= WM_STACK_MINIMIZED;
    assert(!WmActivationCanOffer(&s));
    s.slots[1].flags = shown;
    s.slots[1].owner = 19;
    assert(!WmActivationCanOffer(&s));
    s.slots[1].owner = 777;
    assert(!WmActivationCanOffer(&s));
    s.slots[1].owner = 0;
    s.slots[8].flags |= WM_STACK_DISABLED;
    assert(!WmActivationCanOffer(&s));
    s.slots[8].flags = WM_STACK_USED;
    s.next_z = INT32_MAX;
    assert(!WmActivationCanOffer(&s));
}

static uint32_t next(uint32_t *state)
{
    *state = *state * UINT32_C(1664525) + UINT32_C(1013904223);
    return *state >> 16;
}

static void test_trees(void)
{
    uint32_t seed = 7;
    for (int trial = 0; trial < 512; trial++) {
        NovaWmActivationState s = { .next_z = 60, .count = SLOTS };
        for (int i = 0; i < SLOTS; i++) {
            /* Owner chains at most 3 levels deep, with stable slot ties. */
            int band = i / 16;
            int parent = band ? (band - 1) * 16 + 1 + (int)(next(&seed) % 16) : 0;
            s.slots[i] = (NovaWmFocusSlot){
                .id = i + 1, .owner = parent, .z = (int)(next(&seed) % 20),
                .flags = WM_STACK_USED | WM_STACK_VISIBLE,
            };
        }
        s.target = 1 + next(&seed) % SLOTS;
        s.active = 1 + next(&seed) % SLOTS;
        verify(s);
    }
}

static void test_first_show(void)
{
    const uint32_t shown = WM_STACK_USED | WM_STACK_VISIBLE;
    const uint32_t hidden_target = WM_STACK_USED | NOVA_WM_ACTIVATION_HIDDEN_TARGET;
    NovaWmActivationState s = { .target = 12, .active = 8, .next_z = 51, .count = SLOTS };
    s.slots[1] = (NovaWmFocusSlot){ .id = 8, .z = 15, .flags = shown };
    s.slots[2] = (NovaWmFocusSlot){ .id = 12, .z = 20, .flags = hidden_target };
    s.slots[3] = (NovaWmFocusSlot){ .id = 16, .z = 50, .flags = shown };
    verify(s);

    NovaWmActivationDecision decision;
    assert(WmActivationDecide(&s, &decision) && decision.count == 1 && decision.next_z == 52);
    assert(decision.raises[0].window == 12 && decision.raises[0].flags == NOVA_WM_ACTIVATION_SHOW);
    s.slots[2].flags = WM_STACK_USED;
    assert(!WmActivationVerifyDecision(&s, &decision));
    s.slots[2].flags = hidden_target | WM_STACK_VISIBLE;
    assert(!WmActivationCanOffer(&s));
    s.slots[2].flags = hidden_target | WM_STACK_MINIMIZED;
    assert(!WmActivationCanOffer(&s));
    s.slots[2].flags = hidden_target | WM_STACK_NO_ACTIVATE;
    assert(!WmActivationCanOffer(&s));
    s.slots[2].flags = hidden_target;
    s.slots[2].owner = 8;
    assert(!WmActivationCanOffer(&s));
    s.slots[2].owner = 0;
    s.slots[3].owner = 12;
    assert(!WmActivationCanOffer(&s));
    s.slots[3].owner = 0;
    s.slots[3].flags |= NOVA_WM_ACTIVATION_HIDDEN_TARGET;
    assert(!WmActivationCanOffer(&s));
}

static void test_shell_restore(void)
{
    const uint32_t shown = WM_STACK_USED | WM_STACK_VISIBLE;
    NovaWmActivationState s = { .target = 12, .active = 8, .next_z = 20, .count = SLOTS };
    s.slots[0] = (NovaWmFocusSlot){ .id = 8, .z = 17, .flags = shown };
    s.slots[1] = (NovaWmFocusSlot){ .id = 12, .z = 10, .flags = shown | WM_STACK_MINIMIZED |
                                                            NOVA_WM_ACTIVATION_RESTORE_TARGET };
    verify(s);
    s.slots[1].flags ^= WM_STACK_MINIMIZED;
    assert(!WmActivationCanOffer(&s));
    s.slots[1].flags ^= WM_STACK_MINIMIZED;
    s.slots[0].owner = 12;
    assert(!WmActivationCanOffer(&s));
}

static void test_lease(void)
{
    WmGeometryTxn txn = {0};
    const uint64_t epoch = UINT64_C(0x100000001);
    assert(WmGeometryTxnBegin(&txn, 1, epoch, 10, WM_ACTIVATION_TIMEOUT_TICKS));
    uint64_t activation = txn.token;
    assert(!WmGeometryTxnBegin(&txn, 1, epoch, 11, WM_GEOMETRY_TIMEOUT_TICKS));
    assert(WmGeometryTxnLive(&txn, 1, epoch, 11));
    assert(!WmGeometryTxnLive(&txn, 1, epoch, 12));
    assert(!WmGeometryTxnLive(&txn, 2, epoch, 11));
    assert(!WmGeometryTxnLive(&txn, 1, epoch + 1, 11));
    WmGeometryTxnClear(&txn);
    assert(!WmGeometryTxnLive(&txn, 1, epoch, 11));
    assert(WmGeometryTxnBegin(&txn, 1, epoch, 12, WM_GEOMETRY_TIMEOUT_TICKS));
    assert(txn.token != activation);
}

int main(void)
{
    test_family();
    test_trees();
    test_first_show();
    test_shell_restore();
    test_lease();
    return 0;
}
