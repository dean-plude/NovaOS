/*
 * novaui.h — novaui.dll: what NovaOS's own apps open windows and draw with
 *
 * An app is a Windows program (docs/design/small-kernel.md, "App").  It
 * opens a window with callbacks and draws it with the GDI's names
 * (kernel/gdi/gdi.h: GdiFillRect, GdiRoundRect, GdiTextT, ...) in logical
 * pixels.  novaui.dll draws them at the display's own scale into a bitmap
 * and gives it to user32, so an app needs nothing here that another
 * Windows program could not have.
 *
 * Do not include this together with windows.h: gdi.h has its own RECT().
 * A program that needs Win32 calls too keeps them in a file of their own.
 * It links the DLL with "libs": ["novaui"] in its NAME.json, and its
 * manifest makes it per-monitor DPI aware (programs/novaui.manifest).
 */
#pragma once

#include "../../kernel/apps/ui.h"           /* the shared look, buttons and scroll bars; gdi.h, input.h */

typedef struct WND WND;
struct WND {
    void *user;                               /* the app's */
    bool  active;                             /* has the keyboard */
    bool  hover;                              /* on_mouse also gets moves with no button held */
    /* Each may be NULL.  Coordinates are logical, from the client area's top left. */
    void (*on_paint)(WND *w);                 /* draw the client area (already filled with its background) */
    void (*on_mouse)(WND *w, WmMouseMsg msg, int x, int y);
    void (*on_key)(WND *w, const KeyEvent *k);
    bool (*on_tick)(WND *w);                  /* ten times a second: true to be drawn again */
    void (*on_close)(WND *w);                 /* the window is going: free `user` */
    void *hwnd;                               /* novaui's, from here on */
    GdiColor bg;
    int   scale;
};

/* Open a window with a client area of @w x @h logical pixels, at the next
 * place in the cascade the built-in apps share.  NULL if it cannot.  Set
 * its callbacks, then show it. */
WND    *WmOpen(const char *title, int w, int h, GdiColor client_bg);
void    WmShow(WND *w);
/* (0, 0) and the client area's size, logical */
GdiRect WmClientRect(const WND *w);
void    WmSetTitle(WND *w, const char *title);        /* UTF-8 */
void    WmDestroyWindow(WND *w);
/* An app with one window calls this first: if a window with this title is
 * open already it comes to the front, and the app should end */
bool    WmActivateOpen(const char *title);
/* Runs until the last window closes; the program's exit code */
int     WmRun(void);

/* The local time and date */
typedef struct { int year, month, day, hour, minute, second; } UiTime;
void    UiLocalTime(UiTime *out);

/* -- Files.  Paths are full Windows paths in UTF-8, UI_PATH_MAX bytes at most -- */
#define UI_PATH_MAX 1024
/* The file the program was started to open (the command line after the
 * program's name, quoted or not); false if it names none */
bool    UiFileArg(char *path, int cap);
bool    UiFileExists(const char *path);
/* The first @cap bytes of a file into @buf: how many came (-1: it cannot be
 * read), and the whole file's size */
int     UiFileRead(const char *path, void *buf, UINT32 cap, UINT64 *size);
/* Makes the file or replaces what it holds */
bool    UiFileWrite(const char *path, const void *data, UINT32 len);
/* The user's Documents folder, with no backslash at its end */
bool    UiDocuments(char *path, int cap);
/* The part of a path after its last backslash */
const char *UiFileName(const char *path);

/* -- The clipboard's text, UTF-8 -- */
void    UiClipSetText(const char *s, UINT32 len);
/* NUL-terminated, for UiFree; NULL if it has no text.  Lines may end in CR LF */
char   *UiClipGetText(UINT32 *len);
void    UiFree(void *p);

/* A line on the debug log, as printf (the OS tests read it) */
void    UiLog(const char *fmt, ...);
