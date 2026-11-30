/* Active window visibility and successor focus. */
#pragma once

#include <stdbool.h>
#include "../../include/nova_wm_visibility.h"

#define WM_VISIBILITY_TIMEOUT_TICKS 2

static inline bool WmVisibilityActionValid(uint32_t action)
{
    return action == NOVA_WM_VISIBILITY_HIDE || action == NOVA_WM_VISIBILITY_MINIMIZE ||
           action == NOVA_WM_VISIBILITY_DESTROY_HIDE;
}

bool WmVisibilityDecide(const NovaWmVisibilityState *state, NovaWmVisibilityDecision *decision);
bool WmVisibilityVerifyDecision(const NovaWmVisibilityState *state, const NovaWmVisibilityDecision *decision);
