/*
 * novaterminal.c — the Terminal: a window to type commands in, and the
 * screen of the console programs they start
 *
 *   novaterminal                  in the current folder (the desktop's: Documents)
 *   novaterminal /run COMMAND     COMMAND as if typed there
 *   novaterminal /console ...     another program's new console (kernel32's
 *                                 CREATE_NEW_CONSOLE)
 *
 * Output is kept as wrapped lines in a scrollback buffer; the prompt and
 * the line being typed are drawn after it.  What a line does is
 * novaterminal/commands.c's, and the console a program runs on is
 * novaterminal/sys.c's.  A program that addresses the screen gets a VT
 * emulator (libvterm) in place of the lines.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "novaui.h"
#include "novaterminal/term.h"
#include "vterm.h"

#define T_ROWS   400
#define T_HIST   16
#define T_PAD    10
#define T_LINE_H 18

#define T_BG      GDI_C(0x0C, 0x0C, 0x0C)
#define T_FG      GDI_C(0xCC, 0xCC, 0xCC)
#define T_DIM     GDI_C(0x80, 0x80, 0x80)
#define T_ERR     GDI_C(0xF1, 0x4C, 0x4C)
#define T_PROMPT  GDI_C(0x4C, 0xC2, 0xFF)

/* a console's modes (SetConsoleMode) */
#define IN_PROCESSED 0x0001
#define IN_LINE      0x0002
#define IN_VT        0x0200
#define OUT_NO_CR    0x0008              /* DISABLE_NEWLINE_AUTO_RETURN */

/* The program running in the window */
typedef struct {
    SysJob *run;               /* NULL: none, a command can be typed */
    NovaConInfo con;           /* its console's modes, as of the last look */
    bool    adopted;           /* another program made this window for it: it closes when the program ends */
    bool    open_line;         /* the last line is the program's unfinished line */
    int     sgr;               /* K_* its last colour stands for */
    bool    accent;            /* ... or the accent */
    int     col;               /* its output column (after '\r') */
    int     esc;               /* inside an escape sequence: 1 ESC, 2 CSI, 3 OSC */
    int     esc_arg;           /* the CSI's first number */
    char    csi[24];           /* the CSI's parameter bytes so far */
    int     csi_n;
    /* Screen mode: a program that addresses the screen (cursor moves, the
     * alternate screen) or reads keys one at a time gets a VT emulator
     * (libvterm) the size of the window; lines it scrolls off the top
     * join the scrollback, and its screen does when it ends */
    VTerm       *vt;
    VTermScreen *vs;
    char    vt_pend[4];        /* an unfinished UTF-8 character (vt_feed) */
    UINT8   vt_pend_n;
    int     vt_rows, vt_cols;
    bool    vt_alt;            /* on the alternate screen */
    bool    vt_cursor;         /* the cursor is shown */
} Job;

struct Term {
    char     line[T_ROWS][T_COLS + 1];
    UINT8    kind[T_ROWS];
    UINT8    split[T_ROWS];     /* first `split` chars drawn in accent */
    int      count;
    int      scroll;            /* lines scrolled back from the bottom */
    char     input[T_INPUT_MAX + 1];  /* the line being typed: wraps onto as many rows as it needs */
    int      in_len;
    char    *hist[T_HIST];            /* (heap) */
    int      hist_n, hist_pos;
    Job      job;
    WND     *w;
    /* a selection (mouse drag): lines of the whole buffer, the prompt line last */
    bool     selecting, has_sel;
    int      sel_l0, sel_c0, sel_l1, sel_c1;
};

/* -----------------------------------------------------------------------
 * Output
 * ----------------------------------------------------------------------- */
static int term_cols(Term *t)
{
    GdiRect c = WmClientRect(t->w);
    int cols = ((c.w - 2 * T_PAD) * 256) / GdiMonoCellW256();
    if (cols < 20) cols = 20;
    if (cols > T_COLS) cols = T_COLS;
    return cols;
}

static int new_line(Term *t, int kind, int split)
{
    if (t->count == T_ROWS) {                 /* drop the oldest line */
        memmove(t->line[0], t->line[1], sizeof(t->line[0]) * (T_ROWS - 1));
        memmove(t->kind, t->kind + 1, T_ROWS - 1);
        memmove(t->split, t->split + 1, T_ROWS - 1);
        t->count--;
    }
    int i = t->count++;
    t->line[i][0] = '\0';
    t->kind[i]  = (UINT8)kind;
    t->split[i] = (UINT8)split;
    return i;
}

/* The serial port's copy ("serial on") goes out in whole lines, since the
 * kernel's own lines come in between: an unfinished one waits for its rest,
 * and goes out as it is when a prompt turns out to be all (term_tick) */
static char   g_part[512];
static int    g_part_n;
static UINT64 g_part_at;

static void serial_rest(void)
{
    SysSerial(g_part, g_part_n);
    g_part_n = 0;
}

static void serial_lines(bool full)            /* the whole lines held; @full: something in any case */
{
    int n = g_part_n;
    while (n && g_part[n - 1] != '\n') n--;
    if (!n && full) n = g_part_n;
    SysSerial(g_part, n);
    memmove(g_part, g_part + n, (size_t)(g_part_n -= n));
}

static void serial_copy(const char *s, int n)
{
    for (int i = 0; i < n; i++) {
        if (g_part_n == (int)sizeof(g_part)) serial_lines(true);
        g_part[g_part_n++] = s[i];
    }
    serial_lines(false);
    g_part_at = UiTicks();
}

/* Print text (may contain '\n'), wrapping at the window width */
static void tprint_ex(Term *t, int kind, int split, const char *s)
{
    serial_copy(s, (int)strlen(s));
    serial_copy("\n", 1);
    int cols = term_cols(t);
    int i = new_line(t, kind, split);
    int n = 0;
    for (; *s; s++) {
        if (*s == '\n' || n >= cols) {
            t->line[i][n] = '\0';
            i = new_line(t, kind, 0);
            n = 0;
            if (*s == '\n') continue;
        }
        if (*s == '\t') { do { t->line[i][n++] = ' '; } while (n % 4 && n < cols); continue; }
        if (*s == '\r') continue;
        t->line[i][n++] = *s;
    }
    t->line[i][n] = '\0';
    t->scroll = 0;
}

