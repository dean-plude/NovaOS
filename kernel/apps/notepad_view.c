/* Text geometry and drawing for Notepad. */
#include "notepad_view.h"
#include "palette.h"
#include "ui_button.h"

#define NP_PAD     12
#define NP_LINE_H  18
#define NP_STAT_H  26

UINT32 NotepadLineStart(const NotepadModel *n, UINT32 pos)
{
    while (pos > 0 && n->text[pos - 1] != '\n') pos--;
    return pos;
}

static UINT32 line_end(const char *text, UINT32 length, UINT32 pos)
{
    while (pos < length && text[pos] != '\n') pos++;
    return pos;
}

UINT32 NotepadLineEnd(const NotepadModel *n, UINT32 pos)
{
    return line_end(n->text, n->len, pos);
}

static int line_of(const NotepadModel *n, UINT32 pos)
{
    int l = 0;
    for (UINT32 i = 0; i < pos; i++) if (n->text[i] == '\n') l++;
    return l;
}

static UINT32 pos_of_line(const NotepadModel *n, int line)
{
    UINT32 p = 0;
    while (line > 0 && p < n->len) { if (n->text[p++] == '\n') line--; }
    return p;
}

static int total_lines(const NotepadModel *n) { return line_of(n, n->len) + 1; }

static GdiRect text_area(GdiRect c)
{
    return RECT(c.x, c.y + NP_BAR_H, c.w, c.h - NP_BAR_H - NP_STAT_H);
}

int NotepadVisibleLines(GdiRect client)
{
    int v = (text_area(client).h - 2 * 8) / NP_LINE_H;
    return v < 1 ? 1 : v;
}

void NotepadKeepCaretVisible(NotepadModel *n, GdiRect client)
{
    int l = line_of(n, n->caret), vis = NotepadVisibleLines(client);
    if (l < n->top) n->top = l;
    if (l >= n->top + vis) n->top = l - vis + 1;
}

/* The selection as [a, b) */
bool NotepadSelection(const NotepadModel *n, UINT32 *a, UINT32 *b)
{
    if (n->anchor > n->len) return false;
    *a = n->anchor < n->caret ? n->anchor : n->caret;
    *b = n->anchor < n->caret ? n->caret : n->anchor;
    return *a != *b;
}

void NotepadMoveVertical(NotepadModel *n, int dir)
{
    int line = line_of(n, n->caret) + dir;
    if (line < 0 || line >= total_lines(n)) return;
    UINT32 s = pos_of_line(n, line), e = NotepadLineEnd(n, s);
    UINT32 p = s + (UINT32)n->want_col;
    n->caret = p > e ? e : p;
}

NotepadToolbar NotepadToolbarLayout(GdiRect c)
{
    return (NotepadToolbar){
        .save = RECT(c.x + 10, c.y + 4, 84, 28),
        .copy = RECT(c.x + 100, c.y + 4, 70, 28),
        .paste = RECT(c.x + 176, c.y + 4, 70, 28),
    };
}

void NotepadPlaceCaret(NotepadModel *n, GdiRect c, int x, int y)
{
    /* Place the caret at the clicked cell */
    GdiRect ta = text_area(c);
    int line = n->top + (y + c.y - ta.y - 8) / NP_LINE_H;
    if (line < 0) line = 0;
    if (line >= total_lines(n)) line = total_lines(n) - 1;
    int col = ((x - NP_PAD) * 256 + GdiMonoCellW256() / 2) / GdiMonoCellW256();
    if (col < 0) col = 0;
    UINT32 s = pos_of_line(n, line), e = NotepadLineEnd(n, s);
    n->caret = s + (UINT32)col > e ? e : s + (UINT32)col;
    n->want_col = (int)(n->caret - s);
}

static NovaWmNotepadPaint viewport(const NotepadModel *n, GdiRect c, bool active, UINT32 first)
{
    NovaWmNotepadPaint view = {
        .text_bytes = n->len - first, .row_count = (UINT32)NotepadVisibleLines(c) + 1,
        .top = n->top, .caret_line = line_of(n, n->caret),
        .caret_col = n->caret - NotepadLineStart(n, n->caret),
        .flags = active ? NOVA_WM_NOTEPAD_ACTIVE : 0,
    };
    UINT32 a, b;
    if (NotepadSelection(n, &a, &b)) {
        view.flags |= NOVA_WM_NOTEPAD_SELECTED;
        view.selection_first = (INT32)a - (INT32)first;
        view.selection_end = (INT32)b - (INT32)first;
    }
    return view;
}

