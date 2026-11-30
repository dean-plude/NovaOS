/* Text geometry and drawing for Notepad. */
#include "notepad_view.h"
#include "palette.h"
#include "ui_button.h"

#define NP_RECT RECT
#include "notepad_painter.inc"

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