void tprint(Term *t, const char *s) { tprint_ex(t, K_NORMAL, 0, s); }
void terr(Term *t, const char *s)   { tprint_ex(t, K_ERROR, 0, s); }

void tprintf(Term *t, const char *fmt, ...)
{
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    tprint(t, buf);
}

static void prompt_text(char *buf, int cap)
{
    char path[T_PATH_MAX];
    current_folder(path, sizeof(path));
    snprintf(buf, (size_t)cap, "%s> ", path);
}

/* A typed line into the scrollback after the prompt (wrapped as it was shown) */
static void echo_line(Term *t, const char *text, const char *tail)
{
    char p[T_PATH_MAX + 4];
    prompt_text(p, sizeof(p));
    size_t pl = strlen(p), cap = pl + strlen(text) + strlen(tail) + 1;
    char *b = malloc(cap);
    if (!b) return;
    snprintf(b, cap, "%s%s%s", p, text, tail);
    tprint_ex(t, K_NORMAL, pl > 255 ? 255 : (int)pl, b);
    free(b);
}

/* -----------------------------------------------------------------------
 * The program in the window
 * ----------------------------------------------------------------------- */
static bool g_marked = true;   /* this command's end was marked already */
static void done_mark(void)    /* ... for a test harness that reads the serial port ("serial on") */
{
    serial_rest();
    if (!g_marked) SysSerial("\n[TERM-DONE]\n", 13);
    g_marked = true;
}

static void job_end(Term *t, bool kill)
{
    if (!t->job.adopted) done_mark();             /* (a new console's window is not the command's) */
    if (t->job.run) SysEnd(t->job.run, kill);
    if (t->job.vt) vterm_free(t->job.vt);
    memset(&t->job, 0, sizeof(t->job));
}

static void proc_output(Term *t, const char *s, int n);
static void proc_finish(Term *t);
static void screen_resize(Term *t);
static bool screen_enter(Term *t);

static bool raw_keys(const Job *j) { return !(j->con.in_mode & IN_LINE); }

/* Ten times a second, and at once when the program writes or ends (UiWake) */
static bool term_tick(WND *w)
{
    static char buf[4096];
    Term *t = w->user;
    Job *j = &t->job;
    if (!j->run) return false;
    const char *error;
    int state = SysState(j->run, &error);
    if (state == SYS_STARTING) return false;
    if (state == SYS_FAILED) { terr(t, error); job_end(t, true); return true; }
    bool changed = false;
    screen_resize(t);
    SysModes(j->run, &j->con);
    if (!j->vt && raw_keys(j) && screen_enter(t)) changed = true;   /* a program reading keys one at a time gets the screen */
    for (int rounds = 0, n; rounds < 32 && (n = SysRead(j->run, buf, sizeof(buf))) > 0; rounds++) {   /* (all a console holds) */
        proc_output(t, buf, n);
        changed = true;
    }
    if (g_part_n && UiTicks() - g_part_at >= 5) serial_rest();
    if (state == SYS_ENDED) {
        if (j->adopted) { WmDestroyWindow(w); return false; }       /* as a Windows console window does */
        proc_finish(t);
        return true;
    }
    SysServed(j->run);
    return changed;
}

/* Write @ch at column @col of line @l (space-padding, keeping it terminated) */
static void line_put(char *l, int col, char ch)
{
    int len = (int)strlen(l);
    while (len < col) l[len++] = ' ';
    l[col] = ch;
    if (col >= len) l[col + 1] = '\0';
}

/* -----------------------------------------------------------------------
 * Screen mode (libvterm)
 * ----------------------------------------------------------------------- */
static int term_rows(Term *t)
{
    GdiRect c = WmClientRect(t->w);
    int r = (c.h - 2 * T_PAD) / T_LINE_H;
    return r < 2 ? 2 : r;
}

/* A cell's character as the ASCII the monospace font has: box drawing as
 * lines and corners, anything else outside ASCII as '?' */
static char cell_char(UINT32 c)
{
    if (!c) return ' ';
    if (c >= ' ' && c < 0x7F) return (char)c;
    if (c == 0xA0) return ' ';
    if (c >= 0x2500 && c <= 0x257F) {
        if (c == 0x2500 || c == 0x2501 || c == 0x2504 || c == 0x2505 || c == 0x2508 || c == 0x2509 ||
            c == 0x254C || c == 0x254D || c == 0x2550) return '-';
        if (c == 0x2502 || c == 0x2503 || c == 0x2506 || c == 0x2507 || c == 0x250A || c == 0x250B ||
            c == 0x254E || c == 0x254F || c == 0x2551) return '|';
        return '+';
    }
    if (c == 0x2026) return '.';                       /* ellipsis */
    if (c == 0x2018 || c == 0x2019) return '\'';
    if (c == 0x201C || c == 0x201D) return '"';
    if (c == 0x2022 || c == 0x00B7) return '*';
    if (c >= 0x2580 && c <= 0x259F) return '#';         /* blocks */
    if (c == 0x263A || c == 0x263B) return '@';         /* faces: a DOS game's player, as a roguelike draws it */
    if (c == 0x2261) return '=';                       /* (code page 437's F0h, a ladder in bootRogue) */
    return '?';
}

/* The text of screen row @row (trailing blanks dropped) */
static int vt_row_text(Term *t, int row, char *out, int cap)
{
    Job *j = &t->job;
    int n = 0, last = 0;
    VTermPos pos = { .row = row };
    for (pos.col = 0; pos.col < j->vt_cols && n < cap - 1; pos.col++) {
        VTermScreenCell cell;
        if (!vterm_screen_get_cell(j->vs, pos, &cell)) break;
        if (cell.width == 0) continue;                 /* the second half of a wide one */
        out[n++] = cell_char(cell.chars[0]);
        if (out[n - 1] != ' ') last = n;
    }
    out[last] = '\0';
    return last;
}

/* libvterm: a line scrolled off the top of the primary screen */
static int vt_pushline(int cols, const VTermScreenCell *cells, void *user)
{
    Term *t = user;
    int i = new_line(t, K_NORMAL, 0), n = 0, last = 0;
    for (int c = 0; c < cols && n < T_COLS; c++) {
        if (cells[c].width == 0) continue;
        t->line[i][n++] = cell_char(cells[c].chars[0]);
        if (t->line[i][n - 1] != ' ') last = n;
    }
    t->line[i][last] = '\0';
    return 1;
}

