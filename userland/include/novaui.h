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

#include "../novaui/ui.h"      /* the shared look, buttons and scroll bars; gdi.h, input.h */
#include "../novaui/glyphs.h"       /* line glyphs, file and folder icons, file types */
#include "../novaui/icon.h"       /* .ico, .cur and PNG pictures */
#include "../novaui/appinfo.h"      /* the apps there are, and their icons */
#include "../novaui/themes.h"           /* the desktop's themes */
#include "novalayer.h"

typedef struct WND WND;
struct WND {
    void *user;                               /* the app's */
    bool  active;                             /* has the keyboard */
    bool  hover;                              /* on_mouse also gets moves with no button held */
    bool  glass;                              /* the desktop's frosted glass shows behind what on_paint draws
                                               * (it starts from nothing drawn, and is called twice) */
    /* Each may be NULL.  Coordinates are logical, from the client area's top left. */
    void (*on_paint)(WND *w);                 /* draw the client area (already filled with its background) */
    void (*on_mouse)(WND *w, WmMouseMsg msg, int x, int y);
    void (*on_key)(WND *w, const KeyEvent *k);
    bool (*on_tick)(WND *w);                  /* ten times a second: true to be drawn again */
    void (*on_close)(WND *w);                 /* the window is going: free `user` */
    void (*on_open)(WND *w, const char *what);   /* WmActivateOpenWith's text, from another start of the app */
    bool  rbutton;                            /* on_mouse also gets WM_MOUSE_RUP */
    void (*on_active)(WND *w);                /* it got the keyboard, or lost it (active) */
    bool  by_hand;                            /* only UiRedraw has it drawn again, not every key and mouse event */
    bool  alt_keys;                           /* on_key also gets Alt with another key (not Alt+F4, Alt+Space), and F10 */
    void *hwnd;                               /* novaui's, from here on */
    GdiColor bg;
    int   scale;
};

/* Open a window with a client area of @w x @h logical pixels, at the next
 * place in the cascade the built-in apps share.  NULL if it cannot.  Set
 * its callbacks, then show it. */
WND    *WmOpen(const char *title, int w, int h, GdiColor client_bg);
void    WmShow(WND *w);
/* ... without taking the keyboard, behind the other windows */
void    WmShowBehind(WND *w);
/* ... without taking the keyboard, above them, by the tray at the bottom right */
void    WmShowByTray(WND *w);
/* (0, 0) and the client area's size, logical */
GdiRect WmClientRect(const WND *w);
void    WmSetTitle(WND *w, const char *title);        /* UTF-8 */
void    WmCenter(WND *w);                             /* in the middle of the desktop */
void    WmDestroyWindow(WND *w);
/* In on_mouse for WM_MOUSE_WHEEL and WM_MOUSE_HWHEEL: notches, + away from
 * the user or to the right */
int     WmWheelDelta(void);
/* In on_key: the key's Windows virtual-key code (VK_*) */
UINT32  WmKeyCode(void);
/* on_paint is called soon */
void    UiRedraw(WND *w);
/* on_tick is called soon, once: from a thread of the app's that has news
 * for it, which has only the window's hwnd.  Nothing if @hwnd is gone */
void    UiWake(void *hwnd);
/* Where the client area's top left is on the screen, logical */
void    WmClientOrigin(const WND *w, int *x, int *y);
/* An app with one window calls this first: if a window with this title is
 * open already it comes to the front, and the app should end */
bool    WmActivateOpen(const char *title);
/* The same, and gives the open window @what to show (its on_open) */
bool    WmActivateOpenWith(const char *title, const char *what);
/* A client area of @w x @h logical pixels from now on (not a maximized one) */
void    WmSetClientSize(WND *w, int cw, int ch);
/* Runs until the last window closes; the program's exit code */
int     WmRun(void);
/* WmRun goes on without a window, and calls @news once for each UiNews,
 * which any thread may call after this */
void    UiStay(void (*news)(void));
void    UiNews(void);

/* -- The desktop's own programs' windows, under or over the others (novalayer.h) -- */
/* Monitor @i's size (0: the primary's), logical; false if there is none */
bool    UiScreen(int i, int *w, int *h);
/* A window at (@x, @y) on monitor @i, @w x @h logical pixels, with no
 * frame.  Unless it is LAYER_DESKTOP's it starts from nothing drawn, like a
 * `glass` one, over what @layer says.  on_key gets Alt with another key
 * too, and on_mouse, with `hover` and `by_hand`, WM_MOUSE_LEAVE.  NULL if the desktop
 * does not let this program have it */
WND    *WmOpenLayer(const char *title, int i, int x, int y, int w, int h, const NovaLayer *layer);
/* Another look from now on (the same layer) */
void    WmSetLook(WND *w, const NovaLayer *layer);
/* In on_paint: nothing is drawn there any more, and the glass shows */
void    UiClear(GdiRect r, int radius);
/* What @draw(@arg) draws from (0, 0), as @px x @px pixels, 0xAARRGGBB: it
 * draws @px / 2 logical pixels at twice their size.  Not from on_paint */
