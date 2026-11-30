/* Ordinary Start search paint state for the private compositor protocol. */
#pragma once

#include "nova_wm_icon.h"

#define NOVA_WM_START_MAX_RESULTS 9
#define NOVA_WM_START_RESULT_ICON_SIDE 32

enum { NOVA_WM_START_AURORA = 1u << 0 };
enum {
    NOVA_WM_START_RESULT_SELECTED = 1u << 0,
    NOVA_WM_START_RESULT_HOVERED  = 1u << 1,
};

enum {
    NOVA_WM_START_USER_HOVER  = 1u << 0,
    NOVA_WM_START_FILES_HOVER = 1u << 1,
    NOVA_WM_START_PREFS_HOVER = 1u << 2,
    NOVA_WM_START_POWER_HOVER = 1u << 3,
    NOVA_WM_START_ACCOUNT_PICTURE = 1u << 4,
};

enum {
    NOVA_WM_START_MORNING = 0,
    NOVA_WM_START_AFTERNOON = 1,
    NOVA_WM_START_EVENING = 2,
};

typedef struct NovaWmStartFooterPaint {
    uint32_t flags, greeting;
    char user[32], initials[4];
} NovaWmStartFooterPaint;

typedef struct NovaWmStartResultPaint {
    NovaWmIconPaint icon;
    uint32_t flags;
    char title[96], subtitle[96];
} NovaWmStartResultPaint;

typedef struct NovaWmStartSearchPaint {
    int32_t x, y, width, height;
    uint32_t count, accent, flags;
    char query[48];
    NovaWmStartFooterPaint footer;
    NovaWmStartResultPaint results[NOVA_WM_START_MAX_RESULTS];
} NovaWmStartSearchPaint;

_Static_assert(sizeof(NovaWmStartResultPaint) == 212, "WM Start result ABI");
_Static_assert(sizeof(NovaWmStartFooterPaint) == 44, "WM Start footer ABI");
_Static_assert(offsetof(NovaWmStartSearchPaint, footer) == 76, "WM Start footer layout");
_Static_assert(offsetof(NovaWmStartSearchPaint, results) == 120, "WM Start results layout");
_Static_assert(sizeof(NovaWmStartSearchPaint) == 2028, "WM Start search ABI");
