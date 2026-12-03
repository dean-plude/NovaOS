/* Shared App Store catalog layout and painter. */
enum { BUTTON_WIDTH = 92, BUTTON_HEIGHT = 30, TILE = 48, UPDATE_HEIGHT = 112 };

const char *const StoreCategoryNames[CAT_COUNT] = {
    "All apps", "Utilities", "Internet", "Media", "Graphics", "Office", "Developer",
    "Runtimes", "Installed", "Updates",
};

GdiRect StoreListRect(GdiRect c, bool scroll)
{
    return STORE_RECT(STORE_SIDE, STORE_HEAD, c.w - STORE_SIDE - (scroll ? UI_SB_W : 0), c.h - STORE_HEAD);
}

GdiRect StoreRefreshRect(GdiRect c) { return STORE_RECT(c.w - BUTTON_WIDTH - 16, 12, BUTTON_WIDTH, BUTTON_HEIGHT); }
GdiRect StoreBarRect(GdiRect c) { return STORE_RECT(c.w - UI_SB_W, STORE_HEAD, UI_SB_W, c.h - STORE_HEAD); }
GdiRect StoreCategoryRect(int i) { return STORE_RECT(8, 56 + i * 36, STORE_SIDE - 16, 32); }
GdiRect StoreButtonRect(GdiRect lr, int row_y)
{
    return STORE_RECT(lr.x + lr.w - BUTTON_WIDTH - 20, row_y + (STORE_ROW - BUTTON_HEIGHT) / 2,
                BUTTON_WIDTH, BUTTON_HEIGHT);
}
int StoreRowY(GdiRect lr, int ordinal, int scroll) { return lr.y + 6 + ordinal * STORE_ROW - scroll; }
bool StoreRowIntersects(GdiRect lr, int y) { return y + STORE_ROW >= lr.y && y <= lr.y + lr.h; }

static GdiRect update_card(GdiRect lr) { return STORE_RECT(lr.x + 20, lr.y + 6, lr.w - 40, UPDATE_HEIGHT); }

GdiRect StoreUpdateButtonRect(GdiRect lr)
{
    GdiRect c = update_card(lr);
    return STORE_RECT(c.x + c.w - BUTTON_WIDTH - 14, c.y + (UPDATE_HEIGHT - BUTTON_HEIGHT) / 2,
                BUTTON_WIDTH, BUTTON_HEIGHT);
}

