/*
 * novacon.h — NtNovaConsole's calls (kernel/um/um_syscall.c): a console,
 * for the programs on it and for its host, the program that shows it, on
 * the handle CON_PSEUDO_CREATE gives
 *
 * The kernel passes on what programs write and ask, and the keys; the
 * console's screen buffers are kept by its host, in novacon.dll
 * (novaconhost.h), which makes the CON_SERVE_* calls.  The CON_HOST_* are
 * NovaOS's own Terminal's (programs/novaterminal/sys.c): it edits the line
 * itself, so it asks which modes a program has set and queues input
 * records, and closing its window ends the programs in it.
 *
 * Everything here is plain C (no windows.h): the kernel includes it too.
 */
#pragma once

/* On a program's console handle (kernel32's console functions) */
enum {
    CON_GET_MODE, CON_SET_MODE, CON_READ_INPUT, CON_PEEK_INPUT, CON_WRITE_INPUT,
    CON_COUNT_INPUT, CON_FLUSH_INPUT, CON_GET_SIZE, CON_PROCESS_LIST,
    /* ... on a screen buffer, which the console's host answers; what they
     * carry is in winbase2.h (NOVA_CONSOLE_SCREEN_REQUEST, _INFO) */
    CON_SET_CURSOR, CON_GET_CURSOR_INFO, CON_SET_CURSOR_INFO,
    CON_SCREEN_INFO, CON_SCREEN_SET_ATTR, CON_SCREEN_SET_CURSOR, CON_SCREEN_FILL_CHAR,
    CON_SCREEN_FILL_ATTR, CON_SCREEN_READ_TEXT, CON_SCREEN_READ_ATTR, CON_SCREEN_WRITE_CELLS,
    CON_SCREEN_READ_CELLS, CON_SCREEN_SCROLL, CON_SCREEN_SET_SIZE, CON_SCREEN_CREATE, CON_SCREEN_ACTIVATE,
};

/* On the host's handle */
enum {
    CON_PSEUDO_CREATE = 32,    /* no handle; buf -> the handle (32 bits), len = columns | rows << 16 */
    CON_SERVE_NEXT,            /* buf -> a NovaConAsk and its data, at most len bytes; res: how many it takes (more than
                                * len: none was copied but the NovaConAsk).  The handle is signaled while one waits */
    CON_SERVE_ANSWER,          /* buf, len: a NovaConAnswer, and the call's data as it is now */
    CON_SERVE_RUBOUT,          /* the last key typed on the unfinished line taken back; res: 1, or 0 if there was none */
    CON_SERVE_MODE,            /* res: the input mode */
    CON_PSEUDO_EOF,            /* the next read is the end of the input; len 1: the output ends too */
    CON_HOST_INFO,             /* buf -> NovaConInfo.  From here on the caller shows this console: its programs are
                                * in the foreground while its window is, and end if it does without CON_HOST_LEAVE */
    CON_HOST_RESIZE,           /* len = columns | rows << 16 */
    CON_HOST_KEYS,             /* buf: len INPUT_RECORDs for the programs, not echoed; res: how many fitted */
    CON_HOST_KILL,             /* ends every program on it with exit code len */
    CON_HOST_LEAVE,            /* the caller shows it no more: what still runs on it goes on, unseen */
};

/* What a program wrote, or a call on a screen buffer that waits for the
 * host's answer (NtNovaConsole's CON_SET_CURSOR... and CON_SCREEN_*), in the
 * order they came */
enum { CON_ASK_NONE, CON_ASK_TEXT, CON_ASK_CLOSED, CON_ASK_END };     /* closed: @screen's last handle; end: of the console */
typedef struct {
    unsigned int op, screen, len;            /* CON_ASK_*, or the call's; the screen buffer (0: the first); data bytes */
    unsigned int value, seq, out_mode;       /* a call's value and number; the output mode */
} NovaConAsk;

typedef struct {
    unsigned int seq, status, result;        /* status: an NTSTATUS */
} NovaConAnswer;

typedef struct {
    unsigned int in_mode, out_mode;          /* SetConsoleMode's */
    unsigned int cursor;                     /* the cursor's height in percent | 0x100 if it shows (novaconhost.h) */
} NovaConInfo;

/* CON_HOST_KEYS: one key press or release, an INPUT_RECORD that holds a
 * KEY_EVENT_RECORD */
typedef struct {
    unsigned short type, pad;                /* type: 1 */
    int            down;
    unsigned short repeat, vk, scan, ch;     /* ch: UTF-16, or 0 */
    unsigned int   ctrl;                     /* dwControlKeyState */
} NovaConKey;
