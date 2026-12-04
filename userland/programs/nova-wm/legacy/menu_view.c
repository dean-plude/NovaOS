/* Ordinary context menu and Start search visuals. */
#include "menu_view.h"
#include "../../../../include/nova_shell_style.h"

#define MENU_W 232

static GdiRect menu_layout(int x, int y, int screen_w, int screen_h,
                           const MenuRowVisual *items, int count, GdiRect *rows)
{
    int seps = 0;
    for (int i = 0; i < count; i++) if (items[i].separator) seps++;
    int h = 8 + count * SHELL_MENU_ROW + seps * 9;
    if (x + MENU_W > screen_w - 4) x = screen_w - 4 - MENU_W;
    if (y + h > screen_h - 4) y = y - h;
    if (y < 4) y = 4;
    if (x < 4) x = 4;

    int iy = y + 4;
    for (int i = 0; i < count; i++) {
        if (items[i].separator) iy += 9;
        rows[i] = RECT(x + 4, iy, MENU_W - 8, SHELL_MENU_ROW);
        iy += SHELL_MENU_ROW;
    }
    return RECT(x, y, MENU_W, h);
}

GdiRect ShellPaintMenu(int x, int y, int screen_w, int screen_h,
                       const MenuRowVisual *items, int count, GdiRect *rows)
{
    GdiRect panel = menu_layout(x, y, screen_w, screen_h, items, count, rows);
    GdiDropShadow(RECT(panel.x, panel.y + 3, panel.w, panel.h), 8, 14, 80);
    GdiRoundRect(panel, 8, POP_BG, POP_LINE);
    for (int i = 0; i < count; i++) {
        GdiRect row = rows[i];
        if (items[i].separator)
            GdiFillRect(RECT(panel.x + 10, row.y - 5, panel.w - 20, 1), POP_LINE);
        if (items[i].hovered) GdiRoundRect(row, 5, POP_HOVER, GDI_TRANSPARENT);
        GdiTextT(panel.x + 16, row.y + (SHELL_MENU_ROW - GDI_FONT_H) / 2, items[i].label, POP_TEXT);
    }
    return panel;
}

static bool menu_label_terminated(const char *label)
{
    for (unsigned i = 0; i < NOVA_WM_CONTEXT_MENU_LABEL; ++i)
        if (!label[i]) return true;
    return false;
}

bool ShellReplayContextMenu(const NovaWmContextMenuPaint *p, bool draw,
                            GdiRect *panel, GdiRect *rows)
{
    if (!p || !panel || !rows || p->reserved || !p->count ||
        p->count > NOVA_WM_CONTEXT_MENU_MAX_ROWS ||
        p->screen_w <= 0 || p->screen_w > 32768 || p->screen_h <= 0 || p->screen_h > 32768 ||
        p->x < -32768 || p->x > 32768 || p->y < -32768 || p->y > 32768)
        return false;

    MenuRowVisual items[NOVA_WM_CONTEXT_MENU_MAX_ROWS];
    for (unsigned i = 0; i < p->count; ++i) {
        const NovaWmContextMenuRow *row = &p->rows[i];
        if (!menu_label_terminated(row->label) ||
            (row->flags & ~(NOVA_WM_CONTEXT_MENU_SEPARATOR | NOVA_WM_CONTEXT_MENU_HOVERED)))
            return false;
        items[i] = (MenuRowVisual){
            .label = row->label,
            .separator = (row->flags & NOVA_WM_CONTEXT_MENU_SEPARATOR) != 0,
            .hovered = (row->flags & NOVA_WM_CONTEXT_MENU_HOVERED) != 0,
        };
    }
    *panel = draw ? ShellPaintMenu(p->x, p->y, p->screen_w, p->screen_h, items, p->count, rows) :
                    menu_layout(p->x, p->y, p->screen_w, p->screen_h, items, p->count, rows);
    return true;
}

