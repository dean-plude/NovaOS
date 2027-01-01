/*
 * screen.c — a console's screen buffers
 *
 * Each screen buffer keeps its cells, which libvterm (the Terminal's VT
 * emulator) edits from what programs write, so a full-screen program
 * leaves the same cells whether a Terminal or a pseudo console's host
 * draws its output.  What goes on to the terminal is what programs wrote
 * on the active screen buffer, and the rows that calls changed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vterm.h"
#include "con.h"

#define CON_MAX_CELLS (1024u * 1024u)
#define CON_NEWLINE_NO_RETURN 0x0008     /* DISABLE_NEWLINE_AUTO_RETURN */
#define CELL_LEADING   0x0100            /* COMMON_LVB_LEADING_BYTE: the left half of a wide character */
#define CELL_TRAILING  0x0200            /* COMMON_LVB_TRAILING_BYTE: its right half */
#define CELL_REVERSE   0x4000            /* COMMON_LVB_REVERSE_VIDEO */
#define CELL_UNDERLINE 0x8000            /* COMMON_LVB_UNDERSCORE */

static ConScreen *find(ConHost *h, uint32_t id)
{
    for (int i = 0; i < CON_SCREENS; i++) if (h->screen[i].cells && h->screen[i].id == id) return &h->screen[i];
    return NULL;
}

static void screen_free(ConScreen *s)
{
    if (s->vt) vterm_free(s->vt);
    free(s->cells);
    free(s->main_cells);
    memset(s, 0, sizeof(*s));
}

static void screen_blank(ConScreen *s, ConCell cell)
{
    uint32_t n = (uint32_t)s->cols * s->rows;
    for (uint32_t i = 0; i < n; i++) s->cells[i] = cell;
}

static int screen_sgr(char *seq, size_t cap, uint16_t attr)
{
    static const uint8_t map[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };
    return snprintf(seq, cap, "\x1b[0;%u;%u%s%sm",
                     30 + map[attr & 7] + ((attr & 8) ? 60 : 0),
                     40 + map[(attr >> 4) & 7] + ((attr & 0x80) ? 60 : 0),
                     (attr & CELL_UNDERLINE) ? ";4" : "", (attr & CELL_REVERSE) ? ";7" : "");
}

/* A Windows colour (0-15) for a libvterm colour: the 16 ANSI colours map
 * across, others to the nearest of them */
static uint16_t vt_color_attr(VTermState *st, VTermColor col, bool fg)
{
    static const uint8_t map[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };
    if (fg ? VTERM_COLOR_IS_DEFAULT_FG(&col) : VTERM_COLOR_IS_DEFAULT_BG(&col)) return fg ? 7 : 0;
    int idx = VTERM_COLOR_IS_INDEXED(&col) ? col.indexed.idx : 16;
    if (idx >= 16) {
        vterm_state_convert_color_to_rgb(st, &col);
        int best = 1 << 30;
        for (int i = 0; i < 16; i++) {
            VTermColor p;
            vterm_state_get_palette_color(st, i, &p);
            int dr = p.rgb.red - col.rgb.red, dg = p.rgb.green - col.rgb.green, db = p.rgb.blue - col.rgb.blue;
            int d = dr * dr + dg * dg + db * db;
            if (d < best) { best = d; idx = i; }
        }
    }
    return (uint16_t)(map[idx & 7] | (idx & 8));
}

/* The screen's attributes follow libvterm's pen */
static int vt_setpenattr(VTermAttr which, VTermValue *val, void *user)
{
    (void)which; (void)val;
    ConScreen *s = user;
    VTermState *st = vterm_obtain_state(s->vt);
    VTermValue v;
    vterm_state_get_penattr(st, VTERM_ATTR_FOREGROUND, &v);
    uint16_t attr = vt_color_attr(st, v.color, true);
    vterm_state_get_penattr(st, VTERM_ATTR_BACKGROUND, &v);
    attr |= (uint16_t)(vt_color_attr(st, v.color, false) << 4);
    vterm_state_get_penattr(st, VTERM_ATTR_BOLD, &v);
    if (v.boolean) attr |= 8;                           /* SGR 1: FOREGROUND_INTENSITY, as in conhost */
    vterm_state_get_penattr(st, VTERM_ATTR_REVERSE, &v);
    if (v.boolean) attr |= CELL_REVERSE;
    vterm_state_get_penattr(st, VTERM_ATTR_UNDERLINE, &v);
    if (v.number) attr |= CELL_UNDERLINE;
    s->attr = attr;
    return 1;
}

