/* Private ordinary desktop workspace and icon paint state. */
#pragma once

#include "nova_wm_icon.h"

#define NOVA_WM_WORKSPACE_MAX_NAV 10
#define NOVA_WM_WORKSPACE_PINNED 4
#define NOVA_WM_WORKSPACE_SHORTCUTS 3
#define NOVA_WM_WORKSPACE_CARD_ASSETS (NOVA_WM_WORKSPACE_PINNED + NOVA_WM_WORKSPACE_SHORTCUTS)
#define NOVA_WM_WORKSPACE_MAX_BUILTINS 7
#define NOVA_WM_WORKSPACE_MAX_FILES 24
#define NOVA_WM_WORKSPACE_MAX_GRID (NOVA_WM_WORKSPACE_MAX_BUILTINS + NOVA_WM_WORKSPACE_MAX_FILES)
#define NOVA_WM_WORKSPACE_MAX_ASSETS (NOVA_WM_WORKSPACE_CARD_ASSETS + NOVA_WM_WORKSPACE_MAX_GRID)

enum { NOVA_WM_WORKSPACE_AURORA = 1u << 0 };
enum {
    NOVA_WM_WORKSPACE_GRID_PRESENT   = 1u << 0,
    NOVA_WM_WORKSPACE_GRID_SELECTED  = 1u << 1,
    NOVA_WM_WORKSPACE_GRID_SMALL_APP = 1u << 2,
};

typedef struct NovaWmWorkspaceGridIcon {
    NovaWmIconPaint icon;
    uint32_t flags;
    char label[48];
} NovaWmWorkspaceGridIcon;

typedef struct NovaWmWorkspacePaint {
    int32_t width, height;
    uint32_t scale, flags;
    uint32_t nav_count, selected, builtin_count, grid_count;
    uint32_t calendar_first, calendar_days, calendar_today, reserved;
    char time[12], date[32], user[24], initials[4], month[32], greeting[64];
    NovaWmIconPaint cards[NOVA_WM_WORKSPACE_CARD_ASSETS];
    NovaWmWorkspaceGridIcon grid[NOVA_WM_WORKSPACE_MAX_GRID];
} NovaWmWorkspacePaint;

_Static_assert(sizeof(NovaWmWorkspaceGridIcon) == 68, "WM desktop grid ABI");
_Static_assert(offsetof(NovaWmWorkspacePaint, cards) == 216, "WM workspace cards layout");
_Static_assert(offsetof(NovaWmWorkspacePaint, grid) == 328, "WM workspace grid layout");
_Static_assert(sizeof(NovaWmWorkspacePaint) == 2436, "WM workspace paint ABI");
