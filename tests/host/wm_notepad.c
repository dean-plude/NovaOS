#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef __unused
#undef __used
#include "../../kernel/apps/notepad_view.h"
#include "../../kernel/apps/palette.h"
#include "../../kernel/gdi/raster.h"

static const uint64_t generation = UINT64_C(0xf12345676543210f);
static unsigned char storage[NOVA_WM_NOTEPAD_MAX_BYTES + 1];

void *GdiAlloc(size_t size) { return malloc(size); }
void *GdiAllocZero(size_t size) { return calloc(1, size); }
void GdiFree(void *memory) { free(memory); }

/* These are the original built-in button and Notepad painter operations. */
static void reference_button(GdiRect r, const char *label, bool primary)
{
    GdiRoundRect(r, 6, primary ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
    if (!primary) GdiRoundBorderAlpha(r, 6, GDI_WHITE, 18);
    GdiTextCenter(r.x, r.y + (r.h - GDI_FONT_H) / 2, r.w, label,
                  primary ? GDI_BLACK : UI_TEXT);
}

static void reference_paint(const NotepadModel *n, GdiRect c, bool active, const char *status)
{
    int cell = GdiMonoCellW256();
    NotepadToolbar buttons = NotepadToolbarLayout(c);
    GdiFillRect(RECT(c.x, c.y, c.w, 36), UI_PANEL);
    reference_button(buttons.save, "Save", false);
    reference_button(buttons.copy, "Copy", false);
    reference_button(buttons.paste, "Paste", false);
    GdiTextT(c.x + 262, c.y + 10, "Ctrl+S save,  Ctrl+C / X / V", UI_TEXT3);
    GdiFillRect(RECT(c.x, c.y + 35, c.w, 1), UI_LINE);

    GdiRect ta = RECT(c.x, c.y + 36, c.w, c.h - 36 - 26);
    GdiSetClip(ta);
    int vis = NotepadVisibleLines(c);
    int skip = n->top;
    UINT32 p = 0;
    while (skip > 0 && p < n->len)
        if (n->text[p++] == '\n') skip--;
    int caret_line = 0;
    for (UINT32 i = 0; i < n->caret; i++)
        if (n->text[i] == '\n') caret_line++;
    for (int l = n->top; l < n->top + vis + 1 && p <= n->len; l++) {
        UINT32 e = NotepadLineEnd(n, p);
        int y = ta.y + 8 + (l - n->top) * 18;
        UINT32 sa, sb;
        if (NotepadSelection(n, &sa, &sb) && sa <= e && sb > p) {
            UINT32 f = sa > p ? sa : p, t = sb < e ? sb : e;
            int x0 = ta.x + 12 + ((int)(f - p) * cell) / 256;
            int x1 = ta.x + 12 + ((int)(t - p) * cell) / 256 + (sb > e ? cell / 512 + 3 : 0);
            GdiAlphaFill(RECT(x0, y, x1 - x0, 18), UI_ACCENT, 110);
        }
        GdiTextMonoN(ta.x + 12, y, n->text + p, (int)(e - p), UI_TEXT);
        if (l == caret_line && active) {
            int col = (int)(n->caret - p);
            GdiFillRect(RECT(ta.x + 12 + (col * cell) / 256, y, 2, 17), UI_ACCENT);
        }
        if (e >= n->len) break;
        p = e + 1;
    }
    GdiSetClip(c);

    int sy = c.y + c.h - 26;
    GdiFillRect(RECT(c.x, sy, c.w, 26), UI_PANEL);
    GdiFillRect(RECT(c.x, sy, c.w, 1), UI_LINE);
    char st[64];
    snprintf(st, sizeof(st), "Ln %d, Col %d", caret_line + 1,
             (int)(n->caret - NotepadLineStart(n, n->caret)) + 1);
    GdiTextT(c.x + 12, sy + 5, status[0] ? status : st, UI_TEXT2);
    GdiTextT(c.x + c.w - 120, sy + 5, "Plain text   LF", UI_TEXT3);
}

static void reference_icon(int x, int y, int size)
{
    static const int path[][2] = { {28,16}, {28,84}, {72,84}, {72,32}, {56,16}, {28,16} };
    static const int fold[][2] = { {56,16}, {56,32}, {72,32} };
    static const int l1[][2] = { {40,52}, {60,52} }, l2[][2] = { {40,66}, {60,66} };
    const int (*paths[])[2] = {path, fold, l1, l2};
    const int counts[] = {6, 3, 2, 2};
    GdiRoundGradV(RECT(x, y, size, size), size * 22 / 100,
                  GDI_C(0x62, 0xA4, 0xFF), GDI_C(0x2A, 0x64, 0xE0));
    int stroke = size * 16 * 8 / 100;
    if (stroke < 22) stroke = 22;
    for (size_t group = 0; group < sizeof(counts) / sizeof(counts[0]); group++) {
        const int (*points)[2] = paths[group];
        for (int i = 0; i + 1 < counts[group]; i++) {
            GdiPoint a = { x * 16 + size * 16 * points[i][0] / 100, y * 16 + size * 16 * points[i][1] / 100 };
            GdiPoint b = { x * 16 + size * 16 * points[i+1][0] / 100, y * 16 + size * 16 * points[i+1][1] / 100 };
            GdiLine(a, b, stroke, GDI_WHITE);
        }
    }
}

static void check_frame(NotepadModel n, bool active, const char *status, GdiRect c, int scale, bool partial)
{
    void *packet = storage + 1;                 /* decode an unaligned wire address */
    size_t bytes;
    assert(NotepadMakePaintSnapshot(&n, c, active, status, generation, packet, sizeof(storage) - 1, &bytes));
    NovaWmNotepadPaint wire;
    memcpy(&wire, packet, sizeof(wire));
    assert(bytes == sizeof(wire) + wire.text_bytes);
    assert(wire.generation == generation && wire.top == (UINT32)n.top);

    int width = 2190 * scale, height = 190 * scale;
    size_t count = (size_t)width * height, size = count * sizeof(UINT32);
    UINT32 *ref = malloc(size), *peer = malloc(size), *kernel = malloc(size);
    assert(ref && peer && kernel);
    for (size_t i = 0; i < count; i++)
        ref[i] = peer[i] = kernel[i] = ((UINT32)i * 0x71a63u) & 0xffffffu;
    GdiRenderTarget target = {
        .base = ref, .stride = width, .scale = scale, .bgr = scale == 2,
        .x0 = -30 * scale, .x1 = width - 30 * scale, .y0 = -4 * scale, .y1 = height - 4 * scale,
        .screen_w = width, .screen_h = height,
    };
    GdiRect damage = RECT(0, 45, 1830, 91);
    const GdiRect *bounds = partial ? &damage : NULL;
    GdiRasterSetTarget(&target);
    assert(GdiSetBounds(bounds));
    GdiSetClip(c);
    reference_paint(&n, c, active, status);
    reference_icon(-10, 1, 16);

    target.base = peer;
    GdiRasterSetTarget(&target);
    assert(GdiSetBounds(bounds));
    GdiSetClip(c);
    assert(NotepadPaintSnapshot(packet, bytes, generation, c, snprintf));
    NotepadDrawIcon(-10, 1, 16);
    assert(!memcmp(ref, peer, size));

    target.base = kernel;
    GdiRasterSetTarget(&target);
    assert(GdiSetBounds(bounds));
    GdiSetClip(c);
    NotepadPaint(&n, c, active, status, reference_button, snprintf);
    NotepadDrawIcon(-10, 1, 16);
    assert(!memcmp(ref, kernel, size));

    target.base = peer;
    GdiRasterSetTarget(&target);
    assert(!NotepadPaintSnapshot(packet, bytes, generation - 1, c, snprintf));
    assert(!NotepadPaintSnapshot(packet, bytes - 1, generation, c, snprintf));
    wire.row_count++;
    memcpy(packet, &wire, sizeof(wire));
    assert(!NotepadPaintSnapshot(packet, bytes, generation, c, snprintf));
    assert(!memcmp(ref, peer, size));
    GdiRasterSetTarget(NULL);
    free(ref);
    free(peer);
    free(kernel);
}

static void packet_rows(void)
{
    char text[] = "first\none\n\ntwo\nlast";
    const char expected[] = "one\n\ntwo";
    NotepadModel n = { .text = text, .len = sizeof(text) - 1, .top = 1, .anchor = 2, .caret = sizeof(text) - 1 };
    GdiRect client = RECT(0, 0, 620, 114);
    size_t bytes;
    assert(NotepadMakePaintSnapshot(&n, client, false, "", generation, storage, sizeof(storage), &bytes));
    NovaWmNotepadPaint wire;
    memcpy(&wire, storage, sizeof(wire));
    assert(wire.row_count == 3 && wire.text_bytes == sizeof(expected) - 1);
    assert(bytes == sizeof(wire) + sizeof(expected) - 1);
    assert(!memcmp(storage + sizeof(wire), expected, sizeof(expected) - 1));
    assert(wire.flags == NOVA_WM_NOTEPAD_SELECTED && wire.selection_first == -4);
    assert(wire.selection_end > (int)wire.text_bytes);
}

static void packet_bounds(void)
{
    char *text = malloc(NOTEPAD_TEXT_MAX);
    assert(text);
    memset(text, 's', NOTEPAD_TEXT_MAX);
    GdiRect client = RECT(0, 0, 620, 110);
    NotepadModel n = { .text = text, .len = NOTEPAD_TEXT_MAX };
    size_t size = 73;
    memset(storage, 0x5a, sizeof(storage));
    assert(!NotepadMakePaintSnapshot(&n, client, true, "", generation, storage, sizeof(storage), &size));
    assert(size == 73 && storage[0] == 0x5a && storage[sizeof(storage) - 1] == 0x5a);
    n.len = NOVA_WM_NOTEPAD_MAX_BYTES - sizeof(NovaWmNotepadPaint);
    assert(NotepadMakePaintSnapshot(&n, client, true, "", generation, storage, sizeof(storage), &size));
    assert(size == NOVA_WM_NOTEPAD_MAX_BYTES && storage[size] == 0x5a);
    assert(!NotepadMakePaintSnapshot(&n, client, true, "", generation, storage, size - 1, &size));
    free(text);
}

int main(void)
{
    char short_text[] = "outside\n\nbody\nnext\n\nlast\nhidden";
    char long_line[620];
    memset(long_line, 'q', sizeof(long_line));
    long_line[7] = 0;                     /* GdiTextMonoN resumes at the next 255-byte chunk */
    long_line[258] = (char)0xf0;
    long_line[565] = '\n';
    long_line[619] = '\n';
    GdiRect standard = RECT(-12, 3, 640, 119), wide = RECT(-12, 3, 2160, 176);
    NotepadModel cases[] = {
        { .text = short_text, .len = sizeof(short_text) - 1, .top = 1, .caret = 6, .anchor = 28 },
        { .text = short_text, .len = sizeof(short_text) - 1, .top = 2, .caret = 14, .anchor = 6 },
        { .text = short_text, .len = sizeof(short_text) - 1, .top = 7, .caret = 0, .anchor = 0 },
        { .text = short_text, .len = 8, .top = 1, .caret = 8, .anchor = 7 },
        { .text = long_line, .len = sizeof(long_line), .top = 0, .caret = 294, .anchor = 569 },
        { .text = long_line, .len = sizeof(long_line), .top = 0, .caret = 620, .anchor = 620 },
        { .text = short_text, .len = 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++)
        for (int scale = 1; scale <= 2; scale++)
            for (int partial = 0; partial <= 1; partial++)
                check_frame(cases[i], i % 2 == 0, i % 3 ? "" : "Copied 12 characters",
                            cases[i].text == long_line ? wide : standard, scale, partial);
    packet_rows();
    packet_bounds();
    return 0;
}
