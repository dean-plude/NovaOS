/* Shared ordinary Start search and footer painting. */
#include "start_search_view.h"
#include "../../../../kernel/apps/icon_view.h"
#include "menu_view.h"
#include "../../../../include/nova_shell_style.h"
#include "../../../../kernel/wm/wallpaper_view.h"

#define START_PAD 28

StartSearchLayout StartSearchLayoutFor(GdiRect panel)
{
    int x = panel.x + START_PAD;
    int w = panel.w - 2 * START_PAD;
    return (StartSearchLayout){
        .search = RECT(x, panel.y + 22, w, 38),
        .body = RECT(x, panel.y + 82, w, panel.h - 154),
    };
}

void StartPaintPanel(GdiRect panel, bool aurora)
{
    GdiDropShadow(RECT(panel.x, panel.y + 6, panel.w, panel.h), 16, 22, 80);
    ShellGlass(panel, 16, aurora);
}

static const char *greeting(uint32_t hour_group)
{
    if (hour_group == NOVA_WM_START_MORNING) return "Good morning";
    if (hour_group == NOVA_WM_START_AFTERNOON) return "Good afternoon";
    return "Good evening";
}

StartFooterHits StartFooterLayoutFor(GdiRect panel, const NovaWmStartFooterPaint *footer)
{
    int by = panel.y + panel.h - 62;
    StartFooterHits hits = {
        .user = RECT(panel.x + START_PAD - 6, by + 8, 46 + 12 + GdiTextW(greeting(footer->greeting)) + 60, 46),
    };
    for (int i = 0; i < 3; i++)
        hits.controls[i] = RECT(panel.x + panel.w - START_PAD - 36 - (2 - i) * 44, by + 13, 36, 36);
    return hits;
}

void StartPaintFooter(GdiRect panel, const NovaWmStartFooterPaint *footer, const StartFooterHits *hits,
                     const UINT32 *picture)
{
    int by = panel.y + panel.h - 62;
    int cx = panel.x + START_PAD;
    GdiFillRect(RECT(panel.x + 1, by, panel.w - 2, 1), SH_LINE);
    if (footer->flags & NOVA_WM_START_USER_HOVER) GdiRoundAlpha(hits->user, 8, GDI_WHITE, HOVER_ALPHA);
    if (picture) {
        WallpaperPaintCover(RECT(cx + 1, by + 14, 34, 34), picture,
                            NOVA_WM_WALLPAPER_THUMB_WIDTH, NOVA_WM_WALLPAPER_THUMB_HEIGHT);
    } else {
        GdiFillCircle(cx + 18, by + 31, 17, GDI_C(0x6A, 0x4A, 0xC8));
        GdiTextCenter(cx + 1, by + 24, 36, footer->initials, GDI_WHITE);
    }
    GdiTextT(cx + 46, by + 14, greeting(footer->greeting), SH_TEXT2);
    GdiTextBold(cx + 46, by + 31, footer->user, SH_TEXT);

    static const struct { Glyph glyph; uint32_t hover; } controls[] = {
        { GL_FOLDER, NOVA_WM_START_FILES_HOVER }, { GL_GEAR, NOVA_WM_START_PREFS_HOVER },
        { GL_POWER, NOVA_WM_START_POWER_HOVER },
    };
    for (int i = 0; i < 3; i++) {
        GdiRect r = hits->controls[i];
        if (footer->flags & controls[i].hover) GdiRoundAlpha(r, 8, GDI_WHITE, HOVER_ALPHA);
        AppDrawGlyph(controls[i].glyph, r.x + 8, r.y + 8, 20, SH_TEXT);
    }
}

static void search_glyph(GdiRect icon, GdiColor color)
{
    AppDrawGlyph(GL_SEARCH, icon.x, icon.y, icon.w, color);
}

void StartPaintSearchSnapshot(const NovaWmStartSearchPaint *snapshot, StartGetIconPixels pixels, void *context,
                              const UINT32 *picture)
{
    if (snapshot->count > NOVA_WM_START_MAX_RESULTS) return;

    GdiRect panel = RECT(snapshot->x, snapshot->y, snapshot->width, snapshot->height);
    StartSearchLayout layout = StartSearchLayoutFor(panel);
    StartPaintPanel(panel, snapshot->flags & NOVA_WM_START_AURORA);
    StartPaintSearch(layout.search, snapshot->query, snapshot->accent, search_glyph);
    int x = layout.body.x, y = layout.body.y;
    StartPaintResultsHeading(x, y, snapshot->count != 0);
    if (snapshot->count) {
        y += 26;
        for (unsigned i = 0; i < snapshot->count; i++) {
            const NovaWmStartResultPaint *res = &snapshot->results[i];
            bool selected = (res->flags & NOVA_WM_START_RESULT_SELECTED) != 0;
            bool hovered = (res->flags & NOVA_WM_START_RESULT_HOVERED) != 0;
            StartPaintResultBackground(StartResultRowRect(x, y, layout.body.w), selected, hovered);
            const UINT32 *argb = res->icon.kind == NOVA_WM_ICON_ARGB && pixels ? pixels(context, i) : NULL;
            AppPaintIcon(&res->icon, argb, x, y + 7, NOVA_WM_START_RESULT_ICON_SIDE);
            StartPaintResultLabel(x, y, res->title, true);
            StartPaintResultLabel(x, y, res->subtitle, false);
            y += 48;
        }
        StartPaintResultsHint(x, y + 8);
    }
    StartFooterHits hits = StartFooterLayoutFor(panel, &snapshot->footer);
    StartPaintFooter(panel, &snapshot->footer, &hits, picture);
}
