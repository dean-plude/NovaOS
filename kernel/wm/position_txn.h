/* Placement policy for a whole ordinary logical client rectangle. */
#pragma once

#include <stdbool.h>
#include "../../include/nova_wm_position.h"

#define WM_POSITION_TIMEOUT_TICKS 2

bool WmPositionDecide(const NovaWmPositionState *state, NovaWmPositionDecision *decision);
bool WmPositionVerifyDecision(const NovaWmPositionState *state, const NovaWmPositionDecision *decision);
bool WmPositionCanOffer(const NovaWmPositionState *state);
bool WmPositionSameState(const NovaWmPositionState *a, const NovaWmPositionState *b);