static int vt_settermprop(VTermProp prop, VTermValue *val, void *user)
{
    Job *j = &((Term *)user)->job;
    if (prop == VTERM_PROP_ALTSCREEN) j->vt_alt = val->boolean;
    if (prop == VTERM_PROP_CURSORVISIBLE) j->vt_cursor = val->boolean;
    return 1;
}

/* libvterm's replies (device attributes, cursor position reports) are
 * typed input for the program */
static void vt_output(const char *s, size_t len, void *user)
{
    Job *j = &((Term *)user)->job;
    for (size_t i = 0; i < len && j->run; i++) SysKey(j->run, 0, 0, (UINT8)s[i], 0);
}

static const VTermScreenCallbacks g_vt_cbs = {
    .settermprop = vt_settermprop,
    .sb_pushline = vt_pushline,
};

/* Start screen mode: the lines on show move into the emulator's screen
 * (the last one, still open, with the cursor after it) */
/* A program that takes the whole screen gets at least a PC's 80 x 25, as
 * a console window has (a DOS program's screen is 25 rows): the window
 * grows to fit, never shrinks */
static void screen_min_size(Term *t)
{
    if (SysMaximized(t->w->hwnd)) return;
    int rows = term_rows(t), cols = term_cols(t);
    GdiRect c = WmClientRect(t->w);
    if (rows < 25) c.h += (25 - rows) * T_LINE_H;
    if (cols < 80) c.w += ((80 - cols) * GdiMonoCellW256() + 255) / 256;
    if (rows < 25 || cols < 80) WmSetClientSize(t->w, c.w, c.h);
}

static bool screen_enter(Term *t)
{
    Job *j = &t->job;
    if (j->vt) return true;
    screen_min_size(t);
    SysSize(j->run, term_cols(t), term_rows(t));
    int rows = term_rows(t), cols = term_cols(t);
    VTerm *vt = vterm_new(rows, cols);
    if (!vt) return false;
    vterm_set_utf8(vt, 1);
    j->vt = vt;
    j->vt_pend_n = 0;
    j->vs = vterm_obtain_screen(vt);
    j->vt_rows = rows;
    j->vt_cols = cols;
    j->vt_cursor = true;
    vterm_screen_enable_altscreen(j->vs, 1);
    vterm_screen_set_callbacks(j->vs, &g_vt_cbs, t);
    vterm_output_set_callback(vt, vt_output, t);
    vterm_screen_reset(j->vs, 1);
    int keep = t->count < rows - 1 ? t->count : rows - 1;
    int from = t->count - keep;
    char buf[T_COLS + 3];
    for (int i = from; i < t->count; i++) {
        bool last = i == t->count - 1 && j->open_line;
        int n = snprintf(buf, sizeof(buf), last ? "%s" : "%s\r\n", t->line[i]);
        vterm_input_write(vt, buf, (size_t)n);
        if (last) {                                    /* the cursor where the program left it */
            n = snprintf(buf, sizeof(buf), "\r\x1b[%dG", (j->col < cols ? j->col : cols - 1) + 1);
            vterm_input_write(vt, buf, (size_t)n);
        }
    }
    t->count = from;                                   /* those lines are on the screen now */
    j->open_line = false;
    t->has_sel = false;
    t->scroll = 0;
    return true;
}

/* End screen mode: the primary screen's lines, down to the last one used,
 * join the scrollback */
static void screen_leave(Term *t)
{
    Job *j = &t->job;
    if (!j->vt) return;
    if (!j->vt_alt) {
        VTermPos cur;
        vterm_state_get_cursorpos(vterm_obtain_state(j->vt), &cur);
        char text[T_COLS + 1];
        int last = cur.col ? cur.row : cur.row - 1;
        for (int r = 0; r < j->vt_rows; r++)
            if (vt_row_text(t, r, text, sizeof(text))) { if (r > last) last = r; }
        for (int r = 0; r <= last; r++) {
            vt_row_text(t, r, text, sizeof(text));
            int i = new_line(t, K_NORMAL, 0);
            strncpy(t->line[i], text, T_COLS);
            t->line[i][T_COLS] = '\0';
        }
    }
    vterm_free(j->vt);
    j->vt = NULL;
    j->vs = NULL;
    j->open_line = false;
}

/* The window changed size: so does the screen */
static void screen_resize(Term *t)
{
    Job *j = &t->job;
    int rows = term_rows(t), cols = term_cols(t);
    SysSize(j->run, cols, rows);
    if (!j->vt || (rows == j->vt_rows && cols == j->vt_cols)) return;
    vterm_set_size(j->vt, rows, cols);
    j->vt_rows = rows;
    j->vt_cols = cols;
}

/* CSI sequences that address the screen start screen mode: cursor
 * positioning, clearing it, scroll regions, the alternate screen */
static bool screen_csi(const char *p, int n, char final)
{
    if (final == 'H' || final == 'f' || final == 'r' || final == 'd') return true;
    if (final == 'J') return n == 1 && (p[0] == '2' || p[0] == '3');
    if ((final == 'h' || final == 'l') && n >= 2 && p[0] == '?') {
        int v = 0;
        for (int i = 1; i < n && p[i] >= '0' && p[i] <= '9'; i++) v = v * 10 + (p[i] - '0');
        return v == 25 || v == 1049 || v == 1047 || v == 47;
    }
    return false;
}

/* Text into the emulator.  libvterm drops a character whose first byte ends
 * one write and whose others start the next, so the unfinished character at
 * the end of a write waits for the rest */
static int utf8_len(UINT8 b) { return b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC0 ? 2 : 1; }

static void vt_feed(Job *j, const char *data, size_t len)
{
    if (j->vt_pend_n) {
        int need = utf8_len((UINT8)j->vt_pend[0]);
        while (len && j->vt_pend_n < need && ((UINT8)*data & 0xC0) == 0x80) {
            j->vt_pend[j->vt_pend_n++] = *data++;
            len--;
        }
        if (j->vt_pend_n < need && !len) return;           /* still unfinished */
        vterm_input_write(j->vt, j->vt_pend, j->vt_pend_n);
        j->vt_pend_n = 0;
    }
    size_t keep = 0;
    for (size_t k = 1; k <= 3 && k <= len; k++) {
        UINT8 b = (UINT8)data[len - k];
        if ((b & 0xC0) == 0x80) continue;
        if (b >= 0xC0 && utf8_len(b) > (int)k) keep = k;
        break;
    }
    if (len > keep) vterm_input_write(j->vt, data, len - keep);
    memcpy(j->vt_pend, data + len - keep, keep);
    j->vt_pend_n = (UINT8)keep;
}

