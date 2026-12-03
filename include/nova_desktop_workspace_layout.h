#pragma once

#include "nova_wm_workspace.h"

typedef struct { int x, y, w, h; } NovaDesktopWorkspaceRect;

typedef struct {
    NovaDesktopWorkspaceRect search, nav[NOVA_WM_WORKSPACE_MAX_NAV], account, calendar;
    NovaDesktopWorkspaceRect shortcuts[NOVA_WM_WORKSPACE_SHORTCUTS];
} NovaDesktopWorkspaceHits;

static inline NovaDesktopWorkspaceHits NovaDesktopWorkspaceLayout(int width, unsigned nav_count)
{
    int search_w = width >= 1200 ? 520 : 380;
    NovaDesktopWorkspaceHits hits = {
        .search = {(width - search_w) / 2, 18, search_w, 40},
        .account = {width - 176, 18, 164, 36},
        .calendar = {width - 252, 80, 232, 228},
    };
    int y = 176;
    for (unsigned i = 0; i < nav_count; ++i) {
        if (i == 4) y += 24;
        if (i == 8) y += 12;
        hits.nav[i] = (NovaDesktopWorkspaceRect){24, y, 144, 30};
        y += 32;
    }
    for (unsigned i = 0; i < NOVA_WM_WORKSPACE_SHORTCUTS; ++i)
        hits.shortcuts[i] = (NovaDesktopWorkspaceRect){width - 240, 416 + (int)i * 40, 208, 36};
    return hits;
}
