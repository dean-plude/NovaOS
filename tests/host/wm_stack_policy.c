#include <assert.h>
#include <stdint.h>

#include "../../kernel/wm/stack_policy.h"

enum { SLOTS = 64 };

static bool legacy_shown(const WmStackSlot *w)
{
    return (w->flags & WM_STACK_USED) && (w->flags & WM_STACK_VISIBLE) &&
           !(w->flags & WM_STACK_MINIMIZED);
}

static int legacy_top(const WmStackSlot *w, int except, bool focus)
{
    int best = -1;
    for (int i = 0; i < SLOTS; i++) {
        if (i == except || !legacy_shown(&w[i]) || (w[i].flags & WM_STACK_POPUP) ||
            (focus && (w[i].flags & WM_STACK_NO_ACTIVATE))) continue;
        if (best < 0 || w[i].z > w[best].z) best = i;
    }
    return best;
}

static int legacy_by_id(const WmStackSlot *w, int id)
{
    if (id)
        for (int i = 0; i < SLOTS; i++)
            if ((w[i].flags & WM_STACK_USED) && w[i].id == id) return i;
    return -1;
}

static int legacy_after_removal(const WmStackSlot *w, int gone, int owner)
{
    int o = legacy_by_id(w, owner);
    return o >= 0 && o != gone && legacy_shown(&w[o]) && !(w[o].flags & WM_STACK_DISABLED) ?
           o : legacy_top(w, gone, true);
}

static int legacy_restore(const WmStackSlot *w, int saved)
{
    int f = legacy_by_id(w, saved);
    if (f < 0 || !legacy_shown(&w[f])) f = legacy_top(w, -1, true);
    return f;
}

static int legacy_modal(const WmStackSlot *w, int start)
{
    for (int depth = 0; start >= 0 && (w[start].flags & WM_STACK_DISABLED) && depth < 8; depth++) {
        int best = -1;
        for (int j = 0; j < SLOTS; j++)
            if ((w[j].flags & WM_STACK_USED) && w[j].owner == w[start].id &&
                legacy_shown(&w[j]) && !(w[j].flags & WM_STACK_POPUP) &&
                (best < 0 || w[j].z > w[best].z))
                best = j;
        if (best < 0) return -1;
        start = best;
    }
    return start;
}

static uint32_t next(uint32_t *state)
{
    *state = *state * UINT32_C(1664525) + UINT32_C(1013904223);
    return *state >> 16;
}

static void compare_tables(void)
{
    uint32_t state = 1;
    for (int trial = 0; trial < 512; trial++) {
        WmStackSlot w[SLOTS];
        for (int i = 0; i < SLOTS; i++) {
            w[i] = (WmStackSlot){
                .id = i + 1, .owner = (int)(next(&state) % (SLOTS + 1)),
                .z = (int)(next(&state) % 24) - 12, .flags = next(&state) % 64,
            };
        }
        assert(WmStackTop(w, SLOTS) == legacy_top(w, -1, false));
        assert(WmStackFocusAfterRemoval(w, SLOTS, -1, 0) == legacy_top(w, -1, true));
        assert(WmStackRestoreFocus(w, SLOTS, SLOTS + 1) == legacy_restore(w, SLOTS + 1));
        for (int i = 0; i < SLOTS; i++) {
            assert(WmStackRestoreFocus(w, SLOTS, i + 1) == legacy_restore(w, i + 1));
            assert(WmStackModalTarget(w, SLOTS, i) == legacy_modal(w, i));
            assert(WmStackFocusAfterRemoval(w, SLOTS, i, w[i].owner) ==
                   legacy_after_removal(w, i, w[i].owner));
        }
    }
}

static void modal_limits(void)
{
    const uint32_t shown = WM_STACK_USED | WM_STACK_VISIBLE;
    WmStackSlot w[SLOTS] = {0};
    assert(WmStackTop(w, SLOTS) == -1);
    assert(WmStackRestoreFocus(w, SLOTS, 0) == -1);
    for (int i = 0; i < 10; i++)
        w[i] = (WmStackSlot){ i + 1, i, 5, shown | WM_STACK_DISABLED };
    w[10] = (WmStackSlot){ 11, 1, 10, shown | WM_STACK_POPUP };
    w[11] = (WmStackSlot){ 12, 1, 5, shown };

    assert(WmStackTop(w, SLOTS) == 0);
    assert(WmStackModalTarget(w, SLOTS, 0) == 8);
    assert(WmStackFocusAfterRemoval(w, SLOTS, 0, 12) == 11);
    w[11].flags |= WM_STACK_NO_ACTIVATE;
    assert(WmStackFocusAfterRemoval(w, SLOTS, 0, 12) == 11);
    assert(WmStackRestoreFocus(w, SLOTS, 12) == 11);
    w[11].flags |= WM_STACK_MINIMIZED;
    assert(WmStackRestoreFocus(w, SLOTS, 12) == 0);
    w[1].owner = 0;
    assert(WmStackModalTarget(w, SLOTS, 0) == -1);
    assert(WmStackModalTarget(w, SLOTS, -1) == -1);
    assert(WmStackModalTarget(w, SLOTS, SLOTS) == -1);
}

int main(void)
{
    assert(WmStackKey(true, INT32_MIN) > WmStackKey(false, INT32_MAX));
    assert(WmStackKey(false, INT32_MIN) == INT32_MIN);
    assert(WmStackKey(true, INT32_MAX) == (INT64_C(1) << 40) + INT32_MAX);
    compare_tables();
    modal_limits();
    return 0;
}