/* Program output to the screen grid.  As in a Windows console, a line feed
 * also returns the carriage unless the program set DISABLE_NEWLINE_AUTO_RETURN. */
static void vt_write(Job *j, const char *s, size_t n)
{
    if (j->con.out_mode & OUT_NO_CR) { vt_feed(j, s, n); return; }
    size_t from = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] != '\n') continue;
        if (i > from) vt_feed(j, s + from, i - from);
        vt_feed(j, "\r\n", 2);
        from = i + 1;
    }
    if (n > from) vt_feed(j, s + from, n - from);
}

/* Append program output: '\n' ends the line, '\r' returns to column 0,
 * '\b' backs up; the unfinished last line stays open for more. */
static void proc_output(Term *t, const char *s, int n)
{
    serial_copy(s, n);
    Job *j = &t->job;
    if (j->vt) {
        vt_write(j, s, (size_t)n);
        return;
    }
    int cols = term_cols(t);
    for (int k = 0; k < n; k++) {
        char c = s[k];
        /* ANSI/VT escape sequences (colours, cursor moves) are consumed.  A
         * line has one colour, and the accent at its start if it wants: red,
         * grey and light blue choose them, other colours are dropped */
        if (j->esc == 1) {
            j->esc = c == '[' ? 2 : c == ']' ? 3 : 0;
            j->esc_arg = 0;
            j->csi_n = 0;
            continue;
        }
        if (j->esc == 2) {
            if ((unsigned char)c < 0x40 && j->csi_n < (int)sizeof(j->csi)) j->csi[j->csi_n++] = c;
            if (c >= '0' && c <= '9') j->esc_arg = j->esc_arg * 10 + (c - '0');
            else if ((unsigned char)c >= 0x40 && (unsigned char)c <= 0x7E) {
                j->esc = 0;
                if (screen_csi(j->csi, j->csi_n, c) && screen_enter(t)) {
                    char seq[sizeof(j->csi) + 3];
                    seq[0] = 0x1B; seq[1] = '[';
                    memcpy(seq + 2, j->csi, (size_t)j->csi_n);
                    seq[2 + j->csi_n] = c;
                    vterm_input_write(j->vt, seq, (size_t)j->csi_n + 3);
                    if (k + 1 < n) vt_write(j, s + k + 1, (size_t)(n - k - 1));
                    return;
                }
                if (c == 'm') {
                    if (j->accent && j->open_line) t->split[t->count - 1] = (UINT8)(j->col < 255 ? j->col : 255);
                    j->accent = j->esc_arg == 96;
                    j->sgr = j->esc_arg == 91 ? K_ERROR : j->esc_arg == 90 ? K_DIM : K_NORMAL;
                }
                if (c == 'G' && j->open_line) j->col = j->esc_arg > 0 ? j->esc_arg - 1 : 0;   /* column */
                if (c == 'K' && j->open_line && j->esc_arg == 0) {                              /* erase to end */
                    char *ln = t->line[t->count - 1];
                    if ((int)strlen(ln) > j->col) ln[j->col] = '\0';
                }
            }
            continue;
        }
        if (j->esc == 3) {                             /* OSC: to BEL or ESC \ */
            if (c == '\a') j->esc = 0;
            else if (c == 0x1B) j->esc = 1;
            continue;
        }
        if (c == 0x1B) { j->esc = 1; continue; }
        if ((c & 0xC0) == 0x80) continue;             /* UTF-8 continuation: one '?' per character */
        if (!j->open_line) {
            new_line(t, j->sgr, 0);
            j->col = 0;
            if (c == '\n') continue;
            j->open_line = true;
        }
        if (c == '\n') { j->open_line = false; continue; }
        if (c == '\r') { j->col = 0; continue; }
        if (c == '\b') { if (j->col) j->col--; continue; }
        int count = 1;
        if (c == '\t') { c = ' '; count = 8 - j->col % 8; }
        else if ((unsigned char)c < ' ' || (unsigned char)c >= 0x80) c = '?';
        while (count--) {
            if (j->col >= cols) {                      /* wrap */
                new_line(t, j->sgr, 0);
                j->col = 0;
            }
            line_put(t->line[t->count - 1], j->col++, c);
        }
    }
    t->scroll = 0;
}

void term_run(Term *t, const char *exe, const char *cmdline, bool sudo)
{
    Job *j = &t->job;
    memset(j, 0, sizeof(*j));
    j->con.in_mode = IN_PROCESSED | IN_LINE;
    j->run = SysStart(t->w->hwnd, exe, cmdline, sudo, term_cols(t), term_rows(t));
    if (!j->run) terr(t, "Not enough memory.");
}

static void proc_finish(Term *t)
{
    NovaSysExit e;
    SysExit(t->job.run, &e);
    screen_leave(t);
    t->job.open_line = false;
    char msg[200];
    if (e.why[0]) {
        snprintf(msg, sizeof(msg), "%s %s", e.name, e.why);
        terr(t, msg);
        if (e.report[0]) {
            snprintf(msg, sizeof(msg), "Crash report: %s", e.report);
            tprint_ex(t, K_DIM, 0, msg);
        }
    } else if (e.status) {
        snprintf(msg, sizeof(msg), "[exit code %d]", (int)e.status);
        tprint_ex(t, K_DIM, 0, msg);
    }
    job_end(t, false);
}

void term_clear(Term *t) { t->count = 0; }
void term_close(Term *t) { WmDestroyWindow(t->w); }

/* Run a typed line; @cmdline is changed.  "exit" ends the window: false */
static bool g_closed;
static bool run(Term *t, char *cmdline)
{
    char *s = cmdline;
    while (*s == ' ') s++;
    g_marked = false;
    if (!strncmp(s, "serial ", 7)) {                 /* what every Terminal shows, on the serial port too */
        bool on = !strcmp(s + 7, "on");
        if (on) SysSerialOn(true);
        tprint(t, on ? "Terminal output is copied to the serial port." : "Serial copy off.");
        done_mark();
        if (!on) SysSerialOn(false);
        return true;
    }
    command_line(t, cmdline);
    if (g_closed) return false;
    if (!t->job.run) done_mark();
    return true;
}

