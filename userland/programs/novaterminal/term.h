/*
 * term.h — the Terminal's parts: the window (../novaterminal.c), the
 * commands typed in it (commands.c), and the console a program runs in and
 * the rest that is Windows' (sys.c)
 *
 * Plain C: novaui.h and windows.h do not go together, and commands.c and
 * sys.c need the second.
 */
#pragma once

#include <stdbool.h>
#include "../../include/novacon.h"
#include "../../include/novasys.h"

#define T_COLS       160
#define T_INPUT_MAX  8191                /* characters in a typed command line (cmd.exe's longest) */
#define T_PATH_MAX   1024                /* a full path, UTF-8 */

/* -- novaterminal.c: one window -- */
typedef struct Term Term;
enum { K_NORMAL, K_ERROR, K_DIM };
/* Print lines (@s may hold '\n'), wrapped at the window's width */
void tprint(Term *t, const char *s);
void terr(Term *t, const char *s);
void tprintf(Term *t, const char *fmt, ...);
void term_clear(Term *t);
void term_close(Term *t);                /* @t is gone afterwards */
/* Run program @exe (a full path) in this window, @sudo: as administrator
 * once UAC's prompt agrees */
void term_run(Term *t, const char *exe, const char *cmdline, bool sudo);

/* -- commands.c -- */
/* Run a typed line (changed on the way): a command, or a program */
void command_line(Term *t, char *line);
/* The current folder, its names as they are on the disk */
void current_folder(char *path, int cap);

/* -- sys.c: a program in the window, on a console of its own (novacon.h) -- */
typedef struct SysJob SysJob;
enum { SYS_STARTING, SYS_RUNNING, SYS_ENDED, SYS_FAILED };
/* @window (an HWND) is ticked whenever there is something new: output, or
 * the program's end.  NULL: out of memory */
SysJob *SysStart(void *window, const char *exe, const char *cmdline, bool sudo, int cols, int rows);
/* ... the console and program another program made for this window
 * (CREATE_NEW_CONSOLE); NULL if the command line names none */
SysJob *SysAdopt(void *window, int cols, int rows, char *title, int cap);
int     SysState(const SysJob *j, const char **error);       /* (@error: of SYS_FAILED) */
/* What programs wrote: how many bytes (0: nothing for now) */
int     SysRead(SysJob *j, char *buf, int cap);
void    SysServed(SysJob *j);                                 /* the tick is over: tell of more */
void    SysModes(const SysJob *j, NovaConInfo *out);
void    SysSize(SysJob *j, int cols, int rows);
/* One key press; a line's text (UTF-8), "\n" being Enter */
enum { SYS_SHIFT = 0x10, SYS_CTRL = 0x08, SYS_ALT = 0x02, SYS_ENHANCED = 0x100 };   /* as dwControlKeyState */
void    SysKey(SysJob *j, unsigned vk, unsigned scan, unsigned ch, unsigned ctrl);
void    SysText(SysJob *j, const char *s, int len);
void    SysEof(SysJob *j);
void    SysInterrupt(SysJob *j);                              /* Ctrl+C: ends every program on the console */
void    SysExit(SysJob *j, NovaSysExit *out);                 /* how it ended */
/* Done with it.  @kill: what still runs on the console ends too; else it
 * goes on unseen */
void    SysEnd(SysJob *j, bool kill);

/* Text for the serial port while "serial on" is in force (any Terminal's) */
void    SysSerial(const char *s, int len);
void    SysSerialOn(bool on);
void    SysVersion(char *out, int cap);                       /* NovaOS's */
/* What follows "/run " on the command line, for free(), or NULL */
char   *SysRunArg(void);
bool    SysMaximized(void *window);