static void paint_view(const NovaWmNotepadPaint *view, const char *text, const char *status, GdiRect c,
                       NotepadDrawButton draw_button, NotepadFormat format)
{
    int cell = GdiMonoCellW256();

    /* Toolbar */
    NotepadToolbar buttons = NotepadToolbarLayout(c);
    GdiFillRect(RECT(c.x, c.y, c.w, NP_BAR_H), UI_PANEL);
    draw_button(buttons.save, "Save", false);
    draw_button(buttons.copy, "Copy", false);
    draw_button(buttons.paste, "Paste", false);
    GdiTextT(c.x + 262, c.y + 10, "Ctrl+S save,  Ctrl+C / X / V", UI_TEXT3);
    GdiFillRect(RECT(c.x, c.y + NP_BAR_H - 1, c.w, 1), UI_LINE);

    /* Text */
    GdiRect ta = text_area(c);
    GdiSetClip(ta);
    UINT32 p = 0;
    for (UINT32 row = 0; row < view->row_count; row++) {
        UINT32 e = line_end(text, view->text_bytes, p);
        int y = ta.y + 8 + (int)row * NP_LINE_H;
        int sa = view->selection_first, sb = view->selection_end;
        if ((view->flags & NOVA_WM_NOTEPAD_SELECTED) && sa <= (int)e && sb > (int)p) {
            int f = sa > (int)p ? sa : (int)p, t = sb < (int)e ? sb : (int)e;
            int x0 = ta.x + NP_PAD + ((f - (int)p) * cell) / 256;
            int x1 = ta.x + NP_PAD + ((t - (int)p) * cell) / 256 + (sb > (int)e ? cell / 512 + 3 : 0);
            GdiAlphaFill(RECT(x0, y, x1 - x0, NP_LINE_H), UI_ACCENT, 110);
        }
        GdiTextMonoN(ta.x + NP_PAD, y, text + p, (int)(e - p), UI_TEXT);
        if (view->top + row == view->caret_line && (view->flags & NOVA_WM_NOTEPAD_ACTIVE))
            GdiFillRect(RECT(ta.x + NP_PAD + ((int)view->caret_col * cell) / 256, y, 2, 17), UI_ACCENT);
        if (e >= view->text_bytes) break;
        p = e + 1;
    }
    GdiSetClip(c);

    /* Status bar */
    int sy = c.y + c.h - NP_STAT_H;
    GdiFillRect(RECT(c.x, sy, c.w, NP_STAT_H), UI_PANEL);
    GdiFillRect(RECT(c.x, sy, c.w, 1), UI_LINE);
    char st[64];
    format(st, sizeof(st), "Ln %d, Col %d", (int)view->caret_line + 1, (int)view->caret_col + 1);
    GdiTextT(c.x + 12, sy + 5, status[0] ? status : st, UI_TEXT2);
    GdiTextT(c.x + c.w - 120, sy + 5, "Plain text   LF", UI_TEXT3);
}

void NotepadPaint(const NotepadModel *n, GdiRect c, bool active, const char *status,
                  NotepadDrawButton draw_button, NotepadFormat format)
{
    UINT32 first = pos_of_line(n, n->top);
    NovaWmNotepadPaint view = viewport(n, c, active, first);
    paint_view(&view, n->text + first, status, c, draw_button, format);
}

bool NotepadMakePaintSnapshot(const NotepadModel *n, GdiRect c, bool active,
                              const char *status, uint64_t generation,
                              void *dst, size_t capacity, size_t *written)
{
    if (!generation || !dst || !written || !n || !n->text || !status ||
        n->len > NOTEPAD_TEXT_MAX || n->caret > n->len || n->top < 0 ||
        (UINT32)n->top > NOTEPAD_TEXT_MAX)
        return false;
    UINT32 first = pos_of_line(n, n->top);
    NovaWmNotepadPaint view = viewport(n, c, active, first);
    for (UINT32 row = 1, p = first; row <= view.row_count; row++) {
        UINT32 end = NotepadLineEnd(n, p);
        if (end == n->len || row == view.row_count) {
            view.row_count = row;
            view.text_bytes = end - first;
            break;
        }
        p = end + 1;
    }
    size_t size = sizeof(view) + view.text_bytes;
    if (size > NOVA_WM_NOTEPAD_MAX_BYTES || size > capacity) return false;

    view.generation = generation;
    for (size_t i = 0; i + 1 < sizeof(view.status) && status[i]; i++)
        view.status[i] = status[i];
    __builtin_memcpy(dst, &view, sizeof(view));
    __builtin_memcpy((char *)dst + sizeof(view), n->text + first, view.text_bytes);
    *written = size;
    return true;
}