static int vt_putglyph(VTermGlyphInfo *info, VTermPos pos, void *user)
{
    ConScreen *s = user;
    if (pos.row < 0 || pos.row >= s->rows || pos.col < 0 || pos.col >= s->cols) return 1;
    uint32_t ch = info->chars[0];
    uint16_t c16 = ch && ch < 0x10000 && (ch < 0xD800 || ch >= 0xE000) ? (uint16_t)ch : '?';
    ConCell *cell = &s->cells[pos.row * s->cols + pos.col];
    if (info->width == 2 && pos.col + 1 < s->cols) {     /* as conhost: the character in both cells */
        cell[0] = (ConCell){ c16, (uint16_t)(s->attr | CELL_LEADING) };
        cell[1] = (ConCell){ c16, (uint16_t)(s->attr | CELL_TRAILING) };
    } else cell[0] = (ConCell){ c16, s->attr };
    return 1;
}

static int vt_movecursor(VTermPos pos, VTermPos oldpos, int visible, void *user)
{
    (void)oldpos; (void)visible;
    ConScreen *s = user;
    s->cursor_x = (uint16_t)pos.col;
    s->cursor_y = (uint16_t)pos.row;
    return 1;
}

/* (scrolling: libvterm moves the rows and erases what scrolled in) */
static int vt_moverect(VTermRect dest, VTermRect src, void *user)
{
    ConScreen *s = user;
    int h = src.end_row - src.start_row, w = src.end_col - src.start_col;
    if (h <= 0 || w <= 0) return 1;
    bool up = dest.start_row <= src.start_row;
    for (int i = 0; i < h; i++) {
        int k = up ? i : h - 1 - i;
        memmove(&s->cells[(dest.start_row + k) * s->cols + dest.start_col],
                &s->cells[(src.start_row + k) * s->cols + src.start_col], (size_t)w * sizeof(ConCell));
    }
    return 1;
}

static int vt_erase(VTermRect rect, int selective, void *user)
{
    (void)selective;
    ConScreen *s = user;
    ConCell blank = { ' ', (uint16_t)(s->attr & 0xFF) };
    for (int y = rect.start_row; y < rect.end_row; y++)
        for (int x = rect.start_col; x < rect.end_col; x++) s->cells[y * s->cols + x] = blank;
    return 1;
}

static int vt_settermprop(VTermProp prop, VTermValue *val, void *user)
{
    ConScreen *s = user;
    size_t bytes = (size_t)s->cols * s->rows * sizeof(ConCell);
    if (prop == VTERM_PROP_ALTSCREEN) {                 /* ?1049h: libvterm erases the alternate screen */
        if (val->boolean && !s->main_cells) {
            s->main_cells = malloc(bytes);
            if (!s->main_cells) return 0;
            memcpy(s->main_cells, s->cells, bytes);
        } else if (!val->boolean && s->main_cells) {
            memcpy(s->cells, s->main_cells, bytes);
            free(s->main_cells);
            s->main_cells = NULL;
        }
    } else if (prop == VTERM_PROP_CURSORVISIBLE && s == s->con->active) {
        if (val->boolean) s->con->cursor |= 0x100;
        else s->con->cursor &= ~0x100u;
    }
    return 1;
}

static const VTermStateCallbacks g_screen_cbs = {
    .putglyph = vt_putglyph, .movecursor = vt_movecursor, .moverect = vt_moverect,
    .erase = vt_erase, .setpenattr = vt_setpenattr, .settermprop = vt_settermprop,
};

/* (answers to queries such as DSR come from the terminal that draws the output) */
static void vt_discard(const char *s, size_t len, void *user) { (void)s; (void)len; (void)user; }

