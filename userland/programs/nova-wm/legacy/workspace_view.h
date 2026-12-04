/* Shared Aurora workspace and desktop grid painting. */
#pragma once

#include "../../../../kernel/gdi/gdi.h"
#include "../../../../include/nova_wm_workspace.h"

typedef struct {
    GdiRect search, nav[NOVA_WM_WORKSPACE_MAX_NAV], account, calendar;
    GdiRect shortcuts[NOVA_WM_WORKSPACE_SHORTCUTS];
} WorkspaceHits;

typedef struct {
    GdiRect hit, icon;
    int label_y;
} WorkspaceGridCell;

typedef void (*WorkspaceDrawCard)(unsigned index, GdiRect icon);
typedef const UINT32 *(*WorkspaceGetPixels)(void *context, unsigned asset);

WorkspaceHits WorkspaceHitLayout(int width, unsigned nav_count);
WorkspaceGridCell WorkspaceGridLayout(bool compact, int height, unsigned builtin_count,
                                      unsigned index, bool small_app);
void WorkspacePaintSelection(const WorkspaceGridCell *cell);
void WorkspacePaintLabel(const WorkspaceGridCell *cell, const char *label);
void WorkspacePaintCards(const NovaWmWorkspacePaint *paint, const WorkspaceHits *hits,
                         WorkspaceDrawCard draw, WorkspaceGetPixels pixels, void *context);

/* Asset indices start with the seven card icons and continue with grid
 * slots in paint order. Zero means the slot has no asset in this view. */
int WorkspaceAssetSide(const NovaWmWorkspacePaint *paint, unsigned asset);
const NovaWmIconPaint *WorkspaceAsset(const NovaWmWorkspacePaint *paint, unsigned asset);
/* Replay over the already drawn wallpaper in the primary head's target. */
bool WorkspacePaintSnapshot(const NovaWmWorkspacePaint *paint, WorkspaceGetPixels pixels, void *context);