static bool valid_rows(const NovaWmNotepadPaint *view, const char *text)
{
    UINT32 p = 0;
    for (UINT32 row = 0; row < view->row_count; row++) {
        UINT32 end = line_end(text, view->text_bytes, p);
        if ((end == view->text_bytes) != (row + 1 == view->row_count)) return false;
        if (view->top + row == view->caret_line && view->caret_col > end - p) return false;
        p = end + 1;
    }
    return true;
}

bool NotepadPaintSnapshot(const void *packet, size_t bytes, uint64_t generation,
                          GdiRect c, NotepadFormat format)
{
    NovaWmNotepadPaint view;
    if (!packet || !generation || bytes < sizeof(view) || bytes > NOVA_WM_NOTEPAD_MAX_BYTES)
        return false;
    __builtin_memcpy(&view, packet, sizeof(view));
    if (view.generation != generation || view.text_bytes != bytes - sizeof(view) ||
        !view.row_count || view.row_count > view.text_bytes + 1 ||
        view.row_count > (UINT32)NotepadVisibleLines(c) + 1 ||
        view.top > NOTEPAD_TEXT_MAX || view.caret_line > NOTEPAD_TEXT_MAX ||
        view.caret_col > NOTEPAD_TEXT_MAX || view.status[sizeof(view.status) - 1] ||
        (view.flags & ~(NOVA_WM_NOTEPAD_ACTIVE | NOVA_WM_NOTEPAD_SELECTED)))
        return false;

    if (view.flags & NOVA_WM_NOTEPAD_SELECTED) {
        if (view.selection_first < -(INT32)NOTEPAD_TEXT_MAX || view.selection_end > (INT32)NOTEPAD_TEXT_MAX ||
            view.selection_first >= view.selection_end) return false;
    } else if (view.selection_first || view.selection_end) return false;

    const char *text = (const char *)packet + sizeof(view);
    if (!valid_rows(&view, text)) return false;
    paint_view(&view, text, view.status, c, UiPaintButton, format);
    return true;
}

static GdiPoint icon_point(int x, int y, int size, int px, int py)
{
    return (GdiPoint){ x * 16 + size * 16 * px / 100, y * 16 + size * 16 * py / 100 };
}

void NotepadDrawIcon(int x, int y, int size)
{
    GdiRoundGradV(RECT(x, y, size, size), size * 22 / 100,
                  GDI_C(0x62, 0xA4, 0xFF), GDI_C(0x2A, 0x64, 0xE0));
    int stroke = size * 16 * 8 / 100;
    if (stroke < 22) stroke = 22;
    GdiPoint tl = icon_point(x, y, size, 28, 16), shoulder = icon_point(x, y, size, 56, 16);
    GdiPoint corner = icon_point(x, y, size, 72, 32), br = icon_point(x, y, size, 72, 84);
    GdiPoint bl = icon_point(x, y, size, 28, 84);
    GdiLine(tl, bl, stroke, GDI_WHITE);
    GdiLine(bl, br, stroke, GDI_WHITE);
    GdiLine(br, corner, stroke, GDI_WHITE);
    GdiLine(corner, shoulder, stroke, GDI_WHITE);
    GdiLine(shoulder, tl, stroke, GDI_WHITE);
    GdiPoint fold = icon_point(x, y, size, 56, 32);
    GdiLine(shoulder, fold, stroke, GDI_WHITE);
    GdiLine(fold, corner, stroke, GDI_WHITE);
    GdiLine(icon_point(x, y, size, 40, 52), icon_point(x, y, size, 60, 52), stroke, GDI_WHITE);
    GdiLine(icon_point(x, y, size, 40, 66), icon_point(x, y, size, 60, 66), stroke, GDI_WHITE);
}
