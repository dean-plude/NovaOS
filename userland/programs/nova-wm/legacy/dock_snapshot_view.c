/* Replay the complete ordinary dock and tray in their native order. */
#include "dock_view.h"
#include "../../../../kernel/apps/icon_view.h"

static GdiRect paint_rect(NovaWmTrayRect r)
{
    return RECT(r.x, r.y, r.w, r.h);
}

typedef struct {
    const NovaWmDockPaint *dock;
    DockGetIconPixels pixels;
    void *context;
} DockReplay;

static DockRunning paint_snapshot_asset(void *context, DockKind kind, int index,
                                        GdiRect rect, GdiColor color)
{
    const DockReplay *replay = context;
    const NovaWmDockItemPaint *item = &replay->dock->items[index];
    switch (kind) {
    case DK_START:
        AppDrawGlyph(GL_NOVA, rect.x, rect.y, rect.w, color);
        break;
    case DK_SEARCH:
        AppDrawGlyph(GL_SEARCH, rect.x, rect.y, rect.w, color);
        break;
    case DK_APP:
    case DK_TASK: {
        const UINT32 *pixels = item->icon.kind == NOVA_WM_ICON_ARGB && replay->pixels ?
                               replay->pixels(replay->context, (unsigned)index) : NULL;
        AppPaintIcon(&item->icon, pixels, rect.x, rect.y, rect.w);
        break;
    }
    }
    return (DockRunning){
        .running = (item->flags & NOVA_WM_DOCK_RUNNING) != 0,
        .focused = (item->flags & NOVA_WM_DOCK_FOCUSED) != 0,
    };
}

void DockPaintSnapshot(const NovaWmDockPaint *dock, DockGetIconPixels pixels, void *context,
                       const DockPalette *palette)
{
    if (!dock->count || dock->count > NOVA_WM_DOCK_MAX_ITEMS) return;

    GdiRect panel = paint_rect(dock->panel);
    DockReplay replay = { dock, pixels, context };
    DockPaintPanelWithPalette(panel, dock->tray.flags & NOVA_WM_TRAY_AURORA, palette);
    for (unsigned i = 0; i < dock->count; i++) {
        const NovaWmDockItemPaint *card = &dock->items[i];
        DockItemVisual item = {
            .rect = paint_rect(card->rect), .kind = (DockKind)card->kind, .arg = (int)i,
            .icon_scale = (int)((card->flags & NOVA_WM_DOCK_ICON_SCALE_MASK) >>
                                NOVA_WM_DOCK_ICON_SCALE_SHIFT),
            .lifted = (card->flags & NOVA_WM_DOCK_LIFTED) != 0,
            .lit = (card->flags & NOVA_WM_DOCK_LIT) != 0,
            .separator_after = (card->flags & NOVA_WM_DOCK_SEPARATOR) != 0,
        };
        DockPaintItem(panel, &item, dock->accent, paint_snapshot_asset, &replay, palette);
    }
    DockPaintTray(&dock->tray, palette);
    if (dock->flags & NOVA_WM_DOCK_TOOLTIP)
        DockPaintTooltip(dock->tooltip_center, panel.y - 8, dock->tray.screen_width,
                         dock->tooltip, palette);
}
