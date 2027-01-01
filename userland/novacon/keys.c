/*
 * keys.c — what a pseudo console's host writes, as keys
 *
 * It writes them as a terminal sends them: characters, control characters
 * and VT sequences for the keys without one (arrows, Home, F1...;
 * win32-input-mode records too).  As conhost does, the console turns them
 * into key records, and while the program reads lines with echo it echoes
 * what is typed and edits the line (Backspace; Ctrl+C drops it).
 */
#include <stddef.h>
#include "con.h"

/* dwControlKeyState, and the console's input modes */
#define CON_LEFT_ALT     0x0002
#define CON_LEFT_CTRL    0x0008
#define CON_SHIFT        0x0010
#define CON_ENHANCED_KEY 0x0100
#define CON_ENABLE_PROCESSED_INPUT 0x0001
#define CON_ENABLE_LINE_INPUT      0x0002
#define CON_ENABLE_ECHO_INPUT      0x0004

static uint16_t char_vk(uint32_t ch)
{
    if (ch == '\r') return 0x0D;
    if (ch == 8) return 0x08;
    if (ch == 9) return 0x09;
    if (ch == 0x1B) return 0x1B;
    if (ch >= 'a' && ch <= 'z') return (uint16_t)(ch - 32);
    if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == ' ') return (uint16_t)ch;
    return 0;
}

/* A key pressed and released (@ch: its character or 0) */
static void pseudo_press(ConHost *h, uint16_t vk, uint16_t ch, uint32_t ctrl)
{
    uint32_t mode = ConInputMode(h);
    bool line = mode & CON_ENABLE_LINE_INPUT, echo = line && (mode & CON_ENABLE_ECHO_INPUT);
    if (line && ch == 8) {
        if (ConRubout(h) && echo) ConEcho(h, "\b \b", 3);
        return;
    }
    if (line && ch == 3 && (mode & CON_ENABLE_PROCESSED_INPUT)) {   /* Ctrl+C: the line is dropped */
        while (ConRubout(h)) {}
        if (echo) ConEcho(h, "^C\n", 3);
        ch = '\r';
        vk = 0x0D;
        ctrl = 0;
    }
    ConKey(h, vk, ch, ctrl);
    if (!echo || !ch) return;
    if (ch == '\r') { ConEcho(h, "\n", 1); return; }
    if (ch < ' ' && ch != '\t') return;
    char u[3];
    int n = 0;
    if (ch < 0x80) u[n++] = (char)ch;
    else if (ch < 0x800) { u[n++] = (char)(0xC0 | ch >> 6); u[n++] = (char)(0x80 | (ch & 0x3F)); }
    else { u[n++] = (char)(0xE0 | ch >> 12); u[n++] = (char)(0x80 | ((ch >> 6) & 0x3F)); u[n++] = (char)(0x80 | (ch & 0x3F)); }
    ConEcho(h, u, n);
}

/* A character the host sent (a control character: its Ctrl+key) */
static void pseudo_char(ConHost *h, uint32_t ch, uint32_t ctrl)
{
    if (ch >= 0x10000) ch = '?';
    if (ch == 0x7F || ch == 8) { pseudo_press(h, 0x08, 8, ctrl); return; }
    if (ch == '\r' || ch == '\t' || ch == 0x1B) { pseudo_press(h, char_vk(ch), (uint16_t)ch, ctrl); return; }
    if (ch == 0) { pseudo_press(h, ' ', 0, ctrl | CON_LEFT_CTRL); return; }      /* Ctrl+Space */
    if (ch < 0x20) {
        uint16_t vk = ch <= 26 ? (uint16_t)('A' + ch - 1) : (uint16_t)0;
        pseudo_press(h, vk, (uint16_t)ch, ctrl | CON_LEFT_CTRL);
        return;
    }
    if (ch >= 'A' && ch <= 'Z') ctrl |= CON_SHIFT;
    pseudo_press(h, char_vk(ch), (uint16_t)ch, ctrl);
}

