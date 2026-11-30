/* Exact Aurora cards and desktop icon grid, with resolved text and assets. */
#include "workspace_view.h"
#include "shell_style.h"
#include "../apps/icon_view.h"
#include "../apps/palette.h"

WorkspaceHits WorkspaceHitLayout(int width, unsigned nav_count)
{
    int search_w = width >= 1200 ? 520 : 380;
    WorkspaceHits hits = {
        .search = RECT((width - search_w) / 2, 18, search_w, 40),
        .account = RECT(width - 176, 18, 164, 36),
        .calendar = RECT(width - 252, 80, 232, 228),
    };
    int y = 176;
    for (unsigned i = 0; i < nav_count; i++) {
        if (i == 4) y += 24;
        if (i == 8) y += 12;
        hits.nav[i] = RECT(24, y, 144, 30);
        y += 32;
    }
    for (unsigned i = 0; i < NOVA_WM_WORKSPACE_SHORTCUTS; i++)
        hits.shortcuts[i] = RECT(width - 240, 416 + (int)i * 40, 208, 36);
    return hits;
}

WorkspaceGridCell WorkspaceGridLayout(bool compact, int height, unsigned builtin_count,
                                      unsigned index, bool small_app)
{
    int x, y, side = compact ? 32 : 48;
    if (compact) {
        int rows = (height - 180 - 84) / 72;
        if (rows < 1) rows = 1;
        if (index < builtin_count) {
            x = 28;
            y = 180 + (int)index * 48;
        } else {
            int file = (int)(index - builtin_count);
            x = 184 + (file / rows) * 88;
            y = 180 + (file % rows) * 72;
        }
    } else {
        int rows = (height - 24 - 120) / 96;
        if (rows < 1) rows = 1;
        x = 20 + ((int)index / rows) * 100;
        y = 24 + ((int)index % rows) * 96;
    }
    int icon = small_app ? side - 6 : side, inset = small_app ? 3 : 0;
    return (WorkspaceGridCell){
        .hit = RECT(x, y - 6, 88, compact ? 68 : 84),
        .icon = RECT(x + (88 - icon) / 2, y + inset, icon, icon),
        .label_y = y + side + 6,
    };
}

void WorkspacePaintSelection(const WorkspaceGridCell *cell)
{
    GdiRoundAlpha(cell->hit, 6, GDI_WHITE, 38);
}

void WorkspacePaintLabel(const WorkspaceGridCell *cell, const char *label)
{
    GdiTextShadowCenter(cell->hit.x, cell->label_y, 88, label, TXT_LIGHT, 205);
}

static void workspace_glass(GdiRect r)
{
    GdiDropShadow(RECT(r.x, r.y + 4, r.w, r.h), 16, 12, 65);
    ShellGlass(r, 16, true);
}

static void card_icon(const NovaWmWorkspacePaint *p, unsigned index, GdiRect rect,
                      WorkspaceDrawCard draw, WorkspaceGetPixels pixels, void *context)
{
    if (draw) {
        draw(index, rect);
    } else {
        const NovaWmIconPaint *icon = &p->cards[index];
        const UINT32 *argb = icon->kind == NOVA_WM_ICON_ARGB ? pixels(context, index) : NULL;
        AppPaintIcon(icon, argb, rect.x, rect.y, rect.w);
    }
}

