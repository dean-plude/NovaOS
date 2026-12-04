/* Ordinary dock and tray paint state for the private compositor protocol. */
#pragma once

#include "nova_wm_icon.h"
#include "nova_wm_tray.h"

#define NOVA_WM_DOCK_MAX_ITEMS 17
#define NOVA_WM_DOCK_ICON_SIDE 28

enum {
    NOVA_WM_DOCK_START = 0,
    NOVA_WM_DOCK_SEARCH = 1,
    NOVA_WM_DOCK_APP = 2,
    NOVA_WM_DOCK_TASK = 3,
};

enum {
    NOVA_WM_DOCK_LIFTED    = 1u << 0,
    NOVA_WM_DOCK_LIT       = 1u << 1,
    NOVA_WM_DOCK_SEPARATOR = 1u << 2,
    NOVA_WM_DOCK_RUNNING   = 1u << 3,
    NOVA_WM_DOCK_FOCUSED   = 1u << 4,
    NOVA_WM_DOCK_ICON_SCALE_SHIFT = 8,
    NOVA_WM_DOCK_ICON_SCALE_MASK = 0xffu << NOVA_WM_DOCK_ICON_SCALE_SHIFT,
};

enum { NOVA_WM_DOCK_TOOLTIP = 1u << 0 };

typedef struct NovaWmDockItemPaint {
    NovaWmTrayRect rect;
    uint32_t kind, flags;
    NovaWmIconPaint icon;
} NovaWmDockItemPaint;

typedef struct NovaWmDockPaint {
    NovaWmTrayRect panel;
    NovaWmTrayPaint tray;
    uint32_t count, accent;
    int32_t tooltip_center;
    uint32_t flags;
    char tooltip[64];
    NovaWmDockItemPaint items[NOVA_WM_DOCK_MAX_ITEMS];
} NovaWmDockPaint;

_Static_assert(offsetof(NovaWmDockItemPaint, icon) == 24, "WM dock icon layout");
_Static_assert(sizeof(NovaWmDockItemPaint) == 40, "WM dock item ABI");
_Static_assert(offsetof(NovaWmDockPaint, tray) == 16, "WM dock tray layout");
_Static_assert(offsetof(NovaWmDockPaint, count) == 168, "WM dock count layout");
_Static_assert(offsetof(NovaWmDockPaint, items) == 248, "WM dock items layout");
_Static_assert(sizeof(NovaWmDockPaint) == 928, "WM dock paint ABI");
