/*
 * novacon.h — a pseudo console, for the program that shows it: NtNovaConsole
 * on the handle CON_PSEUDO_CREATE gives (kernel/um/um_syscall.c)
 *
 * CreatePseudoConsole's threads carry characters with the first five
 * (kernel32/compat.c), which is all another terminal program needs.  The
 * CON_HOST_* are NovaOS's own Terminal's (programs/novaterminal/sys.c): it
 * edits the line itself, so it asks which modes a program has set and queues
 * input records, and closing its window ends the programs in it.
 *
 * Everything here is plain C (no windows.h): the kernel includes it too.
 */
#pragma once

enum {
    CON_PSEUDO_CREATE = 32,    /* no handle; buf -> the handle (32 bits), len = columns | rows << 16 */
    CON_PSEUDO_RESIZE,         /* len = columns | rows << 16; the screen is drawn again */
    CON_PSEUDO_INPUT,          /* buf, len: what a terminal sends for keys, echoed while the program reads lines */
    CON_PSEUDO_OUTPUT,         /* buf, len, res: what programs wrote, if anything (the handle is signaled while some waits) */
    CON_PSEUDO_EOF,            /* the next read is the end of the input; len 1: the output ends too */
    CON_HOST_INFO,             /* buf -> NovaConInfo.  From here on the caller shows this console: its programs are
                                * in the foreground while its window is, and end if it does without CON_HOST_LEAVE */
    CON_HOST_RESIZE,           /* as CON_PSEUDO_RESIZE, and nothing is drawn again */
    CON_HOST_KEYS,             /* buf: len INPUT_RECORDs for the programs, not echoed; res: how many fitted */
    CON_HOST_KILL,             /* ends every program on it with exit code len */
    CON_HOST_LEAVE,            /* the caller shows it no more: what still runs on it goes on, unseen */
};

typedef struct {
    unsigned int in_mode, out_mode;          /* SetConsoleMode's */
    unsigned int cursor;                     /* the cursor's height in percent | 0x100 if it shows */
} NovaConInfo;

/* CON_HOST_KEYS: one key press or release, an INPUT_RECORD that holds a
 * KEY_EVENT_RECORD */
typedef struct {
    unsigned short type, pad;                /* type: 1 */
    int            down;
    unsigned short repeat, vk, scan, ch;     /* ch: UTF-16, or 0 */
    unsigned int   ctrl;                     /* dwControlKeyState */
} NovaConKey;
