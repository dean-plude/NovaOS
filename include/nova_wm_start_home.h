/* Ordinary Start Home paint state for the private compositor protocol. */
#pragma once

#include "nova_wm_start_search.h"

#define NOVA_WM_START_HOME_MAX_ITEMS 29
#define NOVA_WM_START_HOME_MAX_ICON 44
#define NOVA_WM_START_HOME_MAX_ARGB 16

enum {
    NOVA_WM_START_HOME_PINNED,
    NOVA_WM_START_HOME_PROGRAM,
    NOVA_WM_START_HOME_RECENT,
};

enum { NOVA_WM_START_HOME_HOVER = 1u << 0 };
enum { NOVA_WM_START_HOME_EMPTY_RECENTS = 1u << 1 };

typedef struct NovaWmStartHomeItem {
    int32_t x, y, width;
    uint32_t section, flags;
    NovaWmIconPaint icon;
    char name[48], subtitle[256];
} NovaWmStartHomeItem;

typedef struct NovaWmStartHomePaint {
    int32_t x, y, width, height;
    uint32_t count, flags, accent;
    int32_t heading[3];  /* panel-wide section headings, zero when absent */
    NovaWmStartFooterPaint footer;
    NovaWmStartHomeItem items[NOVA_WM_START_HOME_MAX_ITEMS];
} NovaWmStartHomePaint;

_Static_assert(sizeof(NovaWmStartHomeItem) == 340, "WM Start Home item ABI");
_Static_assert(offsetof(NovaWmStartHomePaint, items) == 84, "WM Start Home item layout");
_Static_assert(sizeof(NovaWmStartHomePaint) == 9944, "WM Start Home paint ABI");
