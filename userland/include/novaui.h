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

#include "../../kernel/gdi/gdi.h"
#include "../../kernel/wm/input.h"

/* The dark look the built-in apps share */
#define UI_BG        GDI_C(0x27, 0x27, 0x27)   /* window client */
#define UI_PANEL     GDI_C(0x20, 0x20, 0x20)   /* sidebars / toolbars */
#define UI_CARD      GDI_C(0x2F, 0x2F, 0x2F)
#define UI_LINE      GDI_C(0x3A, 0x3A, 0x3A)
#define UI_TEXT      GDI_C(0xFF, 0xFF, 0xFF)
#define UI_TEXT2     GDI_C(0xC5, 0xC5, 0xC5)
#define UI_TEXT3     GDI_C(0x8A, 0x8A, 0x8A)
#define UI_ACCENT    GDI_C(0x4C, 0xC2, 0xFF)

typedef enum {
    WM_MOUSE_DOWN = 1,     /* left button pressed */
    WM_MOUSE_UP,           /* left button released */
    WM_MOUSE_MOVE,         /* motion with the button held (or any, with WND.hover) */
    WM_MOUSE_DBLCLK,       /* second press of a double click */
} WmMouseMsg;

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

static inline bool UiHit(GdiRect r, int x, int y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* A line on the debug log, as printf (the OS tests read it) */
void    UiLog(const char *fmt, ...);