/* A complete escape sequence in vt_in */
static void pseudo_sequence(ConHost *h)
{
    const char *q = h->vt_in;
    int n = h->vt_in_n;
    if (n == 2 && q[1] != '[' && q[1] != 'O') {         /* ESC + a character: Alt+it */
        pseudo_char(h, (uint8_t)q[1], CON_LEFT_ALT);
        return;
    }
    uint32_t p[8] = { 0 };
    int np = 0;
    bool any = false;
    for (int i = 2; i < n - 1; i++) {
        if (q[i] >= '0' && q[i] <= '9') { if (np < 8) p[np] = p[np] * 10 + (uint32_t)(q[i] - '0'); any = true; }
        else if (q[i] == ';') { if (np < 8) np++; any = true; }
        else return;                                    /* (private sequences: none sent as keys) */
    }
    if (any && np < 8) np++;
    char f = q[n - 1];
    if (q[1] == '[' && f == '_') {                      /* win32-input-mode: Vk;Sc;Uc;Kd;Cs;Rc */
        uint32_t repeat = np >= 6 && p[5] ? p[5] : 1;
        if (!p[3]) return;                              /* (the release comes with each press) */
        for (uint32_t r = 0; r < repeat && r < 64; r++) {
            if (p[2] == 8 || p[2] == 3 || p[2] == '\r') pseudo_char(h, p[2], 0);
            else pseudo_press(h, (uint16_t)p[0], (uint16_t)p[2], p[4]);
        }
        return;
    }
    uint32_t mod = np >= 2 && p[1] >= 2 ? p[1] - 1 : 0, ctrl = CON_ENHANCED_KEY;
    if (mod & 1) ctrl |= CON_SHIFT;
    if (mod & 2) ctrl |= CON_LEFT_ALT;
    if (mod & 4) ctrl |= CON_LEFT_CTRL;
    uint16_t vk = 0;
    switch (f) {
    case 'A': vk = 0x26; break;                         /* up */
    case 'B': vk = 0x28; break;                         /* down */
    case 'C': vk = 0x27; break;                         /* right */
    case 'D': vk = 0x25; break;                         /* left */
    case 'H': vk = 0x24; break;                         /* Home */
    case 'F': vk = 0x23; break;                         /* End */
    case 'Z': vk = 0x09; ctrl = CON_SHIFT; break;       /* Shift+Tab */
    case 'P': case 'Q': case 'R': case 'S':             /* F1-F4 (SS3, or CSI with modifiers) */
        if (q[1] == 'O' || np >= 2) { vk = (uint16_t)(0x70 + f - 'P'); ctrl &= ~(uint32_t)CON_ENHANCED_KEY; }
        break;
    case '~': {
        static const uint8_t tilde[25] = { 0, 0x24, 0x2D, 0x2E, 0x23, 0x21, 0x22, 0x24, 0x23, 0, 0,
                                         0x70, 0x71, 0x72, 0x73, 0x74, 0, 0x75, 0x76, 0x77, 0x78, 0x79, 0, 0x7A, 0x7B };
        if (np && p[0] < 25) vk = tilde[p[0]];
        if (vk >= 0x70) ctrl &= ~(uint32_t)CON_ENHANCED_KEY;
        break;
    }
    default: break;                                     /* (focus, cursor reports...: not keys) */
    }
    if (q[1] == 'O' && f != 'P' && f != 'Q' && f != 'R' && f != 'S' && vk == 0) return;
    if (vk == 0x09) { pseudo_press(h, vk, 9, ctrl); return; }
    if (vk) pseudo_press(h, vk, 0, ctrl);
}

static bool pseudo_sequence_done(const ConHost *h)
{
    const char *q = h->vt_in;
    int n = h->vt_in_n;
    if (n < 2) return false;
    if (q[1] == 'O') return n >= 3;
    if (q[1] != '[') return true;
    return n >= 3 && (uint8_t)q[n - 1] >= 0x40 && (uint8_t)q[n - 1] <= 0x7E;
}

void ConKeys(ConHost *h, const char *data, int len)
{
    for (int i = 0; i < len; i++) {
        uint8_t b = (uint8_t)data[i];
        bool cr = h->vt_in_cr;
        h->vt_in_cr = false;
        if (h->vt_in_n) {
            if (b == 0x1B && h->vt_in_n == 1) { pseudo_char(h, 0x1B, 0); continue; }   /* Esc, then another */
            if (h->vt_in_n < sizeof(h->vt_in)) h->vt_in[h->vt_in_n++] = (char)b;
            if (pseudo_sequence_done(h)) {
                pseudo_sequence(h);
                h->vt_in_n = 0;
            } else if (h->vt_in_n == sizeof(h->vt_in)) {
                h->vt_in_n = 0;                         /* (too long to be a key) */
            }
            continue;
        }
        if (b == 0x1B) { h->vt_in[0] = (char)b; h->vt_in_n = 1; continue; }
        if (b == '\n') {
            if (!cr) pseudo_char(h, '\r', 0);
            continue;
        }
        uint32_t ch = b;
        if (b >= 0xC0) {                                /* UTF-8 */
            int k = b >= 0xF0 ? 3 : b >= 0xE0 ? 2 : 1;
            ch &= 0x3F >> k;
            for (int j = 0; j < k && i + 1 < len; j++) ch = ch << 6 | ((uint8_t)data[++i] & 0x3F);
        }
        pseudo_char(h, ch, 0);
        h->vt_in_cr = b == '\r';
    }
    if (h->vt_in_n == 1) {                              /* a lone Esc at the end of a write: the Esc key */
        h->vt_in_n = 0;
        pseudo_char(h, 0x1B, 0);
    }
}

