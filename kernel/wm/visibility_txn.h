/* Active window visibility and successor focus. */
#pragma once

#include <stdbool.h>
#include "../../include/nova_wm_visibility.h"

#define WM_VISIBILITY_TIMEOUT_TICKS 2

bool WmVisibilityDecide(const NovaWmVisibilityState *state, NovaWmVisibilityDecision *decision);
bool WmVisibilityVerifyDecision(const NovaWmVisibilityState *state, const NovaWmVisibilityDecision *decision);
