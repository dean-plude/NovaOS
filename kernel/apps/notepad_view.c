/* Text geometry and drawing for Notepad. */
#include "notepad_view.h"
#include "palette.h"

#define NP_PAD     12
#define NP_LINE_H  18
#define NP_STAT_H  26

UINT32 NotepadLineStart(const NotepadModel *n, UINT32 pos)
{
    while (pos > 0 && n->text[pos - 1] != '\n') pos--;
    return pos;
}

UINT32 NotepadLineEnd(const NotepadModel *n, UINT32 pos)
{
    while (pos < n->len && n->text[pos] != '\n') pos++;
    return pos;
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

void NotepadPaint(const NotepadModel *n, GdiRect c, bool active, const char *status,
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
    int vis = NotepadVisibleLines(c);
    UINT32 p = pos_of_line(n, n->top);
    int caret_line = line_of(n, n->caret);
    for (int l = n->top; l < n->top + vis + 1 && p <= n->len; l++) {
        UINT32 e = NotepadLineEnd(n, p);
        int y = ta.y + 8 + (l - n->top) * NP_LINE_H;
        UINT32 sa, sb;
        if (NotepadSelection(n, &sa, &sb) && sa <= e && sb > p) {      /* the selected part of this line */
            UINT32 f = sa > p ? sa : p, t = sb < e ? sb : e;
            int x0 = ta.x + NP_PAD + ((int)(f - p) * cell) / 256;
            int x1 = ta.x + NP_PAD + ((int)(t - p) * cell) / 256 + (sb > e ? cell / 512 + 3 : 0);
            GdiAlphaFill(RECT(x0, y, x1 - x0, NP_LINE_H), UI_ACCENT, 110);
        }
        GdiTextMonoN(ta.x + NP_PAD, y, n->text + p, (int)(e - p), UI_TEXT);
        if (l == caret_line && active) {
            int col = (int)(n->caret - p);
            GdiFillRect(RECT(ta.x + NP_PAD + (col * cell) / 256, y, 2, 17), UI_ACCENT);
        }
        if (e >= n->len) break;
        p = e + 1;
    }
    GdiSetClip(c);

    /* Status bar */
    int sy = c.y + c.h - NP_STAT_H;
    GdiFillRect(RECT(c.x, sy, c.w, NP_STAT_H), UI_PANEL);
    GdiFillRect(RECT(c.x, sy, c.w, 1), UI_LINE);
    char st[64];
    format(st, sizeof(st), "Ln %d, Col %d", caret_line + 1,
           (int)(n->caret - NotepadLineStart(n, n->caret)) + 1);
    GdiTextT(c.x + 12, sy + 5, status[0] ? status : st, UI_TEXT2);
    GdiTextT(c.x + c.w - 120, sy + 5, "Plain text   LF", UI_TEXT3);
}
