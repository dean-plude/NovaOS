/* Exact raise ordering for supported ordinary foreground requests. */
#pragma once

#include <stdbool.h>
#include "../../include/nova_wm_activation.h"

#define WM_ACTIVATION_TIMEOUT_TICKS 2

bool WmActivationCanOffer(const NovaWmActivationState *state);
bool WmActivationDecide(const NovaWmActivationState *state, NovaWmActivationDecision *decision);
bool WmActivationVerifyDecision(const NovaWmActivationState *state, const NovaWmActivationDecision *decision);