/* A new screen buffer of @cols by @rows blank cells in attributes 7 */
static bool screen_init(ConHost *h, ConScreen *s, uint32_t id, uint32_t cols, uint32_t rows)
{
    memset(s, 0, sizeof(*s));
    s->cells = malloc((size_t)cols * rows * sizeof(*s->cells));
    s->vt = s->cells ? vterm_new((int)rows, (int)cols) : NULL;
    if (!s->vt) { free(s->cells); s->cells = NULL; return false; }
    s->con = h;
    s->id = id;
    s->cols = (uint16_t)cols;
    s->rows = (uint16_t)rows;
    s->attr = 7;
    screen_blank(s, (ConCell){ ' ', 7 });
    vterm_set_utf8(s->vt, 1);
    vterm_output_set_callback(s->vt, vt_discard, NULL);
    VTermState *st = vterm_obtain_state(s->vt);
    vterm_state_set_callbacks(st, &g_screen_cbs, s);
    vterm_state_reset(st, 1);
    return true;
}

static ConCell *cells_resized(const ConCell *old, uint32_t old_cols, uint32_t old_rows,
                                    uint32_t cols, uint32_t rows, uint16_t attr)
{
    ConCell *cells = malloc((size_t)cols * rows * sizeof(*cells));
    if (!cells) return NULL;
    for (uint32_t i = 0; i < cols * rows; i++) cells[i] = (ConCell){ ' ', attr };
    uint32_t copy_cols = cols < old_cols ? cols : old_cols;
    uint32_t copy_rows = rows < old_rows ? rows : old_rows;
    for (uint32_t y = 0; y < copy_rows; y++)
        memcpy(cells + y * cols, old + y * old_cols, copy_cols * sizeof(*cells));
    return cells;
}

static bool screen_resize(ConScreen *s, uint32_t cols, uint32_t rows)
{
    if (!cols || !rows || cols > 32767 || rows > 32767 || cols * (uint64_t)rows > CON_MAX_CELLS)
        return false;
    uint16_t attr = (uint16_t)(s->attr & 0xFF);
    ConCell *cells = cells_resized(s->cells, s->cols, s->rows, cols, rows, attr);
    ConCell *main_cells = s->main_cells ? cells_resized(s->main_cells, s->cols, s->rows, cols, rows, attr) : NULL;
    if (!cells || (s->main_cells && !main_cells)) { free(cells); free(main_cells); return false; }
    free(s->cells);
    free(s->main_cells);
    s->cells = cells;
    s->main_cells = main_cells;
    s->cols = (uint16_t)cols;
    s->rows = (uint16_t)rows;
    vterm_set_size(s->vt, (int)rows, (int)cols);
    VTermPos pos;
    vterm_state_get_cursorpos(vterm_obtain_state(s->vt), &pos);
    s->cursor_x = (uint16_t)pos.col;
    s->cursor_y = (uint16_t)pos.row;
    return true;
}

static int utf8_len(uint8_t b) { return b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC0 ? 2 : 1; }

/* Program output into an emulator.  libvterm drops a character whose first
 * byte ends one write and whose others start the next, so the unfinished
 * UTF-8 character at the end of a write waits for the rest */
static void vt_write(ConScreen *s, const char *data, size_t len)
{
    if (s->pend_n) {
        int need = utf8_len((uint8_t)s->pend[0]);
        while (len && s->pend_n < need && ((uint8_t)*data & 0xC0) == 0x80) {
            s->pend[s->pend_n++] = *data++;
            len--;
        }
        if (s->pend_n < need && !len) return;            /* still unfinished */
        vterm_input_write(s->vt, s->pend, s->pend_n);
        s->pend_n = 0;
    }
    size_t keep = 0;
    for (size_t k = 1; k <= 3 && k <= len; k++) {
        uint8_t b = (uint8_t)data[len - k];
        if ((b & 0xC0) == 0x80) continue;
        if (b >= 0xC0 && utf8_len(b) > (int)k) keep = k;
        break;
    }
    if (len > keep) vterm_input_write(s->vt, data, len - keep);
    memcpy(s->pend, data + len - keep, keep);
    s->pend_n = (uint8_t)keep;
}

