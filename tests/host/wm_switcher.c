#include <assert.h>
#include <stdlib.h>
#include <string.h>

#undef __unused
#undef __used
#include "../../kernel/gdi/raster.h"
#include "../../include/nova_shell_style.h"
#include "../../userland/programs/nova-wm/legacy/switcher_view.h"

void *GdiAlloc(size_t size) { return malloc(size); }
void *GdiAllocZero(size_t size) { return calloc(1, size); }
void GdiFree(void *memory) { free(memory); }

typedef struct {
    uint32_t id;
    GdiRect rect;
} IconCall;

typedef struct {
    unsigned count;
    IconCall icons[NOVA_WM_SWITCHER_MAX_CARDS];
} IconTrace;

static void draw_icon(void *context, uint32_t id, GdiRect r)
{
    IconTrace *trace = context;
    assert(trace->count < NOVA_WM_SWITCHER_MAX_CARDS);
    trace->icons[trace->count++] = (IconCall){ id, r };
    if (id % 2u) {
        static const UINT32 image[] = { 0x8075f429, 0xa50f50b2, 0x00ffffff, 0xffc409a8 };
        GdiDrawImage(r, image, 2, 2);
    } else {
        GdiRoundGradV(r, r.w * 22 / 100, GDI_C(245, 64, 31), GDI_C(0, 52, 154));
        GdiLine((GdiPoint){ r.x * 16 + 63, r.y * 16 + 91 },
                (GdiPoint){ r.x * 16 + 541, r.y * 16 + 687 }, 27, GDI_WHITE);
    }
}

/* Drawing order and geometry from the kernel's pre-snapshot switcher. */
static void legacy_switcher(const NovaWmSwitcherPaint *snapshot, IconTrace *trace)
{
    int n = (int)snapshot->count, cw = 168, ch = 132, gap = 12;
    int per_row = (snapshot->screen_width - 80) / (cw + gap);
    if (per_row < 1) per_row = 1;
    int cols = n < per_row ? n : per_row, rows = (n + per_row - 1) / per_row;
    int pw = cols * (cw + gap) + gap + 16, ph = rows * (ch + gap) + gap + 16;
    int px = (snapshot->screen_width - pw) / 2, py = (snapshot->screen_height - ph) / 2 - 40;
    GdiDropShadow(RECT(px, py + 4, pw, ph), 12, 20, 90);
    GdiRoundRect(RECT(px, py, pw, ph), 12, GDI_C(0x20, 0x20, 0x20), POP_LINE);
    for (int i = 0; i < n; i++) {
        const NovaWmSwitcherCard *card = &snapshot->cards[i];
        if (!card->window_id) continue;
        int x = px + 8 + gap + (i % per_row) * (cw + gap), y = py + 8 + gap + (i / per_row) * (ch + gap);
        bool sel = (uint32_t)i == snapshot->selected;
        GdiRoundRect(RECT(x, y, cw, ch), 8,
                     sel ? GDI_C(0x3A, 0x3A, 0x3A) : GDI_C(0x2B, 0x2B, 0x2B),
                     sel ? GDI_C(0x60, 0xB8, 0xF8) : POP_LINE);
        if (sel)
            GdiRoundRect(RECT(x - 2, y - 2, cw + 4, ch + 4), 10, GDI_TRANSPARENT, GDI_C(0x60, 0xB8, 0xF8));
        if (trace) draw_icon(trace, card->window_id, RECT(x + (cw - 48) / 2, y + 22, 48, 48));
        GdiTextCenter(x, y + 84, cw, card->title, POP_TEXT);
        if (card->flags & NOVA_WM_SWITCHER_MINIMIZED)
            GdiTextCenter(x, y + 104, cw, "Minimized", POP_TEXT2);
    }
}

static void compare(int scale, int width, unsigned count, bool missing, bool partial, bool icons)
{
    enum { HEIGHT = 363 };
    NovaWmSwitcherPaint snapshot = {
        .screen_width = width, .screen_height = HEIGHT, .count = count, .selected = count / 2,
    };
    for (unsigned i = 0; i < count; i++) {
        if (missing && i % 3 == 0) continue;
        NovaWmSwitcherCard *card = &snapshot.cards[i];
        card->window_id = 210 - i * 3;  /* deliberately not by creation order */
        if (i % 2 == 0) card->flags = NOVA_WM_SWITCHER_MINIMIZED;
        strcpy(card->title, i % 2 ? "An application title..." : "Untitled");
    }

    size_t pixels = (size_t)width * HEIGHT * scale * scale;
    UINT32 *reference = malloc(pixels * sizeof(*reference));
    UINT32 *replay = malloc(pixels * sizeof(*replay));
    assert(reference && replay);
    for (size_t i = 0; i < pixels; i++)
        reference[i] = replay[i] = ((UINT32)i * 0x016541ebu) & 0xffffffu;
    GdiRenderTarget target = {
        .base = reference, .stride = width * scale, .scale = scale, .bgr = scale == 2,
        .x1 = width * scale, .y1 = HEIGHT * scale,
        .screen_w = width * scale, .screen_h = HEIGHT * scale,
    };
    GdiRect clip = partial ? RECT(width / 3, 47, width / 2, 187) : RECT(0, 0, width, HEIGHT);
    IconTrace old_trace = {0}, new_trace = {0};
    GdiRasterSetTarget(&target);
    GdiSetClip(clip);
    legacy_switcher(&snapshot, icons ? &old_trace : NULL);

    target.base = replay;
    GdiRasterSetTarget(&target);
    GdiSetClip(clip);
    SwitcherPaint(&snapshot, icons ? draw_icon : NULL, &new_trace);
    assert(memcmp(reference, replay, pixels * sizeof(*replay)) == 0);
    assert(old_trace.count == new_trace.count);
    for (unsigned i = 0; i < old_trace.count; i++) {
        assert(old_trace.icons[i].id == new_trace.icons[i].id);
        assert(memcmp(&old_trace.icons[i].rect, &new_trace.icons[i].rect, sizeof(GdiRect)) == 0);
    }
    free(reference);
    free(replay);
}

int main(void)
{
    for (int scale = 1; scale <= 2; scale++) {
        compare(scale, 116, 1, false, false, true);
        compare(scale, 116, 1, true, false, true);
        compare(scale, 644, 5, false, false, true);
        compare(scale, 644, 6, true, true, true);
        compare(scale, 901, 9, false, true, false);
        compare(scale, 901, NOVA_WM_SWITCHER_MAX_CARDS, true, false, true);
    }
    return 0;
}