void StartPaintSearch(GdiRect r, const char *query, GdiColor accent, StartDrawSearchGlyph draw)
{
    GdiRoundRect(r, r.h / 2, SH_FIELD, SH_LINE);
    draw(RECT(r.x + 12, r.y + (r.h - 16) / 2, 16, 16), SH_TEXT2);
    int tx = r.x + 36, ty = r.y + (r.h - GDI_FONT_H) / 2;
    if (*query) {
        GdiTextT(tx, ty, query, SH_TEXT);
        int cw = GdiTextW(query);
        GdiFillRect(RECT(tx + cw + 1, ty - 1, 2, GDI_FONT_H + 2), accent);
    } else {
        GdiFillRect(RECT(tx, ty - 1, 2, GDI_FONT_H + 2), accent);
        GdiTextT(tx + 6, ty, "Type to search apps, programs, settings and files", SH_TEXT2);
    }
}

void StartPaintResultsHeading(int x, int y, bool have_results)
{
    GdiTextBold(x, y, have_results ? "Best matches" : "No results", SH_TEXT);
    if (!have_results) GdiTextT(x, y + 24, "Nothing on this PC matches that name.", SH_TEXT2);
}

GdiRect StartResultRowRect(int x, int y, int w)
{
    return RECT(x - 8, y, w + 16, 46);
}

void StartPaintResultBackground(GdiRect row, bool selected, bool hovered)
{
    if (selected) GdiRoundRect(row, 8, SH_SELECT, SH_LINE);
    else if (hovered) GdiRoundAlpha(row, 8, GDI_WHITE, HOVER_ALPHA);
}

GdiRect StartPaintResultRow(int x, int y, int w, bool selected, bool hovered,
                            int result, StartDrawResultIcon draw)
{
    GdiRect row = StartResultRowRect(x, y, w);
    StartPaintResultBackground(row, selected, hovered);
    draw(result, RECT(x, y + 7, 32, 32));
    return row;
}

void StartPaintResultLabel(int x, int y, const char *text, bool title)
{
    if (title) GdiTextBold(x + 44, y + 6, text, SH_TEXT);
    else       GdiTextT(x + 44, y + 24, text, SH_TEXT2);
}

void StartPaintResultsHint(int x, int y)
{
    GdiTextT(x, y, "Enter opens the highlighted item.  Up/Down to choose, Esc to clear.", SH_TEXT2);
}

void StartPaintHomeHeading(int x, int y, int w, StartHomeSection section)
{
    static const char *const labels[] = {
        [START_HOME_PINNED] = "Pinned",
        [START_HOME_PROGRAM] = "Programs",
        [START_HOME_RECENT] = "Recent",
    };
    GdiTextBold(x, y, labels[section], SH_TEXT);
    if (section == START_HOME_PROGRAM)
        GdiTextT(x + w - GdiTextW("installed"), y + 1, "installed", SH_TEXT2);
}

void StartPaintHomeEmptyRecents(int x, int y)
{
    GdiTextT(x, y, "Apps, folders and documents you open will show up here.", SH_TEXT2);
}

StartHomeTile StartHomeTileFor(int x, int y, int w, StartHomeSection section)
{
    StartHomeTile tile;
    if (section == START_HOME_RECENT) {
        tile.hit = RECT(x - 6, y - 4, w - 8, 42);
        tile.icon = RECT(x, y + 2, 30, 30);
    } else if (section == START_HOME_PINNED) {
        tile.hit = RECT(x, y - 4, w, 78);
        tile.icon = RECT(x + (w - 44) / 2, y + 2, 44, 44);
    } else {
        tile.hit = RECT(x, y - 4, w, 68);
        tile.icon = RECT(x + (w - 36) / 2, y + 2, 36, 36);
    }
    return tile;
}

StartHomeTile StartPaintHomeTile(int x, int y, int w, StartHomeSection section, bool hovered)
{
    StartHomeTile tile = StartHomeTileFor(x, y, w, section);
    if (hovered) GdiRoundAlpha(tile.hit, 8, GDI_WHITE, HOVER_ALPHA);
    return tile;
}

void StartPaintHomeLabels(GdiRect hit, StartHomeSection section, const char *name, const char *subtitle)
{
    if (section == START_HOME_RECENT) {
        GdiTextT(hit.x + 46, hit.y + 6, name, SH_TEXT);
        GdiTextT(hit.x + 46, hit.y + 23, subtitle, SH_TEXT2);
    } else {
        int y = hit.y + (section == START_HOME_PINNED ? 56 : 46);
        GdiTextCenter(hit.x, y, hit.w, name, SH_TEXT);
    }
}
