#include "stack_policy.h"

static bool shown(const WmStackSlot *slot)
{
    return (slot->flags & (WM_STACK_USED | WM_STACK_VISIBLE | WM_STACK_MINIMIZED)) ==
           (WM_STACK_USED | WM_STACK_VISIBLE);
}

static int by_id(const WmStackSlot *slots, int count, int id)
{
    if (!id) return -1;
    for (int i = 0; i < count; i++)
        if ((slots[i].flags & WM_STACK_USED) && slots[i].id == id) return i;
    return -1;
}

static int top(const WmStackSlot *slots, int count, int except, int parent, uint32_t skip)
{
    int best = -1;
    for (int i = 0; i < count; i++) {
        const WmStackSlot *slot = &slots[i];
        if (i == except || !shown(slot) || (slot->flags & (WM_STACK_POPUP | skip))) continue;
        if (parent >= 0 && slot->owner != slots[parent].id) continue;
        if (best < 0 || slot->z > slots[best].z) best = i;
    }
    return best;
}

int WmStackTop(const WmStackSlot *slots, int count)
{
    return top(slots, count, -1, -1, 0);
}

int WmStackFocusAfterRemoval(const WmStackSlot *slots, int count, int removed, int owner)
{
    int preferred = by_id(slots, count, owner);
    if (preferred >= 0 && preferred != removed &&
        shown(&slots[preferred]) && !(slots[preferred].flags & WM_STACK_DISABLED))
        return preferred;
    return top(slots, count, removed, -1, WM_STACK_NO_ACTIVATE);
}

int WmStackRestoreFocus(const WmStackSlot *slots, int count, int saved)
{
    int previous = by_id(slots, count, saved);
    if (previous >= 0 && shown(&slots[previous])) return previous;
    return top(slots, count, -1, -1, WM_STACK_NO_ACTIVATE);
}

int WmStackModalTarget(const WmStackSlot *slots, int count, int start)
{
    if (start < 0 || start >= count) return -1;
    int target = start;
    for (int depth = 0; depth < 8 && target >= 0 && (slots[target].flags & WM_STACK_DISABLED); depth++)
        target = top(slots, count, -1, target, 0);
    return target;
}