/* @data through @s's emulator, and on to the terminal when @s is the active
 * screen.  As in a Windows console, a line feed also returns the carriage
 * unless the program set DISABLE_NEWLINE_AUTO_RETURN; a pseudo console's
 * host gets the carriage return written out, as from conhost (the Terminal
 * adds its own). */
static void screen_feed(ConHost *h, ConScreen *s, const char *data, int len)
{
    bool active = s == h->active, cr = !(h->out_mode & CON_NEWLINE_NO_RETURN);
    int from = 0;
    for (int i = 0; i <= len; i++) {
        if (i < len && (data[i] != '\n' || !cr)) continue;
        if (i > from) {
            vt_write(s, data + from, (size_t)(i - from));
            if (active) ConPut(h, data + from, i - from);
        }
        if (i < len) {
            vt_write(s, "\r\n", 2);
            bool returned = i ? data[i - 1] == '\r' : h->out_cr;   /* (a CR LF from the program stays one) */
            if (active) ConPut(h, h->crlf && !returned ? "\r\n" : "\n", h->crlf && !returned ? 2 : 1);
        }
        from = i + 1;
    }
    if (active && len) h->out_cr = data[len - 1] == '\r';
}

/* A cell as the Terminal or a pseudo console's host draws it: UTF-8, the
 * right half of a wide character left out */
static int cell_utf8(const ConCell *row, uint32_t x, uint32_t cols, char *out)
{
    const ConCell *cell = &row[x];
    uint16_t ch = cell->ch;
    if (cell->attr & CELL_TRAILING) {
        if (x && (row[x - 1].attr & CELL_LEADING) && row[x - 1].ch == ch) return 0;
        ch = ' ';
    } else if ((cell->attr & CELL_LEADING) &&
               (x + 1 >= cols || !(cell[1].attr & CELL_TRAILING) || cell[1].ch != ch)) ch = ' ';
    if (ch < 0x20 || ch == 0x7F) ch = ' ';
    if (ch < 0x80) { out[0] = (char)ch; return 1; }
    if (ch < 0x800) {
        out[0] = (char)(0xC0 | (ch >> 6));
        out[1] = (char)(0x80 | (ch & 0x3F));
        return 2;
    }
    if (ch >= 0xD800 && ch < 0xE000) { out[0] = '?'; return 1; }
    out[0] = (char)(0xE0 | (ch >> 12));
    out[1] = (char)(0x80 | ((ch >> 6) & 0x3F));
    out[2] = (char)(0x80 | (ch & 0x3F));
    return 3;
}

/* Rows @top..@bottom of @s drawn again by the terminal (@clear: the whole
 * screen, cleared first), then the current attributes and cursor put back */
static void screen_render_rows(ConHost *h, ConScreen *s, uint32_t top, uint32_t bottom, bool clear)
{
    char seq[64];
    int n;
    if (clear) {
        n = snprintf(seq, sizeof(seq), "\x1b[2J\x1b[H");
        ConPut(h, seq, n);
    }
    uint16_t old_attr = 0xFFFF;
    for (uint32_t y = top; y <= bottom && y < s->rows; y++) {
        n = snprintf(seq, sizeof(seq), "\x1b[%u;1H", y + 1);
        ConPut(h, seq, n);
        const ConCell *row = &s->cells[y * s->cols];
        for (uint32_t x = 0; x < s->cols; x++) {
            uint16_t attr = row[x].attr & (0xFF | CELL_REVERSE | CELL_UNDERLINE);
            if (attr != old_attr) {
                n = screen_sgr(seq, sizeof(seq), attr);
                ConPut(h, seq, n);
                old_attr = attr;
            }
            char ch[3];
            int count = cell_utf8(row, x, s->cols, ch);
            if (count) ConPut(h, ch, count);
        }
    }
    /* (through the emulator too: a cursor waiting to wrap at the end of a
     * line stops waiting on both sides) */
    uint16_t attr = s->attr;
    n = screen_sgr(seq, sizeof(seq), attr);
    n += snprintf(seq + n, sizeof(seq) - (size_t)n, "\x1b[%u;%uH", s->cursor_y + 1, s->cursor_x + 1);
    screen_feed(h, s, seq, n);
    s->attr = attr;
}