/* -----------------------------------------------------------------------
 * Window callbacks
 * ----------------------------------------------------------------------- */
/* The line being typed, wrapped at the window width onto rows of its own
 * after the scrollback: what comes before the typed text on its first row
 * (the prompt, or a program's unfinished line), the row it starts on and
 * how many rows it takes (the cursor's included) */
typedef struct {
    char pre[T_PATH_MAX + T_COLS + 8];
    int  pre_len, split;        /* the first `split` characters in accent */
    GdiColor fg;                /* the rest of pre's */
    int  base, rows, cols;
} EditArea;

static void edit_area(Term *t, EditArea *e)
{
    Job *j = &t->job;
    e->cols = term_cols(t);
    e->fg = T_FG;
    e->base = t->count;
    if (!j->run) {
        prompt_text(e->pre, sizeof(e->pre));
        e->pre_len = e->split = (int)strlen(e->pre);
    } else if (j->open_line && t->count) {              /* typing after a program's prompt */
        int i = --e->base;
        int n = (int)strlen(t->line[i]);
        memcpy(e->pre, t->line[i], (size_t)n);
        while (n < j->col && n < (int)sizeof(e->pre) - 1) e->pre[n++] = ' ';
        e->pre_len = n;
        e->split = t->split[i] < n ? t->split[i] : n;
        e->fg = t->kind[i] == K_ERROR ? T_ERR : t->kind[i] == K_DIM ? T_DIM : T_FG;
    } else e->pre_len = e->split = 0;
    e->pre[e->pre_len] = '\0';
    e->rows = (e->pre_len + t->in_len) / e->cols + 1;
}

/* Character @k of the edit area's text (pre, then what is typed) */
static char edit_char(Term *t, const EditArea *e, int k)
{
    return k < e->pre_len ? e->pre[k] : t->input[k - e->pre_len];
}

/* The lines on screen: the first one's index and how many fit */
static int term_total(Term *t)
{
    EditArea e;
    edit_area(t, &e);
    return e.base + e.rows;
}

static int term_first(Term *t, int *rows)
{
    GdiRect c = WmClientRect(t->w);
    int r = (c.h - 2 * T_PAD) / T_LINE_H;
    if (r < 1) r = 1;
    int first = term_total(t) - r - t->scroll;
    if (rows) *rows = r;
    return first < 0 ? 0 : first;
}

/* The text of buffer line @i as shown (a row of the line being typed) */
static void line_text(Term *t, int i, char *out, int cap)
{
    out[0] = '\0';
    EditArea e;
    edit_area(t, &e);
    if (i < e.base) {
        if (i < t->count) snprintf(out, (size_t)cap, "%s", t->line[i]);
        return;
    }
    int a = (i - e.base) * e.cols, b = a + e.cols, end = e.pre_len + t->in_len, n = 0;
    for (int k = a; k < b && k < end && n < cap - 1; k++) out[n++] = edit_char(t, &e, k);
    out[n] = '\0';
}

/* The selection in order: (l0, c0) up to (l1, c1), the end excluded */
static bool sel_ordered(Term *t, int *l0, int *c0, int *l1, int *c1)
{
    if (!t->has_sel) return false;
    bool fwd = t->sel_l0 < t->sel_l1 || (t->sel_l0 == t->sel_l1 && t->sel_c0 <= t->sel_c1);
    *l0 = fwd ? t->sel_l0 : t->sel_l1; *c0 = fwd ? t->sel_c0 : t->sel_c1;
    *l1 = fwd ? t->sel_l1 : t->sel_l0; *c1 = fwd ? t->sel_c1 : t->sel_c0;
    return *l0 != *l1 || *c0 != *c1;
}

/* Put the selected text on the clipboard (lines end with CR LF) */
static bool copy_selection(Term *t)
{
    int l0, c0, l1, c1;
    if (!sel_ordered(t, &l0, &c0, &l1, &c1)) return false;
    int cap = (l1 - l0 + 1) * (T_COLS + T_PATH_MAX + 4) + 1;
    char *buf = malloc((size_t)cap);
    if (!buf) return false;
    int o = 0;
    char line[T_COLS + T_PATH_MAX + 8];
    for (int i = l0; i <= l1; i++) {
        line_text(t, i, line, sizeof(line));
        int n = (int)strlen(line);
        int a = i == l0 ? c0 : 0, b = i == l1 ? c1 : n;
        if (a > n) a = n;
        if (b > n) b = n;
        if (b > a) { memcpy(buf + o, line + a, (size_t)(b - a)); o += b - a; }
        if (i < l1) { buf[o++] = '\r'; buf[o++] = '\n'; }
    }
    UiClipSetText(buf, (UINT32)o);
    free(buf);
    return true;
}

static void term_key(WND *w, const KeyEvent *k);

static bool g_pasting;
/* Paste: the text goes through the keyboard path (a line end is Enter) */
static void paste(Term *t)
{
    UINT32 len;
    char *s = UiClipGetText(&len);
    if (!s) return;
    WND *w = t->w;
    g_pasting = true;
    for (UINT32 i = 0; i < len && !g_closed; i++) {        /* ("exit" closes the window) */
        char c = s[i];
        if (c == '\r') continue;
        if (c == '\t') c = ' ';
        if (c != '\n' && (c < ' ' || c > '~')) continue;
        KeyEvent k;
        memset(&k, 0, sizeof(k));
        k.pressed = true;
        k.ch = c;
        k.wch = (UINT8)c;
        term_key(w, &k);
    }
    g_pasting = false;
    UiFree(s);
}