static void paint_updates(const NovaWmStoreHeader *h, GdiRect lr)
{
    GdiRect card = update_card(lr);
    GdiRoundRect(card, 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundGradV(STORE_RECT(card.x + 14, card.y + 14, TILE, TILE), TILE * 22 / 100,
                  GDI_C(0x3A, 0x8A, 0xF0), GDI_C(0x2A, 0xC8, 0xC8));
    GdiTextCenter(card.x + 14, card.y + 14 + (TILE - GDI_FONT_H) / 2, TILE, "N", GDI_WHITE);
    int tx = card.x + 14 + TILE + 16;
    GdiTextBold(tx, card.y + 12, "NovaOS", UI_TEXT);
    GdiTextT(tx + GdiTextBoldW("NovaOS") + 10, card.y + 12, h->installed_version, UI_TEXT3);
    GdiSetClip(STORE_RECT(lr.x, lr.y, card.x + card.w - BUTTON_WIDTH - 28 - lr.x, lr.h));
    GdiTextT(tx, card.y + 36, h->update_status,
             h->flags & STORE_UPDATE_BAD ? GDI_C(0xFF, 0x8A, 0x80) : UI_TEXT2);
    GdiTextT(tx, card.y + 62, "An update replaces the system at the next restart; if the new", UI_TEXT3);
    GdiTextT(tx, card.y + 82, "version does not start, NovaOS goes back to this one.", UI_TEXT3);
    GdiSetClip(lr);
    static const char *const labels[UB_COUNT] = { "", "Check", "Update", "Restart" };
    GdiRect br = StoreUpdateButtonRect(lr);
    if (h->flags & STORE_UPDATE_PRESSED) br.y++;
    if (h->update_button == UB_NONE)
        GdiTextCenter(br.x, br.y + (br.h - GDI_FONT_H) / 2, br.w,
                      h->flags & STORE_UPDATE_DOWNLOADING ? "Updating" : "Checking", UI_TEXT3);
    else
        UiPaintButton(br, labels[h->update_button], h->update_button != UB_CHECK);
    int y = card.y + UPDATE_HEIGHT + 18;
    if (h->update_notice[0]) {
        GdiTextT(card.x + 4, y, h->update_notice, UI_TEXT2);
        y += 24;
    }
    GdiTextT(card.x + 4, y, h->update_channel, UI_TEXT3);
}

static void paint_row(const StoreRowView *row, GdiRect lr, int y)
{
    int x = lr.x + 20, tile_x = x + 14, tile_y = y + (STORE_ROW - 8 - TILE) / 2;
    GdiRoundRect(STORE_RECT(x, y, lr.w - 40, STORE_ROW - 8), 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundGradV(STORE_RECT(tile_x, tile_y, TILE, TILE), TILE * 22 / 100,
                  GdiLerp(row->color, GDI_WHITE, 40), row->color);
    GdiTextCenter(tile_x, tile_y + (TILE - GDI_FONT_H) / 2, TILE, row->label, GDI_WHITE);
    int tx = x + 14 + TILE + 16;
    GdiSetClip(STORE_RECT(lr.x, lr.y, lr.w - BUTTON_WIDTH - 32, lr.h));
    GdiTextBold(tx, y + 10, row->name, UI_TEXT);
    int nx = tx + GdiTextBoldW(row->name) + 10;
    if (row->badge[0]) {
        int bw = GdiTextW(row->badge) + 16;
        GdiRoundRect(STORE_RECT(nx, y + 7, bw, GDI_FONT_H + 6), (GDI_FONT_H + 6) / 2,
                     row->flags & STORE_ROW_BADGE_PASSED ? GDI_C(0x2E, 0x8B, 0x57)
                                                        : GDI_C(0xB0, 0x4A, 0x40), GDI_TRANSPARENT);
        GdiTextT(nx + 8, y + 10, row->badge, GDI_WHITE);
        nx += bw + 10;
    }
    GdiTextT(nx, y + 10, row->publisher, UI_TEXT3);
    GdiTextT(tx, y + 30, row->summary, UI_TEXT2);
    GdiTextT(tx, y + 50, row->status,
             row->flags & STORE_ROW_BAD_STATUS ? GDI_C(0xFF, 0x8A, 0x80) : UI_TEXT3);
    GdiSetClip(lr);
    static const char *const labels[BTN_COUNT] = { "Get", "Cancel", "Install", "Run", "Open", "" };
    GdiRect br = StoreButtonRect(lr, y);
    if (row->flags & STORE_ROW_PRESSED) br.y++;
    if (row->flags & STORE_ROW_READ_ONLY)
        GdiTextCenter(br.x, br.y + (br.h - GDI_FONT_H) / 2, br.w, "Unavailable", UI_TEXT3);
    else if (row->button == BTN_NONE)
        GdiTextCenter(br.x, br.y + (br.h - GDI_FONT_H) / 2, br.w,
                      row->flags & STORE_ROW_UNPACKING ? "Unpacking" : "Installed", UI_TEXT3);
    else
        UiPaintButton(br, labels[row->button],
                      row->button == BTN_GET || row->button == BTN_INSTALL || row->button == BTN_OPEN);
}

void StorePaintView(const NovaWmStoreHeader *h, GdiRect c, StoreReadRow read_row, void *rows,
                    StoreDrawIcon icon, void *icon_context)
{
    GdiFillRect(STORE_RECT(c.x, c.y, STORE_SIDE, c.h), UI_PANEL);
    icon(icon_context, c.x + 14, c.y + 12, NOVA_WM_STORE_ICON_SIDE);
    GdiTextBold(c.x + 52, c.y + 18, "App Store", UI_TEXT);
    for (int i = 0; i < CAT_COUNT; i++) {
        GdiRect r = StoreCategoryRect(i);
        r.x += c.x;
        r.y += c.y;
        bool selected = (uint32_t)i == h->category;
        if (selected) {
            GdiRoundRect(r, 4, UI_HOVER, GDI_TRANSPARENT);
            GdiFillRect(STORE_RECT(r.x, r.y + 8, 3, r.h - 16), UI_ACCENT);
        }
        GdiTextT(r.x + 14, r.y + (r.h - GDI_FONT_H) / 2, StoreCategoryNames[i], selected ? UI_TEXT : UI_TEXT2);
    }
    GdiSetClip(STORE_RECT(c.x + 8, c.y + c.h - 66, STORE_SIDE - 16, 66));
    GdiTextT(c.x + 12, c.y + c.h - 60, "App catalog (F5 refresh)", UI_TEXT3);
    GdiTextT(c.x + 12, c.y + c.h - 42, h->catalog_status, UI_TEXT3);
    if (h->nightly[0]) GdiTextT(c.x + 12, c.y + c.h - 24, h->nightly, UI_TEXT3);
    GdiSetClip(c);

    GdiTextLarge(c.x + STORE_SIDE + 24, c.y + 14, StoreCategoryNames[h->category], UI_TEXT);
    if (h->category != CAT_UPDATES) {
        GdiTextT(c.x + c.w - BUTTON_WIDTH - 32 - GdiTextW(h->count_text), c.y + 22, h->count_text, UI_TEXT3);
        GdiRect refresh = StoreRefreshRect(c);
        refresh.x += c.x;
        refresh.y += c.y;
        UiPaintButton(refresh, h->flags & STORE_REFRESHING ? "Refreshing" : "Refresh", false);
    }
    GdiFillRect(STORE_RECT(c.x + STORE_SIDE, c.y + STORE_HEAD - 1, c.w - STORE_SIDE, 1), UI_LINE);

    GdiRect lr = StoreListRect(c, h->bar.max > h->bar.page);
    lr.x += c.x;
    lr.y += c.y;
    GdiSetClip(lr);
    if (h->category == CAT_UPDATES) paint_updates(h, lr);
    else if (!h->count)
        GdiTextT(lr.x + 24, lr.y + 20, h->category == CAT_INSTALLED ?
                 "Nothing from the store is installed yet." : "No apps here.", UI_TEXT2);
    for (unsigned k = 0; k < h->count; k++) {
        int y = StoreRowY(lr, (int)k, h->bar.pos);
        if (!StoreRowIntersects(lr, y)) continue;
        StoreRowView row;
        read_row(rows, k, &row);
        paint_row(&row, lr, y);
    }
    GdiSetClip(c);
    UiPaintScrollbar(&h->bar, c);
}