static void screen_render(ConHost *h, ConScreen *s)
{
    screen_render_rows(h, s, 0, s->rows ? s->rows - 1u : 0, true);
}

/* The first screen buffer keeps the terminal's size until a program sets
 * its size (SetConsoleScreenBufferSize) */
static void screen0_follow(ConHost *h)
{
    ConScreen *s = find(h, 0);
    if (s && !s->sized && (s->cols != h->cols || s->rows != h->rows)) screen_resize(s, h->cols, h->rows);
}

bool ConScreensNew(ConHost *h)
{
    h->cursor = 25 | 0x100;
    h->active = &h->screen[0];
    return screen_init(h, h->active, 0, h->cols, h->rows);
}

void ConScreensFree(ConHost *h)
{
    for (int i = 0; i < CON_SCREENS; i++) screen_free(&h->screen[i]);
}

void ConScreenText(ConHost *h, uint32_t id, const char *data, int len)
{
    screen0_follow(h);
    ConScreen *s = find(h, id);
    if (s) screen_feed(h, s, data, len);
}

void ConEcho(ConHost *h, const char *data, int len)
{
    screen0_follow(h);
    screen_feed(h, h->active, data, len);
}

void ConScreenResized(ConHost *h, bool redraw)
{
    screen0_follow(h);
    if (redraw) screen_render(h, h->active);
}

void ConScreenClosed(ConHost *h, uint32_t id)
{
    ConScreen *s = id ? find(h, id) : NULL;
    if (!s) return;
    s->closed = true;                                   /* (the active one stays until another takes its place) */
    if (s != h->active) screen_free(s);
}

static uint32_t create(ConHost *h, uint32_t id)
{
    for (int i = 0; i < CON_SCREENS; i++)
        if (!h->screen[i].cells) return screen_init(h, &h->screen[i], id, h->cols, h->rows) ? 0 : 0xC0000017u;
    return 0xC000009Au;
}

/* SetConsoleCursorPosition and SetConsoleCursorInfo, as the sequences a
 * program could have written */
static uint32_t cursor_call(ConHost *h, ConScreen *s, uint32_t op, uint32_t value, uint32_t *result)
{
    char seq[32];
    int n;
    if (op == CON_GET_CURSOR_INFO) { *result = h->cursor; return 0; }
    if (op == CON_SET_CURSOR) {
        int x = (int16_t)(value & 0xFFFF), y = (int16_t)(value >> 16);
        if (x < 0 || y < 0 || x >= s->cols || y >= s->rows) return 0xC000000Du;
        n = snprintf(seq, sizeof(seq), "\x1b[%d;%dH", y + 1, x + 1);
    } else {
        if ((value & 0xFF) < 1 || (value & 0xFF) > 100 || (value & ~0x1FFu)) return 0xC000000Du;
        n = snprintf(seq, sizeof(seq), "\x1b[?25%c", (value & 0x100) ? 'h' : 'l');
    }
    screen_feed(h, s, seq, n);
    if (op == CON_SET_CURSOR_INFO) h->cursor = value;
    return 0;
}

static bool screen_coord(const ConScreen *s, int x, int y)
{
    return x >= 0 && y >= 0 && x < s->cols && y < s->rows;
}

