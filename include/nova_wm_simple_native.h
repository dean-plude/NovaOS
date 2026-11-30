/* Private content snapshots for stock informational windows. */
#pragma once

#include "nova_wm_icon.h"

#define NOVA_WM_PLACEHOLDER_ICON_SIDE 48
#define NOVA_WM_PLACEHOLDER_ICON_PIXELS (4 * NOVA_WM_PLACEHOLDER_ICON_SIDE * NOVA_WM_PLACEHOLDER_ICON_SIDE)

typedef struct {
    NovaWmIconPaint icon;
    uint32_t pixels[NOVA_WM_PLACEHOLDER_ICON_PIXELS];
} NovaWmPlaceholderPaint;

typedef struct {
    char network[64];
} NovaWmNetworkPromptPaint;
