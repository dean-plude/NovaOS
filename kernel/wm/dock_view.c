/* Dock and tray painters shared by desktop compositors. */
#include "dock_view.h"
#include "../apps/glyph_view.h"
#include "shell_style.h"

#define DOCK_ICON   28                   /* app tiles; line glyphs are 22 */
#define DOCK_GLYPH  22
#define DOCK_PANEL_SHADOW 14
#define DOCK_TOOLTIP_SHADOW 8

void DockPaintPanel(GdiRect r, bool aurora)
{
    GdiDropShadow(RECT(r.x, r.y + 4, r.w, r.h), 16, DOCK_PANEL_SHADOW, 60);
    ShellGlass(r, 16, aurora);
}

void DockPaintItem(GdiRect panel, const DockItemVisual *item, GdiColor accent,
                   DockDrawAsset draw, void *context)
{
    GdiRect r = item->rect;
    if (item->lifted) {
        r.x -= 2; r.y -= 7; r.w += 4; r.h += 4;
        GdiDropShadow(r, 10, 8, 70);
    }
    if (item->lit) GdiRoundAlpha(r, 8, GDI_WHITE, HOVER_ALPHA + 8);

    int size = DOCK_ICON, offset = (r.w - DOCK_ICON) / 2;
    GdiColor color = GDI_TRANSPARENT;    /* application icons use their own colors */
    if (item->kind == DK_START) {
        size = DOCK_GLYPH;
        offset = (r.w - DOCK_GLYPH) / 2;
        color = accent;
    } else if (item->kind == DK_SEARCH) {
        size = DOCK_GLYPH - 2;
        offset = (r.w - DOCK_GLYPH) / 2 + 1;
        color = SH_TEXT;
    }
    DockRunning running = draw(context, item->kind, item->arg,
                               RECT(r.x + offset, r.y + offset, size, size), color);
    if (running.running) {
        int pw = running.focused ? 14 : 5;
        GdiRoundRect(RECT(r.x + (r.w - pw) / 2, r.y + r.h + 1, pw, 3), 1,
                     running.focused ? accent : SH_TEXT2, GDI_TRANSPARENT);
    }
    if (item->separator_after)
        GdiVLine(r.x + r.w + DOCK_GAP / 2 + 6, panel.y + 14, panel.y + panel.h - 14, SH_LINE);
}

static void paint_network(GdiRect r, bool up, bool lit)
{
    if (lit) GdiRoundAlpha(r, 8, GDI_WHITE, HOVER_ALPHA + 8);
    GdiRect icon = RECT(r.x + (r.w - 20) / 2, r.y + (r.h - 20) / 2, 20, 20);
    GlyphDrawNetwork(up, icon.x, icon.y, icon.w, up ? SH_TEXT : SH_TEXT2);
}

static void paint_clock(GdiRect r, const char *time, const char *date, bool lit)
{
    if (lit) GdiRoundAlpha(r, 8, GDI_WHITE, HOVER_ALPHA + 8);
    int right = r.x + r.w - 10;
    GdiTextBold(right - GdiTextBoldW(time), r.y + 5, time, SH_TEXT);
    GdiTextT(right - GdiTextW(date), r.y + 23, date, SH_TEXT2);
}

static GdiRect tooltip_rect(int cx, int bottom, int screen_width, const char *text)
{
    int w = GdiTextW(text) + 20, h = GDI_FONT_H + 12;
    int x = cx - w / 2;
    if (x < 4) x = 4;
    if (x + w > screen_width - 4) x = screen_width - 4 - w;
    return RECT(x, bottom - h, w, h);
}

void DockPaintTooltip(int cx, int bottom, int screen_width, const char *text)
{
    GdiRect r = tooltip_rect(cx, bottom, screen_width, text);
    GdiDropShadow(RECT(r.x, r.y + 2, r.w, r.h), 6, DOCK_TOOLTIP_SHADOW, 60);
    GdiRoundRect(r, 6, POP_BG, POP_LINE);
    GdiTextT(r.x + 10, r.y + 6, text, POP_TEXT);
}

static GdiRect tray_rect(NovaWmTrayRect r)
{
    return RECT(r.x, r.y, r.w, r.h);
}

void DockPaintTray(const NovaWmTrayPaint *tray)
{
    DockPaintPanel(tray_rect(tray->panel), tray->flags & NOVA_WM_TRAY_AURORA);
    paint_network(tray_rect(tray->network), tray->flags & NOVA_WM_TRAY_NETWORK_UP,
                  tray->flags & NOVA_WM_TRAY_NETWORK_HOVER);
    paint_clock(tray_rect(tray->clock), tray->time, tray->date,
                tray->flags & NOVA_WM_TRAY_CLOCK_HOVER);
    if (tray->flags & NOVA_WM_TRAY_TOOLTIP)
        DockPaintTooltip(tray->tooltip_center, tray->tooltip_bottom, tray->screen_width, tray->tooltip);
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
