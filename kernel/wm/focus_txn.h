/* Next focus after minimizing the source, over a bounded ordered snapshot. */
#pragma once

#include <stdbool.h>
#include "../../include/nova_wm_focus.h"

bool WmFocusDecide(const NovaWmFocusState *state, NovaWmFocusDecision *decision);
bool WmFocusVerifyDecision(const NovaWmFocusState *state, const NovaWmFocusDecision *decision);
