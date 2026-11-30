/* Dock and tray painters shared by desktop compositors. */
#include "dock_view.h"
#include "shell_style.h"

#define DOCK_ICON   28                   /* app tiles; line glyphs are 22 */
#define DOCK_GLYPH  22

void DockPaintPanel(GdiRect r, bool aurora)
{
    GdiDropShadow(RECT(r.x, r.y + 4, r.w, r.h), 16, 14, 60);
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

void DockPaintNetwork(GdiRect r, bool up, bool lit, DockDrawNetwork draw)
{
    if (lit) GdiRoundAlpha(r, 8, GDI_WHITE, HOVER_ALPHA + 8);
    GdiRect icon = RECT(r.x + (r.w - 20) / 2, r.y + (r.h - 20) / 2, 20, 20);
    draw(up, icon, up ? SH_TEXT : SH_TEXT2);
}

void DockPaintClock(GdiRect r, const char *time, const char *date, bool lit)
{
    if (lit) GdiRoundAlpha(r, 8, GDI_WHITE, HOVER_ALPHA + 8);
    int right = r.x + r.w - 10;
    GdiTextBold(right - GdiTextBoldW(time), r.y + 5, time, SH_TEXT);
    GdiTextT(right - GdiTextW(date), r.y + 23, date, SH_TEXT2);
}

void DockPaintTooltip(int cx, int bottom, int screen_width, const char *text)
{
    int w = GdiTextW(text) + 20, h = GDI_FONT_H + 12;
    int x = cx - w / 2;
    if (x < 4) x = 4;
    if (x + w > screen_width - 4) x = screen_width - 4 - w;
    GdiRect r = RECT(x, bottom - h, w, h);
    GdiDropShadow(RECT(r.x, r.y + 2, r.w, r.h), 6, 8, 60);
    GdiRoundRect(r, 6, POP_BG, POP_LINE);
    GdiTextT(x + 10, r.y + 6, text, POP_TEXT);
}
