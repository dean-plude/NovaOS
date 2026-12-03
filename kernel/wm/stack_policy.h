/* Focus and stack decisions over one ordered snapshot of the window table. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "../../include/nova_wm_focus.h"

typedef NovaWmFocusSlot WmStackSlot;

/* These decisions return a slot in the same snapshot, or -1. Scan in slot
 * order to keep the original tie-breaker. The caller owns the state. */
int WmStackTop(const WmStackSlot *slots, int count);
int WmStackFocusAfterRemoval(const WmStackSlot *slots, int count, int removed, int owner);
int WmStackRestoreFocus(const WmStackSlot *slots, int count, int saved);
int WmStackModalTarget(const WmStackSlot *slots, int count, int start);

/* Painting and hit tests put popups above all ordinary windows. */
static inline int64_t WmStackKey(bool popup, int32_t z)
{
    return (popup ? INT64_C(1) << 40 : 0) + z;
}
