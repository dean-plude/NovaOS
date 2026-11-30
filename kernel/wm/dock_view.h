/* Drawing for the desktop dock and tray, after shell state is resolved. */
#pragma once

#include "../gdi/gdi.h"
#include "../../include/nova_wm_dock.h"

#define DOCK_GAP 6

typedef enum {
    DK_START = NOVA_WM_DOCK_START,
    DK_SEARCH = NOVA_WM_DOCK_SEARCH,
    DK_APP = NOVA_WM_DOCK_APP,
    DK_TASK = NOVA_WM_DOCK_TASK,
} DockKind;
typedef struct {
    GdiRect rect;
    DockKind kind;
    int arg;
    bool lifted, lit, separator_after;
} DockItemVisual;

/* Draw the asset selected by kind/arg and report its running indicator. */
typedef struct { bool running, focused; } DockRunning;
typedef DockRunning (*DockDrawAsset)(void *context, DockKind kind, int arg,
                                     GdiRect icon, GdiColor color);

void DockPaintPanel(GdiRect panel, bool aurora);
void DockPaintItem(GdiRect panel, const DockItemVisual *item, GdiColor accent,
                   DockDrawAsset draw, void *context);
void DockPaintTooltip(int cx, int bottom, int screen_width, const char *text);
/* Replays the ordinary tray after all windows on the primary target. */
void DockPaintTray(const NovaWmTrayPaint *tray);
/* An early tray must neither sample dock pixels nor affect the dock's
 * shadow or acrylic backdrop. The caller checks all other overlays. */
bool DockCanPaintTrayFirst(GdiRect dock, const NovaWmTrayPaint *tray);

/* Callback provides the validated (NOVA_WM_DOCK_ICON_SIDE * GdiScale())-square
 * straight-alpha buffer for an ARGB item. Called only for ARGB items. */
typedef const UINT32 *(*DockGetIconPixels)(void *context, unsigned index);
void DockPaintSnapshot(const NovaWmDockPaint *dock, DockGetIconPixels pixels, void *context);
