/* Alt+Tab visuals shared by desktop compositors. */
#pragma once

#include "../gdi/gdi.h"
#include "../../include/nova_wm_switcher.h"

#define SWITCHER_CARD_WIDTH 168

typedef void (*SwitcherDrawIcon)(void *context, uint32_t window_id, GdiRect icon);

/* The callback replays the resolved icon in its original card paint order. */
void SwitcherPaint(const NovaWmSwitcherPaint *snapshot, SwitcherDrawIcon draw, void *context);
