/*
 * shell.h — what novashell.exe's drawing files share (novashell.c has the
 * overview)
 */
#pragma once

#include <novaui.h>
#include <novashell.h>
#include "sys.h"

/* The shell's glass (Start, the dock, the tray): neutral dark acrylic that
 * blurs whatever is behind it, so it sits well on any wallpaper; the
 * Aurora theme's is bluer */
#define EDGE_ALPHA   40                 /* white hairline around glass */
#define SH_TEXT      GDI_C(0xF3, 0xF3, 0xF5)
#define SH_TEXT2     GDI_C(0xB0, 0xB0, 0xB8)
#define SH_LINE      GDI_C(0x4E, 0x4E, 0x56)
#define SH_FIELD     GDI_C(0x16, 0x16, 0x1A)
#define SH_SELECT    GDI_C(0x40, 0x40, 0x48)
#define HOVER_ALPHA  26                 /* white wash under the pointer */
#define ACCENT       UI_ACCENT
/* Dark popups (context menus, tooltips, Alt+Tab), as in Windows 11 */
#define POP_BG       GDI_C(0x2B, 0x2B, 0x2B)
#define POP_LINE     GDI_C(0x40, 0x40, 0x40)
#define POP_HOVER    GDI_C(0x3D, 0x3D, 0x3D)
#define POP_TEXT     GDI_C(0xF2, 0xF2, 0xF2)
#define POP_TEXT2    GDI_C(0xA8, 0xA8, 0xA8)

/* A layer of glass, or of nothing, in windows that take the keyboard or not */
NovaLayer GlassLayer(bool quiet);
NovaLayer PlainLayer(bool quiet);
/* @r, in a window of a LAYER_SHELL look, drawn over its glass: the shadow and the hairline */
void GlassEdge(GdiRect r, int radius);

/* -----------------------------------------------------------------------
 * A window of the shell's, and what can be clicked in it: recorded while
 * it is drawn, later ones on top
 * ----------------------------------------------------------------------- */
#define HOT_MAX 128
typedef struct { GdiRect r; int kind, arg; } Hot;
typedef struct {
    WND *w;                             /* NULL while it does not show */
    Hot  hot[HOT_MAX];
    int  n;
    int  over_kind, over_arg;           /* under the pointer; kind 0: nothing */
    bool seen;                          /* it has had the keyboard */
} Pane;
/* Opens it on monitor @mon; its callbacks are the caller's to set (not
 * on_active and on_close), then WmShow */
bool PaneOpen(Pane *p, const char *title, int mon, GdiRect r, const NovaLayer *look);
void PaneClose(Pane *p);
void PaneHot(Pane *p, GdiRect r, int kind, int arg);
const Hot *PaneAt(const Pane *p, int x, int y);
/* A mouse message: what is under the pointer lights up; true if that changed */
bool PaneHover(Pane *p, WmMouseMsg msg, int x, int y);
static inline bool Over(const Pane *p, int kind, int arg) { return p->over_kind == kind && p->over_arg == arg; }
static inline void PaneRedraw(const Pane *p) { if (p->w) UiRedraw(p->w); }

/* -----------------------------------------------------------------------
 * novashell.c: the state, the clock, the user
 * ----------------------------------------------------------------------- */
extern NovaShellState g_state;
extern int  g_theme;                    /* themes.h */
extern char g_user[64], g_initials[3], g_user_picture[260];
extern char g_clock_time[12], g_clock_date[12], g_clock_long[48], g_clock_short[32];
const char *Greeting(void);
static inline bool Aurora(void) { return g_theme == THEME_AURORA; }
void ThemeNext(void);
/* A press somewhere else: Start and menus go */
void ShellCloseAll(void);
void ShellTick(void);                   /* ten times a second (dock.c has the timer) */

/* The windows the desktop has, topmost first */
const NovaShellWindow *Windows(int *n);
const NovaShellWindow *WindowById(int id);
const NovaShellWindow *WindowOfApp(AppId id);
int  AppOfWindow(const NovaShellWindow *w);            /* or -1 */
void WindowHas(int id, unsigned waited);               /* (its title bar was given what it waited for: SHELL_W_NO_*) */
void WindowDo(int id, int what);                       /* SHELL_DO_* */
/* A click on a dock button: to the front, or away if it is there */
void WindowToggle(const NovaShellWindow *w);

/* Case-insensitive: where @needle starts in @hay, or -1 */
int  Find(const char *hay, const char *needle);
bool EndsWith(const char *s, const char *suffix);
bool Same(const char *a, const char *b);
/* @s, shortened with "..." to fit @maxw logical pixels */
void Fit(const char *s, int maxw, char *out, int cap, bool bold);

