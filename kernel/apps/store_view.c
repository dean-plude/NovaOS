#include "store_view.h"
#include "palette.h"
#include "ui_button.h"
#include "ui_scroll_view.h"

#include "store_chrome.inc"

static void snapshot_row(void *context, unsigned ordinal, StoreRowView *out)
{
    const NovaWmStorePaint *p = context;
    const NovaWmStoreRow *r = &p->rows[ordinal - p->first_row];
    *out = (StoreRowView){ r->color, r->button, r->flags, r->name, r->publisher, r->summary,
                          r->label, r->badge, r->status };
}

static bool terminated(const char *text, size_t bytes)
{
    for (size_t i = 0; i < bytes; i++) if (!text[i]) return true;
    return false;
}

#define TERMINATED(o, field) terminated((o)->field, sizeof((o)->field))
static bool valid_snapshot(const NovaWmStorePaint *p, GdiRect c)
{
    const NovaWmStoreHeader *h = &p->header;
    const NovaWmScrollPaint *bar = &h->bar;
    if (p->reserved || h->category >= CAT_COUNT || h->count > NOVA_WM_STORE_MAX_APPS ||
        (h->category == CAT_UPDATES && h->count) || (h->flags & ~STORE_HEADER_FLAGS) ||
        h->update_button >= UB_COUNT || c.w <= STORE_SIDE || c.h <= STORE_HEAD ||
        c.w > 32768 || c.h > 32768 || c.x < -32768 || c.x > 32768 || c.y < -32768 || c.y > 32768 ||
        bar->page != c.h - STORE_HEAD || bar->max != (int)h->count * STORE_ROW + 12 ||
        bar->pos < 0 || bar->pos > UiScrollMaxPosition(bar->max, bar->page) ||
        bar->flags != NOVA_WM_SCROLL_VERTICAL || bar->held > UI_SB_DOWN ||
        !TERMINATED(h, count_text) || !TERMINATED(h, catalog_status) || !TERMINATED(h, nightly) ||
        !TERMINATED(h, installed_version) || !TERMINATED(h, update_status) ||
        !TERMINATED(h, update_notice) || !TERMINATED(h, update_channel))
        return false;

    bool scroll = bar->max > bar->page;
    GdiRect expected = scroll ? StoreBarRect(c) : (GdiRect){0};
    if (bar->x != expected.x || bar->y != expected.y || bar->width != expected.w ||
        bar->height != expected.h || (!scroll && bar->held != UI_SB_NONE))
        return false;
    GdiRect lr = StoreListRect(c, scroll);
    unsigned first = 0, count = 0;
    for (unsigned i = 0; i < h->count; i++) {
        if (!StoreRowIntersects(lr, StoreRowY(lr, (int)i, bar->pos))) continue;
        if (!count) first = i;
        count++;
    }
    if (p->first_row != first || p->row_count != count || count > NOVA_WM_STORE_ROWS)
        return false;
    for (unsigned i = 0; i < count; i++) {
        const NovaWmStoreRow *r = &p->rows[i];
        if (r->button >= BTN_COUNT || (r->flags & ~STORE_ROW_FLAGS) || !TERMINATED(r, name) ||
            !TERMINATED(r, publisher) || !TERMINATED(r, summary) || !TERMINATED(r, label) ||
            !TERMINATED(r, badge) || !TERMINATED(r, status))
            return false;
    }
    return true;
}
#undef TERMINATED

bool StorePaintSnapshot(const NovaWmStorePaint *p, uint64_t generation, GdiRect c,
                        StoreDrawIcon icon, void *icon_context)
{
    if (!p || !icon || !generation || p->generation != generation || !valid_snapshot(p, c)) return false;
    StorePaintView(&p->header, c, snapshot_row, (void *)p, icon, icon_context);
    return true;
}
