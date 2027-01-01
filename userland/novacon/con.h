/*
 * con.h — novacon.dll's parts: what goes between the kernel and the
 * terminal (host.c), a console's screen buffers (screen.c) and its keys
 * (keys.c).  The last two are plain C, tested on the build machine
 * (tests/host/console_screen.c).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "../include/novacon.h"
#include "../include/novaconhost.h"

#define CON_SCREENS 9                           /* the first, seven more, and a closed one still shown */

/* What the calls on a screen buffer carry (winbase2.h) */
typedef struct {
    uint16_t ch, attr;
} ConCell;

typedef struct {
    int16_t cols, rows, cursor_x, cursor_y;
    uint16_t attributes;
    int16_t window_left, window_top, window_right, window_bottom;
    int16_t max_cols, max_rows;
} ConInfo;

typedef struct {
    int16_t x, y, width, height;
    int16_t left, top, right, bottom;
    int16_t dest_x, dest_y;
    uint32_t count;
    uint16_t value, attributes;
    int16_t clip_left, clip_top, clip_right, clip_bottom;
    uint32_t flags;
} ConRequest;
_Static_assert(sizeof(ConRequest) == 40 && sizeof(ConInfo) == 22, "console syscall wire layout");

/* A screen buffer's cells.  libvterm's parser and state (the emulator the
 * Terminal uses) interpret what programs write and edit the cells through
 * the callbacks in screen.c, so the cells match what the Terminal or a
 * pseudo console's host draws from the same output. */
typedef struct {
    ConCell *cells;                     /* NULL: not in use */
    ConCell *main_cells;                /* the main screen's cells while the alternate screen is up */
    uint32_t id;
    uint16_t cols, rows, cursor_x, cursor_y, attr;
    struct VTerm *vt;
    char     pend[4];                   /* an unfinished UTF-8 character */
    uint8_t  pend_n;
    ConHost *con;
    bool     sized;                     /* SetConsoleScreenBufferSize chose its size */
    bool     closed;                    /* its last handle is gone, and it is still the active one */
} ConScreen;

struct ConHost {
    uint16_t   cols, rows;              /* the terminal's size in cells */
    uint32_t   out_mode;                /* the output mode of what is being drawn */
    uint32_t   cursor;                  /* low byte: size 1..100, bit 8: visible */
    bool       crlf, out_cr;            /* out_cr: the last byte written out was CR */
    ConScreen  screen[CON_SCREENS], *active;
    char       vt_in[32];               /* an unfinished key sequence */
    uint8_t    vt_in_n;
    bool       vt_in_cr;                /* (its last byte was CR: a LF after it is not another Enter) */
};

/* -- screen.c -- */
bool     ConScreensNew(ConHost *h);                     /* (cols and rows set) */
void     ConScreensFree(ConHost *h);
void     ConScreenText(ConHost *h, uint32_t id, const char *data, int len);
void     ConEcho(ConHost *h, const char *data, int len);       /* on the active screen */
/* NtNovaConsole's @op: an NTSTATUS.  @data: a ConRequest or ConInfo, and cells */
uint32_t ConScreenCall(ConHost *h, uint32_t id, uint32_t op, uint32_t value, void *data, uint32_t len, uint32_t *result);
void     ConScreenClosed(ConHost *h, uint32_t id);
void     ConScreenResized(ConHost *h, bool redraw);     /* to cols and rows */

/* -- keys.c -- */
void     ConKeys(ConHost *h, const char *data, int len);

/* -- host.c: for the other two -- */
void     ConPut(ConHost *h, const char *data, int len);        /* to the terminal */
uint32_t ConInputMode(ConHost *h);
bool     ConRubout(ConHost *h);                         /* the last key on the line taken back */
void     ConKey(ConHost *h, uint16_t vk, uint16_t ch, uint32_t ctrl);   /* pressed and released (@ch: its character or 0) */
