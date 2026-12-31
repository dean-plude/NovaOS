/*
 * novashell.h — the desktop's programs' half: what novashell.exe (Start,
 * the dock, the tray, menus, Alt+Tab, the wallpaper and the icons) asks of
 * the kernel, which has the windows, the keyboard and the mouse
 * (kernel/wm/shell.c)
 *
 *   NtNovaGuiCtl(arg, SHELL_CTL, SHELL_*, ptr)
 *
 * Only the novashell.exe that the desktop started for a sign-in may.  Its
 * windows are layers (novalayer.h).  Plain C: the kernel includes this too.
 */
#pragma once

#define SHELL_CTL 72
enum {
    SHELL_WAIT,                 /* ptr = NovaShellState: waits until something is not as it was at its seq, and says all of it; 1 */
    SHELL_WINDOWS,              /* ptr -> NovaShellWindow[SHELL_WINDOWS_MAX]: the windows with a title bar or in the dock, topmost first; how many */
    SHELL_BADGE,                /* arg a window's id; ptr -> its dock button's overlay icon, 16 x 16 pixels, 0xAARRGGBB; 1 */
    SHELL_ICON,                 /* arg a window's id; ptr = the icon for its title bar, SHELL_ICON_PX squared pixels; 1 */
    SHELL_TITLE,                /* arg a window's id; ptr = NovaShellTitle: its title, drawn for its title bar; 1 */
    SHELL_DO,                   /* arg a window's id; ptr = SHELL_DO_*; 1 */
    SHELL_TRAY,                 /* ptr -> NovaShellTray[SHELL_TRAY_MAX]: programs' icons, left to right; how many */
    SHELL_TRAY_PIXELS,          /* arg an icon's slot; ptr -> SHELL_ICON_PX squared pixels; 1, or 0 if it has none */
    SHELL_TRAY_PLACES,          /* arg how many; ptr = NovaShellPlace[]: where the dock has them on the screen; 1 */
    SHELL_TRAY_HEAR,            /* arg an icon's slot; ptr = { message, x, y }: its program hears it; 1 */
    SHELL_BALLOON,              /* ptr -> NovaShellBalloon: a program's balloon over the tray; 1, or 0 if there is none */
    SHELL_BALLOON_END,          /* arg its seq: it has gone; 1 */
    SHELL_TASKS,                /* arg a window's id; ptr -> NovaShellTasks: what its dock button's menu lists of its program's; 1 */
    SHELL_THUMB_CLICK,          /* arg a window's id; ptr = the button's id; 1 */
    SHELL_OPEN,                 /* ptr -> SHELL_PATH bytes: the next thing a program or a key asked to have opened; 1, or 0 if there is none */
    SHELL_START,                /* ptr = SHELL_PATH bytes: starts one of NovaOS's own programs that has an administrator's
                                 * rights without UAC's prompt, as the user asked for it at the desktop itself
                                 * ("novasettings.exe display"); 1, or 0 for any other */
    SHELL_THEME,                /* arg 1: the Aurora theme, in which programs' glass windows show what is behind them; 1 */
    SHELL_SWITCH_USER,          /* arg an account's RID: the sign-in screen, to switch to it; 1 */
    SHELL_SHOW_DESKTOP,         /* minimizes every window, or brings them back; 1 */
};

#define SHELL_WINDOWS_MAX 64
#define SHELL_TRAY_MAX    12
#define SHELL_MONITORS    8
#define SHELL_ICON_PX     32
#define SHELL_TITLE_W     840               /* a title's room, logical pixels */
#define SHELL_TITLE_H     16
#define SHELL_TITLE_LEFT  2                 /* of it, before the text begins (a letter may lean out) */
#define SHELL_PATH        1024
#define SHELL_DOCK        76                /* the room the dock has at the bottom of the primary monitor, logical pixels */

enum { SHELL_DO_ACTIVATE = 1, SHELL_DO_MINIMIZE, SHELL_DO_CLOSE, SHELL_DO_MAXIMIZE, SHELL_DO_RESTORE, SHELL_DO_LEFT, SHELL_DO_RIGHT };