static void term_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    Term *t = w->user;
    if (msg == WM_MOUSE_RUP) {                     /* right click: paste (or copy a selection) */
        if (t->has_sel && copy_selection(t)) t->has_sel = false;
        else paste(t);
        return;
    }
    if (msg == WM_MOUSE_WHEEL) {
        t->scroll += WmWheelDelta() * 3;
        if (t->scroll > t->count) t->scroll = t->count;
        if (t->scroll < 0) t->scroll = 0;
        return;
    }
    int cell = GdiMonoCellW256();
    int line = term_first(t, NULL) + (y - T_PAD) / T_LINE_H;
    int col = ((x - T_PAD) * 256 + cell / 2) / cell;
    if (line < 0) line = 0;
    if (line >= term_total(t)) line = term_total(t) - 1;
    if (col < 0) col = 0;
    if (msg == WM_MOUSE_DOWN) {
        t->selecting = true;
        t->has_sel = true;
        t->sel_l0 = t->sel_l1 = line;
        t->sel_c0 = t->sel_c1 = col;
    } else if (msg == WM_MOUSE_MOVE && t->selecting) {
        t->sel_l1 = line;
        t->sel_c1 = col;
    } else if (msg == WM_MOUSE_UP) {
        t->selecting = false;
        int a, b, c, d;
        if (!sel_ordered(t, &a, &b, &c, &d)) t->has_sel = false;
    } else if (msg == WM_MOUSE_DBLCLK) {           /* a word */
        char text[T_COLS + T_PATH_MAX + 8];
        line_text(t, line, text, sizeof(text));
        int n = (int)strlen(text), a = col < n ? col : n, b = a;
        while (a > 0 && text[a - 1] != ' ') a--;
        while (b < n && text[b] != ' ') b++;
        t->has_sel = b > a;
        t->sel_l0 = t->sel_l1 = line;
        t->sel_c0 = a;
        t->sel_c1 = b;
    }
}

/* libvterm's colours as the desktop's (the defaults are the Terminal's) */
static GdiColor vt_color(VTermScreen *vs, VTermColor col, bool fg)
{
    if (fg && VTERM_COLOR_IS_DEFAULT_FG(&col)) return T_FG;
    if (!fg && VTERM_COLOR_IS_DEFAULT_BG(&col)) return T_BG;
    vterm_screen_convert_color_to_rgb(vs, &col);
    return GDI_C(col.rgb.red, col.rgb.green, col.rgb.blue);
}

/* Screen mode: the emulator's cells, runs of one colour at a time */
static void paint_screen(Term *t, GdiRect c)
{
    Job *j = &t->job;
    int cell = GdiMonoCellW256();
    int x0 = c.x + T_PAD, y = c.y + T_PAD;
    VTermPos cur;
    vterm_state_get_cursorpos(vterm_obtain_state(j->vt), &cur);
    for (int r = 0; r < j->vt_rows; r++, y += T_LINE_H) {
        char run[T_COLS + 1];
        int n = 0, run_col = 0;
        GdiColor run_fg = T_FG;
        VTermPos pos = { .row = r };
        for (pos.col = 0; pos.col <= j->vt_cols; pos.col++) {
            VTermScreenCell cl;
            bool end = pos.col == j->vt_cols || !vterm_screen_get_cell(j->vs, pos, &cl);
            GdiColor fg = T_FG, bg = T_BG;
            if (!end) {
                fg = vt_color(j->vs, cl.fg, true);
                bg = vt_color(j->vs, cl.bg, false);
                if (cl.attrs.reverse) { GdiColor x = fg; fg = bg; bg = x; }
                if (bg != T_BG) {
                    int w = cl.width > 1 ? cl.width : 1;
                    int px = x0 + (pos.col * cell) / 256;
                    GdiFillRect(RECT(px, y, x0 + ((pos.col + w) * cell) / 256 - px, T_LINE_H), bg);
                }
            }
            if (n && (end || fg != run_fg)) {
                GdiTextMonoN(x0 + (run_col * cell) / 256, y, run, n, run_fg);
                n = 0;
            }
            if (end) break;
            if (cl.width == 0) continue;
            if (!n) { run_col = pos.col; run_fg = fg; }
            run[n++] = cell_char(cl.chars[0]);
            if (cl.width > 1) run[n++] = ' ';
        }
    }
    if (t->in_len && !raw_keys(j)) {   /* a line being typed, wrapped */
        for (int k = 0; k < t->in_len && cur.row < j->vt_rows;) {
            if (cur.col >= j->vt_cols) { cur.col = 0; cur.row++; continue; }
            int n = j->vt_cols - cur.col;
            if (n > t->in_len - k) n = t->in_len - k;
            GdiTextMonoN(x0 + (cur.col * cell) / 256, c.y + T_PAD + cur.row * T_LINE_H, t->input + k, n, T_FG);
            cur.col += n;
            k += n;
        }
        if (cur.col >= j->vt_cols && cur.row + 1 < j->vt_rows) { cur.col = 0; cur.row++; }
    }
    if (j->vt_cursor && t->w->active && cur.row < j->vt_rows && cur.col < j->vt_cols) {
        int height = (15 * (int)(j->con.cursor & 0xFF) + 99) / 100;
        GdiAlphaFill(RECT(x0 + (cur.col * cell) / 256, c.y + T_PAD + cur.row * T_LINE_H + 16 - height,
                         cell / 256, height), T_FG, 170);
    }
}

/* Row @r of the edit area at (x, y): pre's part in its colours, then the
 * typed text, and the cursor */
static void paint_edit_row(Term *t, const EditArea *e, int r, int x, int y)
{
    int cell = GdiMonoCellW256();
    int a = r * e->cols, b = a + e->cols, end = e->pre_len + t->in_len;
    if (b > end) b = end;
    for (int k = a; k < b;) {                       /* runs of one colour */
        int stop = k < e->split ? e->split : k < e->pre_len ? e->pre_len : b;
        if (stop > b) stop = b;
        GdiColor fg = k < e->split ? T_PROMPT : k < e->pre_len ? e->fg : T_FG;
        const char *src = k < e->pre_len ? e->pre + k : t->input + (k - e->pre_len);
        GdiTextMonoN(x + ((k - a) * cell) / 256, y, src, stop - k, fg);
        k = stop;
    }
    if (end / e->cols == r && t->w->active)
        GdiAlphaFill(RECT(x + ((end % e->cols) * cell) / 256, y + 1, cell / 256, 15), T_FG, 170);
}