static void paint_sidebar(const NovaWmWorkspacePaint *p, const WorkspaceHits *hits,
                          WorkspaceDrawCard draw, WorkspaceGetPixels pixels, void *context)
{
    static const struct { const char *name; Glyph glyph; } nav[NOVA_WM_WORKSPACE_MAX_NAV] = {
        { "Home", GL_FOLDER }, { "Apps", GL_WINDOWS }, { "Create", GL_PLUS },
        { "Explore", GL_NETWORK }, { "Notes", GL_DOCUMENTS }, { "Calendar", GL_FILE },
        { "Photos", GL_PICTURES }, { "Terminal", GL_CODE }, { "Settings", GL_GEAR },
        { "Install NovaOS", GL_PC },
    };
    workspace_glass(RECT(16, 164, 160, (int)p->nav_count * 32 + 60));
    for (unsigned i = 0; i < p->nav_count; i++) {
        GdiRect row = hits->nav[i];
        if (i == 4) {
            GdiAlphaFill(RECT(28, row.y - 24, 136, 1), GDI_WHITE, 24);
            GdiTextT(30, row.y - 19, "Pinned", SH_TEXT2);
        }
        if (i == 8) GdiAlphaFill(RECT(28, row.y - 10, 136, 1), GDI_WHITE, 24);
        if (i == p->selected) {
            GdiRoundAlpha(row, 8, GDI_WHITE, 30);
            GdiRoundRect(RECT(row.x, row.y + 7, 2, 16), 1, UI_ACCENT, GDI_TRANSPARENT);
        }
        if (i >= 4 && i <= 7) card_icon(p, i - 4, RECT(32, row.y + 5, 20, 20), draw, pixels, context);
        else AppDrawGlyph(nav[i].glyph, 32, row.y + 7, 16, i == p->selected ? UI_ACCENT : SH_TEXT2);
        GdiTextT(62, row.y + 7, nav[i].name, SH_TEXT);
    }
}

static void paint_calendar(const NovaWmWorkspacePaint *p, GdiRect calendar)
{
    workspace_glass(calendar);
    int x = calendar.x;
    GdiTextBold(x + 16, 98, p->month, SH_TEXT);
    static const char *const weekdays[] = { "S", "M", "T", "W", "T", "F", "S" };
    for (int col = 0; col < 7; col++) GdiTextCenter(x + 12 + col * 30, 130, 30, weekdays[col], SH_TEXT2);
    for (unsigned day = 1; day <= p->calendar_days; day++) {
        unsigned cell = p->calendar_first + day - 1;
        int cx = x + 12 + (int)(cell % 7) * 30;
        int cy = 154 + (int)(cell / 7) * 23;
        if (day == p->calendar_today) GdiRoundRect(RECT(cx + 3, cy - 3, 24, 22), 11, UI_ACCENT, GDI_TRANSPARENT);
        char date[3] = {0};
        if (day < 10) date[0] = (char)('0' + day);
        else { date[0] = (char)('0' + day / 10); date[1] = (char)('0' + day % 10); }
        GdiTextCenter(cx, cy, 30, date, SH_TEXT);
    }
}

void WorkspacePaintCards(const NovaWmWorkspacePaint *p, const WorkspaceHits *hits,
                         WorkspaceDrawCard draw, WorkspaceGetPixels pixels, void *context)
{
    int sw = p->width;
    AppDrawGlyph(GL_NOVA, 26, 22, 24, UI_ACCENT);
    GdiTextBold(62, 27, "N O V A O S", SH_TEXT);
    GdiTextLarge(28, 60, p->time, SH_TEXT);
    GdiTextT(28, 97, p->date, SH_TEXT);
    GdiTextT(28, 122, "A brighter tomorrow lives", SH_TEXT2);
    GdiTextT(28, 140, "in your next idea.", SH_TEXT2);

    GdiRect search = hits->search;
    ShellGlass(search, 20, true);
    AppDrawGlyph(GL_SEARCH, search.x + 14, search.y + 12, 16, SH_TEXT);
    GdiTextT(search.x + 40, search.y + 12, "Search apps, files and settings", SH_TEXT);
    GdiRoundAlpha(RECT(search.x + search.w - 74, search.y + 8, 62, 24), 6, GDI_WHITE, 24);
    GdiTextCenter(search.x + search.w - 74, search.y + 12, 62, "Ctrl + K", SH_TEXT2);

    paint_sidebar(p, hits, draw, pixels, context);
    GdiTextT(sw - 166, 28, p->user, SH_TEXT);
    GdiFillCircle(sw - 26, 36, 14, GDI_C(67, 82, 136));
    GdiTextCenter(sw - 40, 28, 28, p->initials, SH_TEXT);
    paint_calendar(p, hits->calendar);

    int x = sw - 252;
    workspace_glass(RECT(x, 324, 232, 228));
    AppDrawGlyph(GL_NOVA, x + 16, 340, 20, UI_ACCENT);
    GdiTextBold(x + 46, 342, "Your workspace", SH_TEXT);
    GdiTextT(x + 16, 370, p->greeting, SH_TEXT);
    GdiTextT(x + 16, 388, "What would you like to do?", SH_TEXT2);
    static const char *const titles[] = { "Browse your files", "Write a note", "Explore the web" };
    for (unsigned i = 0; i < NOVA_WM_WORKSPACE_SHORTCUTS; i++) {
        GdiRect button = hits->shortcuts[i];
        GdiRoundAlpha(button, 8, GDI_WHITE, 18);
        GdiRoundBorderAlpha(button, 8, GDI_WHITE, 30);
        card_icon(p, NOVA_WM_WORKSPACE_PINNED + i, RECT(button.x + 8, button.y + 6, 24, 24), draw, pixels, context);
        GdiTextT(button.x + 42, button.y + 10, titles[i], SH_TEXT);
    }
}

