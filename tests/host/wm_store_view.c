#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef __unused
#undef __used
#include "../../kernel/apps/store_view.h"
#include "../../kernel/gdi/raster.h"

void *GdiAlloc(size_t bytes) { return malloc(bytes); }
void *GdiAllocZero(size_t bytes) { return calloc(1, bytes); }
void GdiFree(void *memory) { free(memory); }

static void icon(void *context, int x, int y, int size)
{
    (void)context;
    GdiRoundGradV(RECT(x, y, size, size), 5, GDI_C(5, 80, 165), GDI_C(15, 180, 180));
    GdiTextCenter(x, y + 4, size, "S", GDI_WHITE);
}

typedef struct {
    unsigned calls;
    char name[32];
} Rows;

static void native_row(void *data, unsigned ordinal, StoreRowView *row)
{
    Rows *rows = data;
    rows->calls++;
    snprintf(rows->name, sizeof(rows->name), "Application %u", ordinal);
    *row = (StoreRowView){
        .color = GDI_C(32, 92, 150), .button = ordinal % BTN_COUNT,
        .flags = STORE_ROW_PRESSED | (ordinal & 1 ? STORE_ROW_BAD_STATUS : STORE_ROW_BADGE_PASSED) |
                 (ordinal & 2 ? STORE_ROW_UNPACKING : 0),
        .name = rows->name, .publisher = "Publisher", .summary = "Clipped catalog summary",
        .label = "AP", .badge = ordinal & 1 ? "Failed last nightly" : "Verified: Silver",
        .status = ordinal & 1 ? "Could not download" : "Installed  -  Supported",
    };
}

static void capture_fixture(NovaWmStorePaint *p, GdiRect c, unsigned category,
                            unsigned count, int scroll, unsigned update_button, unsigned update_flags)
{
    memset(p, 0, sizeof(*p));
    p->generation = 47;
    NovaWmStoreHeader *h = &p->header;
    h->category = category;
    h->count = count;
    h->flags = STORE_REFRESHING | update_flags;
    h->update_button = update_button;
    snprintf(h->count_text, sizeof(h->count_text), "%u app%s", count, count == 1 ? "" : "s");
    strcpy(h->catalog_status, "Catalog saved");
    strcpy(h->nightly, "Nightly 2026-11-30");
    strcpy(h->installed_version, "This PC has NovaOS 1.0");
    strcpy(h->update_status, "Writing - 24 MB of 80 MB");
    strcpy(h->update_notice, "An earlier upgrade was rolled back.");
    strcpy(h->update_channel, "Updates come from the configured channel");
    h->bar = (NovaWmScrollPaint){
        .max = (int)count * 84 + 12, .page = c.h - 56, .pos = scroll, .flags = NOVA_WM_SCROLL_VERTICAL,
    };
    bool has_scroll = h->bar.max > h->bar.page;
    if (has_scroll) {
        h->bar.x = c.w - 17;
        h->bar.y = 56;
        h->bar.width = 17;
        h->bar.height = c.h - 56;
        h->bar.held = UI_SB_THUMB;
    }
    Rows rows = {0};
    for (unsigned i = 0; i < count; i++) {
        /* Original Store starts at list.y + 6 and includes both edge rows. */
        int y = 6 + (int)i * 84 - scroll;
        if (y + 84 < 0 || y > c.h - 56) continue;
        if (!p->row_count) p->first_row = i;
        assert(p->row_count < NOVA_WM_STORE_ROWS);
        NovaWmStoreRow *out = &p->rows[p->row_count++];
        StoreRowView input;
        native_row(&rows, i, &input);
        out->color = input.color;
        out->button = input.button;
        out->flags = input.flags;
#define COPY(field) strcpy(out->field, input.field)
        COPY(name); COPY(publisher); COPY(summary); COPY(label); COPY(badge); COPY(status);
#undef COPY
    }
}

static void compare_views(unsigned category, unsigned count, int scroll,
                          unsigned update_button, unsigned update_flags, int scale)
{
    const GdiRect client = RECT(-9, 11, 792, 450);
    const int logical_width = 840, logical_height = 510;
    int width = logical_width * scale, height = logical_height * scale;
    size_t pixels = (size_t)width * height;
    UINT32 *native = malloc(pixels * sizeof(*native));
    UINT32 *peer = malloc(pixels * sizeof(*peer));
    NovaWmStorePaint *snapshot = malloc(sizeof(*snapshot));
    assert(native && peer && snapshot);
    for (size_t i = 0; i < pixels; i++) native[i] = peer[i] = ((UINT32)i * 0x02030du) & 0xffffffu;
    capture_fixture(snapshot, client, category, count, scroll, update_button, update_flags);

    GdiRenderTarget target = {
        .base = native, .stride = width, .scale = scale, .bgr = scale == 2,
        .x0 = -24 * scale, .x1 = (logical_width - 24) * scale, .y0 = 0, .y1 = height,
        .screen_w = width, .screen_h = height,
    };
    GdiRect damage = RECT(-7, 16, 776, 428);
    GdiRasterSetTarget(&target);
    assert(GdiSetBounds(&damage));
    GdiSetClip(client);
    Rows rows = {0};
    StorePaintView(&snapshot->header, client, native_row, &rows, icon, NULL);
    assert(rows.calls == snapshot->row_count);
    target.base = peer;
    GdiRasterSetTarget(&target);
    assert(GdiSetBounds(&damage));
    GdiSetClip(client);
    assert(StorePaintSnapshot(snapshot, 47, client, icon, NULL));
    assert(memcmp(native, peer, pixels * sizeof(*peer)) == 0);
    assert(peer[0] == 0);

    assert(!StorePaintSnapshot(snapshot, 48, client, icon, NULL));
    snapshot->first_row++;
    assert(!StorePaintSnapshot(snapshot, 47, client, icon, NULL));
    snapshot->first_row--;
    if (snapshot->row_count) {
        memset(snapshot->rows[0].name, 'x', sizeof(snapshot->rows[0].name));
        assert(!StorePaintSnapshot(snapshot, 47, client, icon, NULL));
    }
    snapshot->row_count = NOVA_WM_STORE_ROWS + 1;
    assert(!StorePaintSnapshot(snapshot, 47, client, icon, NULL));
    assert(memcmp(native, peer, pixels * sizeof(*peer)) == 0);
    GdiRasterSetTarget(NULL);
    free(snapshot);
    free(peer);
    free(native);
}

int main(void)
{
    for (unsigned category = CAT_ALL; category < CAT_UPDATES; category++)
        compare_views(category, 13, 141, UB_NONE, 0, category & 1 ? 2 : 1);
    compare_views(CAT_INSTALLED, 0, 0, UB_NONE, 0, 1);
    compare_views(CAT_UPDATES, 0, 0, UB_CHECK, STORE_UPDATE_BAD, 1);
    compare_views(CAT_UPDATES, 0, 0, UB_NONE, STORE_UPDATE_DOWNLOADING, 2);
    compare_views(CAT_UPDATES, 0, 0, UB_RESTART, STORE_UPDATE_PRESSED, 2);
    return 0;
}