static void term_paint(WND *w)
{
    Term *t = w->user;
    GdiRect c = WmClientRect(w);
    if (t->job.vt) { paint_screen(t, c); return; }
    int cell = GdiMonoCellW256();
    int rows = (c.h - 2 * T_PAD) / T_LINE_H;
    if (rows < 1) rows = 1;
    /* + the line being typed: the prompt's, or a running program's, on its
     * own rows or after its open line */
    EditArea e;
    edit_area(t, &e);
    int total = e.base + e.rows;
    int first = total - rows - t->scroll;
    if (first < 0) first = 0;
    int x = c.x + T_PAD, y = c.y + T_PAD;

    int s0, sc0, s1, sc1;
    bool sel = sel_ordered(t, &s0, &sc0, &s1, &sc1);
    for (int i = first; i < total && i < first + rows; i++, y += T_LINE_H) {
        if (sel && i >= s0 && i <= s1) {           /* the selected cells */
            int a = i == s0 ? sc0 : 0, b = i == s1 ? sc1 : T_COLS;
            char text[T_COLS + T_PATH_MAX + 8];
            line_text(t, i, text, sizeof(text));
            int n = (int)strlen(text);
            if (i != s1 || b > n) b = n + (i != s1 ? 1 : 0);
            if (b > a) GdiAlphaFill(RECT(x + (a * cell) / 256, y, ((b - a) * cell) / 256, T_LINE_H), T_PROMPT, 90);
        }
        if (i >= e.base) {
            paint_edit_row(t, &e, i - e.base, x, y);
            continue;
        }
        const char *l = t->line[i];
        int sp = t->split[i];
        int n = (int)strlen(l);
        GdiColor fg = t->kind[i] == K_ERROR ? T_ERR : t->kind[i] == K_DIM ? T_DIM : T_FG;
        if (sp > n) sp = n;
        if (sp) GdiTextMonoN(x, y, l, sp, T_PROMPT);
        GdiTextMonoN(x + (sp * cell) / 256, y, l + sp, n - sp, fg);
    }
    if (t->scroll)
        GdiTextT(c.x + c.w - 120, c.y + 6, "(scrolled back)", T_DIM);
}

static void remember(Term *t, const char *cmd)
{
    if (!*cmd) return;
    if (t->hist_n == T_HIST) {
        free(t->hist[0]);
        memmove(t->hist, t->hist + 1, sizeof(t->hist[0]) * (T_HIST - 1));
        t->hist_n--;
    }
    char *h = strdup(cmd);
    if (h) t->hist[t->hist_n++] = h;
}

/* Raw input: a key press as an input record (the character it types, as
 * user32 would make it), or with ENABLE_VIRTUAL_TERMINAL_INPUT as the
 * characters of its xterm sequence */
static void send_key(Term *t, const KeyEvent *k)
{
    SysJob *run = t->job.run;
    UINT32 vk = g_pasting ? 0 : WmKeyCode();
    if (vk == 0x10 || vk == 0x11 || vk == 0x12 || vk == 0x14) return;   /* modifiers alone */
    if (!vk && !k->wch) return;                         /* (pasted text has characters only) */
    UINT32 ch = k->wch;                                 /* (in the user's layout: ä, é...) */
    if (ch == '\n') ch = '\r';
    if (vk == 0x1B) ch = 0x1B;
    if (vk == 0x08) ch = 0x08;
    if (k->ctrl && !k->alt) {                           /* Ctrl+letter: control characters */
        if (vk >= 'A' && vk <= 'Z') ch = vk - 'A' + 1;
        else if (vk == 0xDB) ch = 0x1B; else if (vk == 0xDD) ch = 0x1D; else if (vk == 0xDC) ch = 0x1C;
        else if (vk == 0x20 || vk == '2') ch = 0;
        else if (ch != '\r' && ch != 8 && ch != 9 && ch != 0x1B) ch = 0;
    }
    UINT32 ctrl = (k->shift ? SYS_SHIFT : 0) | (k->ctrl ? SYS_CTRL : 0) | (k->alt ? SYS_ALT : 0) |
                  (k->extended ? SYS_ENHANCED : 0);
    if (!(t->job.con.in_mode & IN_VT)) {
        SysKey(run, vk, k->scancode, ch, ctrl);
        return;
    }
    const char *seq = NULL;
    char buf[16];
    int mod = 1 + (k->shift ? 1 : 0) + (k->alt ? 2 : 0) + (k->ctrl ? 4 : 0);
    static const char arrows[] = { 0x26, 'A', 0x28, 'B', 0x27, 'C', 0x25, 'D', 0x24, 'H', 0x23, 'F', 0 };
    for (int i = 0; arrows[i]; i += 2)
        if ((UINT8)arrows[i] == vk) {
            if (mod > 1) snprintf(buf, sizeof(buf), "\x1b[1;%d%c", mod, arrows[i + 1]);
            else snprintf(buf, sizeof(buf), "\x1b[%c", arrows[i + 1]);
            seq = buf;
        }
    static const UINT8 tilde[] = { 0x2D, 2, 0x2E, 3, 0x21, 5, 0x22, 6, 0x74, 15, 0x75, 17, 0x76, 18,
                                   0x77, 19, 0x78, 20, 0x79, 21, 0x7A, 23, 0x7B, 24, 0 };
    for (int i = 0; tilde[i]; i += 2)
        if (tilde[i] == vk) {
            if (mod > 1) snprintf(buf, sizeof(buf), "\x1b[%d;%d~", tilde[i + 1], mod);
            else snprintf(buf, sizeof(buf), "\x1b[%d~", tilde[i + 1]);
            seq = buf;
        }
    if (vk >= 0x70 && vk <= 0x73) {                     /* F1-F4 */
        if (mod > 1) snprintf(buf, sizeof(buf), "\x1b[1;%d%c", mod, 'P' + (int)(vk - 0x70));
        else snprintf(buf, sizeof(buf), "\x1bO%c", 'P' + (int)(vk - 0x70));
        seq = buf;
    }
    if (vk == 0x09 && k->shift) seq = "\x1b[Z";
    if (seq) {
        SysText(run, seq, (int)strlen(seq));
        return;
    }
    if (!ch) return;
    if (k->alt && !k->ctrl) SysKey(run, 0, 0, 0x1B, 0);   /* Alt+x: ESC x */
    SysKey(run, vk, k->scancode, ch, ctrl);
}