int WorkspaceAssetSide(const NovaWmWorkspacePaint *p, unsigned asset)
{
    if (!p) return 0;
    bool compact = (p->flags & NOVA_WM_WORKSPACE_AURORA) != 0;
    if (asset < NOVA_WM_WORKSPACE_CARD_ASSETS)
        return compact ? (asset < NOVA_WM_WORKSPACE_PINNED ? 20 : 24) : 0;
    unsigned i = asset - NOVA_WM_WORKSPACE_CARD_ASSETS;
    if (i >= p->grid_count || i >= NOVA_WM_WORKSPACE_MAX_GRID || (compact && i < p->builtin_count) ||
        !(p->grid[i].flags & NOVA_WM_WORKSPACE_GRID_PRESENT))
        return 0;
    return compact ? 32 : (p->grid[i].flags & NOVA_WM_WORKSPACE_GRID_SMALL_APP ? 42 : 48);
}

const NovaWmIconPaint *WorkspaceAsset(const NovaWmWorkspacePaint *p, unsigned asset)
{
    if (!WorkspaceAssetSide(p, asset)) return NULL;
    return asset < NOVA_WM_WORKSPACE_CARD_ASSETS ?
           &p->cards[asset] : &p->grid[asset - NOVA_WM_WORKSPACE_CARD_ASSETS].icon;
}

static bool ends(const char *s, size_t cap)
{
    for (size_t i = 0; i < cap; i++)
        if (!s[i]) return true;
    return false;
}

static bool valid_asset(const NovaWmIconPaint *icon)
{
    switch (icon->kind) {
    case NOVA_WM_ICON_ARGB: case NOVA_WM_ICON_PC: case NOVA_WM_ICON_FILE:
        return true;
    case NOVA_WM_ICON_APP:
        return icon->app_id < APP_COUNT && ends(icon->label, sizeof(icon->label));
    case NOVA_WM_ICON_FOLDER:
        return icon->app_id <= FOLDER_PROJECTS;
    case NOVA_WM_ICON_PROGRAM:
        return ends(icon->label, sizeof(icon->label));
    default:
        return false;
    }
}