/* What the user pressed since the last state */
#define SHELL_ASK_START   1                 /* the Windows key: Start, or it goes */
#define SHELL_ASK_SEARCH  2                 /* Win+S, Ctrl+K: Start */
#define SHELL_ASK_CLOSE   4                 /* Start and menus go */
#define SHELL_ASK_MENU    8                 /* the menu of window @menu, at (@menu_x, @menu_y) */

#define SHELL_IS_LIVE     1                 /* NovaOS runs from its installation disc */
#define SHELL_IS_SAFE     2                 /* ... in safe mode */
#define SHELL_CAN_SLEEP   4
#define SHELL_FIRST_START 8                 /* told once: the first-boot setup opens, or with SHELL_IS_LIVE the installer */
#define SHELL_ON_SCREEN   16                /* this sign-in is the one on the screen */
#define SHELL_COVERED     32                /* a full-screen program, the sign-in screen or UAC's prompt is in front */

typedef struct { int x, y, w, h; } NovaShellRect;

typedef struct {
    unsigned seq;
    unsigned flags;                         /* SHELL_IS_* ... */
    unsigned ask;                           /* SHELL_ASK_* */
    int      menu, menu_x, menu_y;
    unsigned windows, tray, balloon;        /* each changes when what SHELL_WINDOWS, _TRAY or _BALLOON says does */
    unsigned opens;                         /* another number when SHELL_OPEN has something more */
    unsigned scale;                         /* the desktop's device pixels per logical one */
    unsigned monitors;
    NovaShellRect monitor[SHELL_MONITORS];  /* logical; the primary first */
    int      switch_n, switch_sel;          /* Alt+Tab shows: how many windows, and the one chosen */
    int      switch_id[SHELL_WINDOWS_MAX];
} NovaShellState;

#define SHELL_W_ACTIVE    1                 /* it has the keyboard */
#define SHELL_W_MINIMIZED 2
#define SHELL_W_MAXIMIZED 4
#define SHELL_W_SNAPPED   8
#define SHELL_W_CAN_MIN   16                /* it has a minimize button */
#define SHELL_W_CAN_TILE  32                /* ... and may be maximized */
#define SHELL_W_ATTENTION 64                /* it asks to be looked at (FlashWindowEx) */
#define SHELL_W_BADGE     128               /* SHELL_BADGE has something */
#define SHELL_W_NO_ICON   256               /* its title bar waits for SHELL_ICON */
#define SHELL_W_OWNED     512               /* another window's dialog: not in the dock */
#define SHELL_W_NO_TITLE  1024              /* its title bar waits for SHELL_TITLE */
typedef struct {
    int      id;
    unsigned flags;                         /* SHELL_W_* */
    unsigned progress_state, progress;      /* ITaskbarList3's: 1 indeterminate, 2 normal, 4 error, 8 paused; tenths of a percent */
    unsigned title_seq;                     /* another number for another title */
    char     title[64], program[96];        /* the program's path */
} NovaShellWindow;

/* A title for its title bar: only how much of each pixel it covers (the
 * window manager has the colour), 8 bits a pixel, @w x SHELL_TITLE_H * @scale */
typedef struct { unsigned seq, scale, w; unsigned long long pixels; } NovaShellTitle;

typedef struct {
    int      slot;
    unsigned pixels;                        /* changes when SHELL_TRAY_PIXELS does; 0 none */
    char     tip[128];
} NovaShellTray;
typedef struct { int slot; NovaShellRect r; } NovaShellPlace;

typedef struct {
    int      slot;
    unsigned seq, flags;                    /* flags: NIIF_* */
    unsigned toast;                         /* its icon is not in the tray */
    unsigned pixels;                        /* SHELL_TRAY_PIXELS has its icon */
    char     title[64], text[256];
} NovaShellBalloon;

#define SHELL_JUMP_MAX  6
#define SHELL_THUMB_MAX 4
typedef struct {
    int nthumb;                             /* its thumbnail toolbar's buttons (ITaskbarList3::ThumbBarAddButtons) */
    struct { unsigned id; char tip[48]; } thumb[SHELL_THUMB_MAX];
    int njump;                              /* its jump list's tasks (ICustomDestinationList::AddUserTasks) */
    struct { char title[48], path[260], args[256]; } jump[SHELL_JUMP_MAX];
} NovaShellTasks;