static void term_key(WND *w, const KeyEvent *k)
{
    Term *t = w->user;
    /* Ctrl+Shift+C copies; Ctrl+C copies too while something is selected
     * (else it interrupts); Ctrl+V / Ctrl+Shift+V / Shift+Insert paste */
    if (k->ctrl && (k->ch == 'c' || k->ch == 'C') && (k->shift || t->has_sel)) {
        if (copy_selection(t)) t->has_sel = false;
        return;
    }
    if ((k->ctrl && (k->ch == 'v' || k->ch == 'V')) ||
        (k->shift && k->extended && k->scancode == KEY_INSERT)) { t->has_sel = false; paste(t); return; }
    if (k->ch || (k->extended && k->scancode != KEY_PGUP && k->scancode != KEY_PGDN)) t->has_sel = false;
    if (t->job.run) {                         /* keyboard goes to the program */
        Job *j = &t->job;
        bool started = SysState(j->run, NULL) != SYS_STARTING;
        if (started) SysModes(j->run, &j->con);
        bool ctrl_c = k->ctrl && (k->ch == 'c' || k->ch == 'C');
        if (started && raw_keys(j) && !(ctrl_c && (j->con.in_mode & IN_PROCESSED))) {
            send_key(t, k);                   /* raw: every key as it is pressed */
            return;
        }
        if (k->ctrl && k->ch == 'c') {
            proc_output(t, "^C\n", 3);
            if (started) SysInterrupt(j->run);     /* it and what it started (cmd.exe's programs) */
            else job_end(t, true);                 /* still starting: give up on it */
            return;
        }
        if (k->ctrl && k->ch == 'z') { proc_output(t, "^Z\n", 3); SysEof(j->run); return; }
        if (k->extended) {
            int page = (WmClientRect(w).h - 2 * T_PAD) / T_LINE_H - 1;
            if (k->scancode == KEY_PGUP) { t->scroll += page; if (t->scroll > t->count) t->scroll = t->count; }
            if (k->scancode == KEY_PGDN) { t->scroll -= page; if (t->scroll < 0) t->scroll = 0; }
            return;
        }
        if (k->ch == '\b') { if (t->in_len) t->input[--t->in_len] = '\0'; return; }
        if (k->ch == '\n') {
            proc_output(t, t->input, t->in_len);       /* echo */
            proc_output(t, "\n", 1);
            t->input[t->in_len] = '\n';
            SysText(j->run, t->input, t->in_len + 1);
            t->in_len = 0; t->input[0] = '\0';
            return;
        }
        if (k->ch >= ' ' && k->ch <= '~' && t->in_len < T_INPUT_MAX) {
            t->input[t->in_len++] = k->ch;
            t->input[t->in_len] = '\0';
            t->scroll = 0;
        }
        return;
    }
    if (k->ctrl && k->ch == 'l') { t->count = 0; return; }
    if (k->ctrl && k->ch == 'c') {
        echo_line(t, t->input, "^C");
        t->in_len = 0; t->input[0] = '\0';
        return;
    }
    if (k->extended) {
        int page = (WmClientRect(w).h - 2 * T_PAD) / T_LINE_H - 1;
        if (k->scancode == KEY_PGUP) { t->scroll += page; if (t->scroll > t->count) t->scroll = t->count; }
        if (k->scancode == KEY_PGDN) { t->scroll -= page; if (t->scroll < 0) t->scroll = 0; }
        if ((k->scancode == KEY_UP || k->scancode == KEY_DOWN) && t->hist_n) {
            t->hist_pos += (k->scancode == KEY_UP) ? -1 : 1;
            if (t->hist_pos < 0) t->hist_pos = 0;
            if (t->hist_pos >= t->hist_n) { t->hist_pos = t->hist_n; t->in_len = 0; t->input[0] = '\0'; return; }
            strncpy(t->input, t->hist[t->hist_pos], T_INPUT_MAX);
            t->input[T_INPUT_MAX] = '\0';
            t->in_len = (int)strlen(t->input);
        }
        return;
    }
    if (k->scancode == KEY_ESC) { t->in_len = 0; t->input[0] = '\0'; return; }
    if (k->ch == '\b') { if (t->in_len) t->input[--t->in_len] = '\0'; return; }
    if (k->ch == '\n') {
        echo_line(t, t->input, "");
        char *cmd = strdup(t->input);
        if (!cmd) { terr(t, "Not enough memory."); return; }
        remember(t, cmd);
        t->hist_pos = t->hist_n;
        t->in_len = 0; t->input[0] = '\0';
        run(t, cmd);               /* may destroy the window: nothing after but freeing the copy */
        free(cmd);
        return;
    }
    if (k->ch >= ' ' && k->ch <= '~' && t->in_len < T_INPUT_MAX) {
        t->input[t->in_len++] = k->ch;
        t->input[t->in_len] = '\0';
        t->scroll = 0;
    }
}

static void on_close(WND *w)
{
    Term *t = w->user;
    g_closed = true;
    job_end(t, true);
    for (int i = 0; i < t->hist_n; i++) free(t->hist[i]);
    free(t);
    w->user = NULL;
}

int main(void)
{
    char title[256];
    Term *t = calloc(1, sizeof(*t));
    /* (25 rows from the start: a program that measured the screen first and
     * then drew on it saw it grow in between, screen_min_size) */
    WND *w = t ? WmOpen("Terminal", 760, 25 * T_LINE_H + 2 * T_PAD, T_BG) : NULL;
    if (!w) return 1;
    t->w        = w;
    w->user     = t;
    w->on_paint = term_paint;
    w->on_key   = term_key;
    w->on_mouse = term_mouse;
    w->rbutton  = true;                         /* right click pastes */
    w->alt_keys = true;                         /* (a program's) */
    w->on_close = on_close;
    w->on_tick  = term_tick;
    t->job.run = SysAdopt(w->hwnd, term_cols(t), term_rows(t), title, sizeof(title));
    if (t->job.run) {
        t->job.adopted = true;
        SysModes(t->job.run, &t->job.con);
        if (title[0]) WmSetTitle(w, title);
        WmShow(w);
        return WmRun();
    }
    char ver[64], number[32];
    SysVersion(number, sizeof(number));
    snprintf(ver, sizeof(ver), "NovaOS Terminal [Version %s]", number);
    tprint_ex(t, K_DIM, 0, ver);
    tprint_ex(t, K_DIM, 0, "Type 'help' to see what you can do.");
    tprint(t, "");
    WmShow(w);
    UiLog("[TERMINAL] Open");
    char *line = SysRunArg();
    if (line && *line) {
        if (strlen(line) > T_INPUT_MAX) line[T_INPUT_MAX] = '\0';
        echo_line(t, line, "");                 /* after the prompt, as if typed */
        remember(t, line);
        t->hist_pos = t->hist_n;
        if (!run(t, line)) return 0;            /* ("exit") */
    }
    free(line);
    return WmRun();
}