static bool valid_snapshot(const NovaWmWorkspacePaint *p)
{
    if (!p || p->reserved || p->width < 1 || p->height < 1 || p->width > 32768 || p->height > 32768 ||
        (p->scale != 1 && p->scale != 2) || p->scale != (uint32_t)GdiScale() ||
        (p->flags & ~NOVA_WM_WORKSPACE_AURORA) || p->builtin_count < NOVA_WM_WORKSPACE_MAX_BUILTINS - 1 ||
        p->builtin_count > NOVA_WM_WORKSPACE_MAX_BUILTINS || p->grid_count < p->builtin_count ||
        p->grid_count > p->builtin_count + NOVA_WM_WORKSPACE_MAX_FILES)
        return false;
    if (p->flags & NOVA_WM_WORKSPACE_AURORA) {
        if (p->width < 900 || p->height < 640 || p->nav_count < 9 || p->nav_count > NOVA_WM_WORKSPACE_MAX_NAV ||
            p->selected >= NOVA_WM_WORKSPACE_MAX_NAV || p->calendar_first > 6 ||
            p->calendar_days < 28 || p->calendar_days > 31 || p->calendar_today > 31 ||
            !ends(p->time, sizeof(p->time)) || !ends(p->date, sizeof(p->date)) ||
            !ends(p->user, sizeof(p->user)) || !ends(p->initials, sizeof(p->initials)) ||
            !ends(p->month, sizeof(p->month)) || !ends(p->greeting, sizeof(p->greeting)))
            return false;
        for (unsigned i = 0; i < NOVA_WM_WORKSPACE_CARD_ASSETS; i++)
            if (!valid_asset(&p->cards[i])) return false;
    } else if (p->nav_count) {
        return false;
    }

    for (unsigned i = 0; i < p->grid_count; i++) {
        const NovaWmWorkspaceGridIcon *g = &p->grid[i];
        if (g->flags & ~(NOVA_WM_WORKSPACE_GRID_PRESENT | NOVA_WM_WORKSPACE_GRID_SELECTED |
                         NOVA_WM_WORKSPACE_GRID_SMALL_APP))
            return false;
        if (g->flags & NOVA_WM_WORKSPACE_GRID_PRESENT)
            if (!valid_asset(&g->icon) || !ends(g->label, sizeof(g->label))) return false;
    }
    return true;
}

static const UINT32 *cached_pixels(void *context, unsigned index)
{
    const UINT32 *const *pixels = context;
    return pixels[index];
}

bool WorkspacePaintSnapshot(const NovaWmWorkspacePaint *p, WorkspaceGetPixels pixels, void *context)
{
    if (!valid_snapshot(p)) return false;
    const UINT32 *assets[NOVA_WM_WORKSPACE_MAX_ASSETS] = {0};
    for (unsigned i = 0; i < NOVA_WM_WORKSPACE_CARD_ASSETS + p->grid_count; i++) {
        const NovaWmIconPaint *icon = WorkspaceAsset(p, i);
        if (icon && icon->kind == NOVA_WM_ICON_ARGB) {
            assets[i] = pixels ? pixels(context, i) : NULL;
            if (!assets[i]) return false;
        }
    }

    bool compact = (p->flags & NOVA_WM_WORKSPACE_AURORA) != 0;
    if (compact) {
        WorkspaceHits hits = WorkspaceHitLayout(p->width, p->nav_count);
        WorkspacePaintCards(p, &hits, NULL, cached_pixels, assets);
    }
    for (unsigned i = compact ? p->builtin_count : 0; i < p->grid_count; i++) {
        const NovaWmWorkspaceGridIcon *g = &p->grid[i];
        WorkspaceGridCell cell = WorkspaceGridLayout(compact, p->height, p->builtin_count, i,
                                        (g->flags & NOVA_WM_WORKSPACE_GRID_SMALL_APP) != 0);
        if (g->flags & NOVA_WM_WORKSPACE_GRID_SELECTED) WorkspacePaintSelection(&cell);
        if (g->flags & NOVA_WM_WORKSPACE_GRID_PRESENT) {
            AppPaintIcon(&g->icon, assets[NOVA_WM_WORKSPACE_CARD_ASSETS + i], cell.icon.x, cell.icon.y, cell.icon.w);
            WorkspacePaintLabel(&cell, g->label);
        }
    }
    return true;
}