bool    UiRender(UINT32 *out, int px, void (*draw)(void *arg), void *arg);

/* The local time and date */
typedef struct { int year, month, day, hour, minute, second; } UiTime;
void    UiLocalTime(UiTime *out);

/* -- Files.  Paths are full Windows paths in UTF-8, UI_PATH_MAX bytes at most -- */
#define UI_PATH_MAX 1024
/* The file the program was started to open (the command line after the
 * program's name, quoted or not); false if it names none */
bool    UiFileArg(char *path, int cap);
/* The program was started with /@name on its command line (any case) */
bool    UiHasArg(const char *name);
bool    UiFileExists(const char *path);
/* The first @cap bytes of a file into @buf: how many came (-1: it cannot be
 * read), and the whole file's size */
int     UiFileRead(const char *path, void *buf, UINT32 cap, UINT64 *size);
/* The whole of a file up to @max bytes, for UiFree; NULL if it is larger or
 * cannot be read */
void   *UiFileLoad(const char *path, UINT32 max, UINT32 *len);
/* Makes the file or replaces what it holds */
bool    UiFileWrite(const char *path, const void *data, UINT32 len);
/* The user's Documents and Pictures folders, with no backslash at the end */
bool    UiDocuments(char *path, int cap);
bool    UiPictures(char *path, int cap);
/* What a folder holds, in its own order, without "." and "..": how many
 * (-1: it cannot be read) and the list, for UiFree */
#define UI_NAME_MAX 768                     /* 255 UTF-16 characters */
typedef struct {
    char   name[UI_NAME_MAX];
    UINT64 size, mtime;                     /* mtime: a FILETIME's 100 ns */
    bool   dir;
} UiDirEntry;
int     UiDirList(const char *dir, UiDirEntry **out);
/* @name in @dir */
void    UiPathJoin(char *out, int cap, const char *dir, const char *name);
/* The part of a path after its last backslash */
const char *UiFileName(const char *path);

/* -- The clipboard's text, UTF-8 -- */
void    UiClipSetText(const char *s, UINT32 len);
/* NUL-terminated, for UiFree; NULL if it has no text.  Lines may end in CR LF */
char   *UiClipGetText(UINT32 *len);
void    UiFree(void *p);

/* -- The shell -- */
/* The desktop's theme is Aurora, which the built-in apps adapt to */
bool    UiAurora(void);
/* Open a file or folder as a double click on the desktop does; false if it
 * is not there */
bool    UiOpen(const char *path);
/* This process's environment as the registry has it now: for a program that
 * starts others for the user, before each one (the desktop, the Terminal) */
void    UiFreshEnvironment(void);
/* The icon a file shows itself with (.ico, .cur, .png, a program's own), for
 * IconFree; NULL if it has none */
GdiIcon *UiLoadFileIcon(const char *path);
/* The PNG file at @path, small, filling @r (its middle cut to that shape).
 * false while it is being read, after which the app's windows are drawn
 * again, or if it is no picture */
bool    UiDrawPicture(const char *path, GdiRect r);
/* The whole of the PNG file at @path, for UiFree; NULL if it is no picture */
UINT32 *UiLoadPicture(const char *path, int *w, int *h);
/* @px (w x h) filling @r, its middle cut to @r's shape */
void    UiDrawCover(GdiRect r, const UINT32 *px, int w, int h);
/* @fn(@arg) on a thread of its own */
bool    UiThread(void (*fn)(void *), void *arg);
/* The drives, C: first: how many (<= max) */
typedef struct { char letter; char label[64]; UINT64 total, free; } UiDrive;
int     UiDrives(UiDrive *out, int max);
/* A folder made; a file or an empty folder deleted; a file or folder copied
 * with all in it, or moved on its drive, to a name that is free */
bool    UiMakeDir(const char *path);
bool    UiDelete(const char *path);
bool    UiCopy(const char *from, const char *to);
bool    UiMove(const char *from, const char *to);
/* Something in folder @dir changed: true once for each time looked, after a
 * change.  NULL if it cannot be watched */
void   *UiWatch(const char *dir);
bool    UiWatchChanged(void *watch);
void    UiWatchEnd(void *watch);
/* Files on the clipboard (CF_HDROP), to paste as copies or (@cut) moved:
 * a list of UI_PATH_MAX-byte paths for UiFree, how many in *n */
void    UiClipSetFile(const char *path, bool cut);
char  (*UiClipGetFiles(int *n, bool *cut))[UI_PATH_MAX];
bool    UiClipHolds(void);                  /* anything at all */
void    UiClipClear(void);

/* A line on the debug log, as printf (the OS tests read it) */
void    UiLog(const char *fmt, ...);
