#include "start_home_view.h"
#include "../../../../kernel/apps/icon_view.h"
#include "menu_view.h"

_Static_assert((int)START_HOME_PINNED == NOVA_WM_START_HOME_PINNED &&
               (int)START_HOME_PROGRAM == NOVA_WM_START_HOME_PROGRAM &&
               (int)START_HOME_RECENT == NOVA_WM_START_HOME_RECENT, "Start Home section wire values");

unsigned StartHomeIconSide(unsigned section)
{
    return section == NOVA_WM_START_HOME_PINNED ? 44 :
           section == NOVA_WM_START_HOME_PROGRAM ? 36 :
           section == NOVA_WM_START_HOME_RECENT ? 30 : 0;
}

static void draw_search_glyph(GdiRect icon, GdiColor color)
{
    AppDrawGlyph(GL_SEARCH, icon.x, icon.y, icon.w, color);
}

void StartPaintHomeSnapshot(const NovaWmStartHomePaint *paint, StartGetIconPixels pixels, void *context,
                            const UINT32 *picture)
{
    if (paint->count > NOVA_WM_START_HOME_MAX_ITEMS) return;
    GdiRect panel = RECT(paint->x, paint->y, paint->width, paint->height);
    StartSearchLayout layout = StartSearchLayoutFor(panel);
    StartPaintPanel(panel, paint->flags & NOVA_WM_START_AURORA);
    StartPaintSearch(layout.search, "", paint->accent, draw_search_glyph);
    unsigned next = 0;
    for (unsigned section = 0; section < 3; ++section) {
        int y = paint->heading[section];
        if (!y) continue;
        StartPaintHomeHeading(layout.body.x, y, layout.body.w, (StartHomeSection)section);
        if (section == NOVA_WM_START_HOME_RECENT && (paint->flags & NOVA_WM_START_HOME_EMPTY_RECENTS))
            StartPaintHomeEmptyRecents(layout.body.x, y + 28);
        while (next < paint->count && paint->items[next].section == section) {
            const NovaWmStartHomeItem *item = &paint->items[next];
            StartHomeTile tile = StartPaintHomeTile(item->x, item->y, item->width,
                                                   (StartHomeSection)section,
                                                   (item->flags & NOVA_WM_START_HOME_HOVER) != 0);
            const UINT32 *argb = item->icon.kind == NOVA_WM_ICON_ARGB && pixels ? pixels(context, next) : NULL;
            AppPaintIcon(&item->icon, argb, tile.icon.x, tile.icon.y, tile.icon.w);
            StartPaintHomeLabels(tile.hit, (StartHomeSection)section, item->name, item->subtitle);
            ++next;
        }
    }
    StartFooterHits hits = StartFooterLayoutFor(panel, &paint->footer);
    StartPaintFooter(panel, &paint->footer, &hits, picture);
}