/* -----------------------------------------------------------------------
 * launch.c: apps, programs, documents and shortcuts
 * ----------------------------------------------------------------------- */
void AppStart(AppId id);                               /* a new window, or its one window to the front */
void AppToggle(AppId id);                              /* a click on its dock button */
int  AppForProgram(const char *path);                  /* the app a program is, or -1 */
void OpenFolder(const char *path);
void OpenPath(const char *path);                       /* a file or folder, as a double click does */
void OpenAsked(const char *what);                      /* ... or "ms-settings:display", "nova-app:calendar" (SHELL_OPEN) */
void OpenSettings(const char *args);                   /* "display" */
void RunProgram(const char *path, const char *cmdline);   /* one with windows by itself, a console's in a Terminal */
void RunCommand(const char *exe, const char *cmd, const char *dir);
void TerminalAt(const char *dir, const char *cmd);     /* @dir NULL: the Documents folder; @cmd NULL: none */
void FirstStart(void);
typedef struct { char target[UI_PATH_MAX], args[512], dir[UI_PATH_MAX]; } Link;
bool LinkRead(const char *lnk, Link *out);
/* What was opened last, newest first */
int  RecentApps(AppId *out, int max);
int  RecentFiles(const char **out, int max);

/* -----------------------------------------------------------------------
 * icons.c
 * ----------------------------------------------------------------------- */
void DrawPathIcon(const char *path, bool dir, int x, int y, int size);
void DrawProgramIcon(const char *path, int x, int y, int size);
/* false while it is being read */
bool DrawWindowIcon(const NovaShellWindow *w, int x, int y, int size);
/* What is drawn while @desk is on the desktop's window (it is redrawn when an icon of its is there) */
void IconsForDesk(bool desk);
void IconsLookAgain(void);                             /* (files may have changed) */
void IconsNews(void);                                  /* its thread read some: what shows them is redrawn */
/* Gives the windows that have none the icon for their title bar */
void IconsForWindows(void);

/* -----------------------------------------------------------------------
 * dock.c: the dock, the tray and their tooltips; balloons; Alt+Tab
 * ----------------------------------------------------------------------- */
void DockPlace(void);                                  /* the display changed, or the theme */
void DockUpdate(void);                                 /* the windows, the tray or the clock did */
void SwitcherUpdate(void);

/* -----------------------------------------------------------------------
 * start.c
 * ----------------------------------------------------------------------- */
void StartInit(void);                                  /* finds the programs, for the first time it opens */
void StartOpen(bool open);
bool StartIsOpen(void);
bool StartSearching(void);                             /* something is typed */
bool StartIsActive(void);                              /* it has the keyboard */
void StartRedraw(void);
void StartNews(void);                                  /* its threads found something */

/* -----------------------------------------------------------------------
 * menu.c
 * ----------------------------------------------------------------------- */
typedef enum {
    MA_NONE, MA_OPEN, MA_TERMINAL, MA_SETTINGS, MA_APP, MA_CLOSE_APP, MA_WINDOW, MA_SHOW_DESKTOP, MA_THEME_NEXT,
    MA_SLEEP, MA_RESTART, MA_SHUTDOWN, MA_LOCK, MA_SIGN_OUT, MA_SWITCH_USER, MA_JUMP, MA_THUMB,
} MenuAct;
void MenuBegin(void);
/* @arg, @arg2, @text: the action's; @sep: a line above it */
void MenuAdd(const char *label, MenuAct act, int arg, int arg2, const char *text, bool sep);
/* Shows it with its top left corner at (x, y) on the primary monitor, or
 * its bottom left with @up */
void MenuShow(int x, int y, bool up);
bool MenuIsOpen(void);
void MenuClose(void);
/* A window of these lost the keyboard: Start and menus go, unless another
 * of them has it a moment later (MenuTick) */
void MenuLost(void);
void MenuTick(void);
void MenuForWindow(int id, int x, int y);              /* a title bar's */
void MenuForTask(const NovaShellWindow *w, int x, int y);
void MenuForApp(AppId id, int x, int y);
void MenuForStart(int x, int y);
void MenuForPower(int x, int y);
void MenuForUser(int x, int y);
void MenuForDesktop(int x, int y);
void MenuForIcon(const char *path, int app, bool folder, int x, int y);    /* @path, or NULL and an app */

/* -----------------------------------------------------------------------
 * desk.c: the wallpaper, the icons and the Aurora theme's workspace
 * ----------------------------------------------------------------------- */
void DeskInit(void);                                   /* reads the wallpaper */
void DeskPlace(void);
void DeskRedraw(void);
void DeskTick(void);
void DeskNews(void);                                   /* its thread read a picture */
