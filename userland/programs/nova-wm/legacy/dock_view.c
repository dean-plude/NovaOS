/* Dock and tray painters shared by desktop compositors. */
#include "dock_view.h"
#include "../../../../include/nova_icon_glyph_view.h"
#include "../../../../include/nova_shell_style.h"

#define DOCK_GLYPH  22
#define DOCK_PANEL_SHADOW 14
#define DOCK_TOOLTIP_SHADOW 8

void DockPaintPanel(GdiRect r, bool aurora)
{
    DockPaintPanelWithPalette(r, aurora, NULL);
}

void DockPaintPanelWithPalette(GdiRect r, bool aurora, const DockPalette *palette)
{
    GdiDropShadow(RECT(r.x, r.y + 4, r.w, r.h), 16, DOCK_PANEL_SHADOW, 60);
    if (palette) {
        GdiBackdrop(r, 16, aurora ? GLASS_AURORA_BLUR : GLASS_BLUR,
                    palette->panel, palette->panel_alpha);
        GdiRoundBorderAlpha(r, 16, palette->line, palette->edge_alpha);
    } else ShellGlass(r, 16, aurora);
}

void DockPaintItem(GdiRect panel, const DockItemVisual *item, GdiColor accent,
                   DockDrawAsset draw, void *context, const DockPalette *palette)
{
    GdiRect r = item->rect;
    if (item->lifted) {
        r.x -= 2; r.y -= 7; r.w += 4; r.h += 4;
        GdiDropShadow(r, 10, 8, 70);
    }
    if (item->lit) GdiRoundAlpha(r, 8, palette ? palette->hover : GDI_WHITE,
                                 palette ? palette->hover_alpha : HOVER_ALPHA + 8);

    int scale = item->icon_scale > 0 ? item->icon_scale : 100;
    int size = NOVA_WM_DOCK_ICON_SIDE * scale / 100;
    int offset = (r.w - size) / 2;
    /* Keep the icon baseline fixed while it grows so the magnification lifts
     * upward, like the macOS Dock, instead of shifting the whole row. */
    GdiRect icon = RECT(r.x + offset, r.y + r.h - size - 4, size, size);
    GdiColor color = GDI_TRANSPARENT;    /* application icons use their own colors */
    if (item->kind == DK_START) {
        size = DOCK_GLYPH * scale / 100;
        offset = (r.w - size) / 2;
        color = palette ? palette->accent : accent;
    } else if (item->kind == DK_SEARCH) {
        size = (DOCK_GLYPH - 2) * scale / 100;
        offset = (r.w - size) / 2;
        color = palette ? palette->text : SH_TEXT;
    }
    DockRunning running = draw(context, item->kind, item->arg,
                               item->kind == DK_APP || item->kind == DK_TASK ? icon :
                               RECT(r.x + offset, r.y + r.h - size - 3, size, size), color);
    if (running.running) {
        int pw = running.focused ? 14 : 5;
        GdiRoundRect(RECT(r.x + (r.w - pw) / 2, r.y + r.h + 1, pw, 3), 1,
                     running.focused ? (palette ? palette->accent : accent) :
                                       (palette ? palette->muted : SH_TEXT2), GDI_TRANSPARENT);
    }
    if (item->separator_after)
        GdiVLine(r.x + r.w + DOCK_GAP / 2 + 6, panel.y + 14, panel.y + panel.h - 14,
                 palette ? palette->line : SH_LINE);
}

static void paint_network(GdiRect r, bool up, bool lit, const DockPalette *palette)
{
    if (lit) GdiRoundAlpha(r, 8, palette ? palette->hover : GDI_WHITE,
                           palette ? palette->hover_alpha : HOVER_ALPHA + 8);
    GdiRect icon = RECT(r.x + (r.w - 20) / 2, r.y + (r.h - 20) / 2, 20, 20);
    GlyphDrawNetwork(up, icon.x, icon.y, icon.w,
                     up ? (palette ? palette->text : SH_TEXT) : (palette ? palette->muted : SH_TEXT2));
}

static void paint_clock(GdiRect r, const char *time, const char *date, bool lit,
                        const DockPalette *palette)
{
    if (lit) GdiRoundAlpha(r, 8, palette ? palette->hover : GDI_WHITE,
                           palette ? palette->hover_alpha : HOVER_ALPHA + 8);
    int right = r.x + r.w - 10;
    GdiTextBold(right - GdiTextBoldW(time), r.y + 5, time, palette ? palette->text : SH_TEXT);
    GdiTextT(right - GdiTextW(date), r.y + 23, date, palette ? palette->muted : SH_TEXT2);
}

static GdiRect tooltip_rect(int cx, int bottom, int screen_width, const char *text)
{
    int w = GdiTextW(text) + 20, h = GDI_FONT_H + 12;
    int x = cx - w / 2;
    if (x < 4) x = 4;
    if (x + w > screen_width - 4) x = screen_width - 4 - w;
    return RECT(x, bottom - h, w, h);
}

void DockPaintTooltip(int cx, int bottom, int screen_width, const char *text,
                      const DockPalette *palette)
{
    GdiRect r = tooltip_rect(cx, bottom, screen_width, text);
    GdiDropShadow(RECT(r.x, r.y + 2, r.w, r.h), 6, DOCK_TOOLTIP_SHADOW, 60);
    GdiRoundRect(r, 6, palette ? palette->panel : POP_BG, palette ? palette->line : POP_LINE);
    GdiTextT(r.x + 10, r.y + 6, text, palette ? palette->text : POP_TEXT);
}

static GdiRect tray_rect(NovaWmTrayRect r)
{
    return RECT(r.x, r.y, r.w, r.h);
}

void DockPaintTray(const NovaWmTrayPaint *tray, const DockPalette *palette)
{
    DockPaintPanelWithPalette(tray_rect(tray->panel), tray->flags & NOVA_WM_TRAY_AURORA, palette);
    paint_network(tray_rect(tray->network), tray->flags & NOVA_WM_TRAY_NETWORK_UP,
                  tray->flags & NOVA_WM_TRAY_NETWORK_HOVER, palette);
    paint_clock(tray_rect(tray->clock), tray->time, tray->date,
                tray->flags & NOVA_WM_TRAY_CLOCK_HOVER, palette);
    if (tray->flags & NOVA_WM_TRAY_TOOLTIP)
        DockPaintTooltip(tray->tooltip_center, tray->tooltip_bottom, tray->screen_width,
                         tray->tooltip, palette);
}

bool DockCanPaintTrayFirst(GdiRect dock, const NovaWmTrayPaint *tray)
{
    /* GdiBackdrop reads at most its logical blur radius on either side.
     * Leave two more pixels for the panel edges and text bearings. */
    int blur = (tray->flags & NOVA_WM_TRAY_AURORA) ? GLASS_AURORA_BLUR : GLASS_BLUR;
    int dock_read_right = dock.x + dock.w + blur + 2;
    if (tray->panel.x - DOCK_PANEL_SHADOW < dock_read_right)
        return false;
    if (tray->flags & NOVA_WM_TRAY_TOOLTIP) {
        GdiRect tip = tooltip_rect(tray->tooltip_center, tray->tooltip_bottom,
                                   tray->screen_width, tray->tooltip);
        if (tip.x - DOCK_TOOLTIP_SHADOW < dock_read_right)
            return false;
    }
    return true;
}