uint32_t ConScreenCall(ConHost *h, uint32_t id, uint32_t op, uint32_t value, void *data, uint32_t len, uint32_t *result)
{
    *result = 0;
    if (op == CON_SCREEN_CREATE) return create(h, id);
    screen0_follow(h);
    ConScreen *s = find(h, id);
    if (!s) return 0xC0000008u;
    if (op >= CON_SET_CURSOR && op <= CON_SET_CURSOR_INFO) return cursor_call(h, s, op, value, result);
    uint32_t status = 0;
    bool redraw = false, clear = false;
    uint32_t top = 0, bottom = s->rows ? s->rows - 1u : 0;   /* the rows to draw again */
    if (op == CON_SCREEN_INFO) {
        if (!data || len < sizeof(ConInfo)) status = 0xC000000Du;
        else {
            uint16_t win_cols = s->cols < h->cols ? s->cols : h->cols;
            uint16_t win_rows = s->rows < h->rows ? s->rows : h->rows;
            ConInfo info = {
                (int16_t)s->cols, (int16_t)s->rows, (int16_t)s->cursor_x, (int16_t)s->cursor_y,
                s->attr, 0, 0, (int16_t)(win_cols - 1), (int16_t)(win_rows - 1),
                (int16_t)h->cols, (int16_t)h->rows
            };
            memcpy(data, &info, sizeof(info));
        }
    } else if (op == CON_SCREEN_ACTIVATE) {
        ConScreen *old = h->active;
        h->active = s;
        screen_render(h, s);
        if (old->closed && old != s) screen_free(old);
    } else if (op == CON_SCREEN_SET_ATTR || op == CON_SCREEN_SET_CURSOR ||
               op == CON_SCREEN_SET_SIZE || op == CON_SCREEN_FILL_CHAR ||
               op == CON_SCREEN_FILL_ATTR || op == CON_SCREEN_READ_TEXT ||
               op == CON_SCREEN_READ_ATTR || op == CON_SCREEN_WRITE_CELLS ||
               op == CON_SCREEN_READ_CELLS || op == CON_SCREEN_SCROLL) {
        if (!data || len < sizeof(ConRequest)) status = 0xC000000Du;
        else {
            ConRequest *r = data;
            uint32_t total = (uint32_t)s->cols * s->rows;
            if (op == CON_SCREEN_SET_ATTR) {
                char seq[32];                           /* what is written next: in these colours */
                int n = screen_sgr(seq, sizeof(seq), r->value);
                screen_feed(h, s, seq, n);
                s->attr = r->value;
            } else if (op == CON_SCREEN_SET_CURSOR) {
                if (!screen_coord(s, r->x, r->y)) status = 0xC000000Du;
                else {
                    char seq[32];
                    int n = snprintf(seq, sizeof(seq), "\x1b[%d;%dH", r->y + 1, r->x + 1);
                    screen_feed(h, s, seq, n);
                }
            } else if (op == CON_SCREEN_SET_SIZE) {
                if (r->width <= 0 || r->height <= 0) status = 0xC000000Du;
                else if ((uint64_t)r->width * (uint64_t)r->height > CON_MAX_CELLS) status = 0xC000000Du;
                else if (!screen_resize(s, (uint16_t)r->width, (uint16_t)r->height)) status = 0xC0000017u;
                else {
                    s->sized = true;
                    redraw = clear = s == h->active;
                    bottom = s->rows - 1u;
                }
            } else if (op == CON_SCREEN_FILL_CHAR || op == CON_SCREEN_FILL_ATTR ||
                       op == CON_SCREEN_READ_TEXT || op == CON_SCREEN_READ_ATTR) {
                uint32_t at;
                if (!screen_coord(s, r->x, r->y)) status = 0xC000000Du;
                else if (r->count > (len - sizeof(*r)) / (op == CON_SCREEN_READ_TEXT ? 2u :
                                                            op == CON_SCREEN_READ_ATTR ? 2u : 1u) &&
                         (op == CON_SCREEN_READ_TEXT || op == CON_SCREEN_READ_ATTR)) status = 0xC000000Du;
                else {
                    at = (uint32_t)r->y * s->cols + (uint32_t)r->x;
                    uint32_t done = r->count < total - at ? r->count : total - at;
                    if (op == CON_SCREEN_FILL_CHAR)
                        for (uint32_t i = 0; i < done; i++) s->cells[at + i].ch = r->value;
                    else if (op == CON_SCREEN_FILL_ATTR)
                        for (uint32_t i = 0; i < done; i++) s->cells[at + i].attr = r->value;
                    else if (op == CON_SCREEN_READ_TEXT) {
                        uint16_t *out = (uint16_t *)((uint8_t *)data + sizeof(*r));
                        for (uint32_t i = 0; i < done; i++) out[i] = s->cells[at + i].ch;
                    } else {
                        uint16_t *out = (uint16_t *)((uint8_t *)data + sizeof(*r));
                        for (uint32_t i = 0; i < done; i++) out[i] = s->cells[at + i].attr;
                    }
                    *result = done;
                    redraw = (op == CON_SCREEN_FILL_CHAR || op == CON_SCREEN_FILL_ATTR) && s == h->active && done;
                    top = at / s->cols;
                    bottom = (at + (done ? done - 1 : 0)) / s->cols;
                }
            } else if (op == CON_SCREEN_WRITE_CELLS || op == CON_SCREEN_READ_CELLS) {
                if (r->width <= 0 || r->height <= 0 || r->left > r->right || r->top > r->bottom ||
                    r->x < 0 || r->y < 0 || r->x + r->right - r->left >= r->width ||
                    r->y + r->bottom - r->top >= r->height ||
                    (uint64_t)(uint16_t)r->width * (uint16_t)r->height >
                        (len - sizeof(*r)) / sizeof(ConCell)) status = 0xC000000Du;
                else {
                    int l = r->left, t = r->top, rr = r->right, b = r->bottom;
                    if (l < 0) l = 0;
                    if (t < 0) t = 0;
                    if (rr >= s->cols) rr = s->cols - 1;
                    if (b >= s->rows) b = s->rows - 1;
                    if (l > rr || t > b) status = 0xC000000Du;
                    else {
                        ConCell *cells = (ConCell *)((uint8_t *)data + sizeof(*r));
                        for (int y = t; y <= b; y++) for (int x = l; x <= rr; x++) {
                            ConCell *dst = &s->cells[y * s->cols + x];
                            ConCell *src = &cells[((r->y + y - r->top) * r->width) + r->x + x - r->left];
                            if (op == CON_SCREEN_WRITE_CELLS) *dst = *src;
                            else *src = *dst;
                        }
                        r->left = (int16_t)l; r->top = (int16_t)t; r->right = (int16_t)rr; r->bottom = (int16_t)b;
                        redraw = op == CON_SCREEN_WRITE_CELLS && s == h->active;
                        top = (uint32_t)t;
                        bottom = (uint32_t)b;
                    }
                }
            } else if (op == CON_SCREEN_SCROLL) {
                if (r->left < 0 || r->top < 0 || r->left > r->right || r->top > r->bottom ||
                    r->right >= s->cols || r->bottom >= s->rows ||
                    (r->flags && (r->clip_left > r->clip_right || r->clip_top > r->clip_bottom)))
                    status = 0xC000000Du;
                else {
                    int width = r->right - r->left + 1, height = r->bottom - r->top + 1;
                    size_t bytes = (size_t)width * height * sizeof(ConCell);
                    ConCell *copy = malloc(bytes);
                    if (!copy) status = 0xC0000017u;
                    else {
                        ConCell fill = { r->value, r->attributes };
                        for (int y = 0; y < height; y++)
                            memcpy(copy + y * width, s->cells + (r->top + y) * s->cols + r->left,
                                   width * sizeof(*copy));
                        for (int y = 0; y < height; y++) for (int x = 0; x < width; x++) {
                            int sy = r->top + y, sx = r->left + x;
                            s->cells[sy * s->cols + sx] = fill;
                            int dy = r->dest_y + y, dx = r->dest_x + x;
                            bool in_clip = !r->flags ||
                                (dx >= r->clip_left && dx <= r->clip_right &&
                                 dy >= r->clip_top && dy <= r->clip_bottom);
                            if (in_clip && dx >= 0 && dy >= 0 && dx < s->cols && dy < s->rows)
                                s->cells[dy * s->cols + dx] = copy[y * width + x];
                        }
                        free(copy);
                        redraw = s == h->active;
                        int lo = r->top < r->dest_y ? r->top : r->dest_y;
                        int hi = r->bottom > r->dest_y + height - 1 ? r->bottom : r->dest_y + height - 1;
                        top = lo < 0 ? 0 : (uint32_t)lo;
                        bottom = hi >= s->rows ? s->rows - 1u : (uint32_t)hi;
                    }
                }
            }
        }
    } else status = 0xC000000Du;
    if (!status && redraw && top <= bottom) screen_render_rows(h, s, top, bottom, clear);
    return status;
}
