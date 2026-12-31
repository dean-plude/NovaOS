/*
 * novashell.exe — the desktop around the windows: Start, the dock, the
 * tray, menus, Alt+Tab's picture, the wallpaper and the icons (Windows'
 * explorer.exe does this there)
 *
 * The desktop starts one for each sign-in, and again if it ends
 * (kernel/wm/shell.c), and says what the user pressed and which windows
 * there are (novashell.h).  Each thing on the screen is a window of its
 * own over or under the programs' (novalayer.h).  This file has what they
 * share; novashell/ has:
 *
 *   desk.c    the wallpaper, the icons and the Aurora theme's workspace
 *   dock.c    the dock, the tray, balloons and Alt+Tab
 *   start.c   Start and its search
 *   menu.c    menus
 *   launch.c  starting apps and programs, opening files
 *   icons.c   files', programs' and windows' icons
 *   sys.c     the Win32 half
 */
#include <stdio.h>
#include <string.h>
#include "novashell/shell.h"

#define PERSONALIZE "Software\\NovaOS\\Personalization"

NovaShellState g_state;
int  g_theme = THEME_AURORA;
char g_user[64] = "User", g_initials[3] = "U", g_user_picture[260];
char g_clock_time[12], g_clock_date[12], g_clock_long[48], g_clock_short[32];

/* -----------------------------------------------------------------------
 * Text
 * ----------------------------------------------------------------------- */
int Find(const char *hay, const char *needle)
{
    for (int i = 0; hay[i] || !i; i++) {
        int j = 0;
        while (needle[j] && hay[i + j] && (hay[i + j] | 0x20) == (needle[j] | 0x20)) j++;
        if (!needle[j]) return i;
        if (!hay[i]) break;
    }
    return -1;
}

bool EndsWith(const char *s, const char *suffix)
{
    size_t n = strlen(s), m = strlen(suffix);
    return n >= m && Find(s + n - m, suffix) == 0;
}

bool Same(const char *a, const char *b) { return strlen(a) == strlen(b) && Find(a, b) == 0; }

void Fit(const char *s, int maxw, char *out, int cap, bool bold)
{
    int (*width)(const char *) = bold ? GdiTextBoldW : GdiTextW;
    snprintf(out, (size_t)cap, "%s", s);
    int n = (int)strlen(out);
    if (width(out) <= maxw) return;
    if (n > cap - 4) n = cap - 4;
    do {
        while (n > 0 && ((unsigned char)out[--n] & 0xC0) == 0x80) {}       /* (a whole character) */
        strcpy(out + n, "...");
    } while (n > 0 && width(out) > maxw);
}

/* -----------------------------------------------------------------------
 * Looks
 * ----------------------------------------------------------------------- */
NovaLayer GlassLayer(bool quiet)
{
    NovaLayer l = { .layer = LAYER_SHELL, .quiet = quiet, .radius = 16, .nrect = 1 };
    l.blur = Aurora() ? 28 : 18;
    l.tint = (int)(Aurora() ? GDI_C(19, 25, 42) : GDI_C(0x1C, 0x1C, 0x20));
    l.tint_alpha = Aurora() ? 194 : 200;
    return l;
}

NovaLayer PlainLayer(bool quiet) { return (NovaLayer){ .layer = LAYER_SHELL, .quiet = quiet, .radius = 8, .nrect = 1 }; }

void GlassEdge(GdiRect r, int radius)
{
    GdiDropShadow(RECT(r.x, r.y + 4, r.w, r.h), radius, 14, 60);
    UiClear(r, radius);
    GdiRoundBorderAlpha(r, radius, GDI_WHITE, EDGE_ALPHA);
}

/* -----------------------------------------------------------------------
 * Panes
 * ----------------------------------------------------------------------- */
static void pane_active(WND *w)
{
    Pane *p = w->user;
    if (w->active) p->seen = true;
    else if (p->w == w) MenuLost();
}

static void pane_gone(WND *w)
{
    Pane *p = w->user;
    if (p->w == w) { p->w = NULL; p->n = 0; }          /* (Alt+F4) */
}

bool PaneOpen(Pane *p, const char *title, int mon, GdiRect r, const NovaLayer *look)
{
    memset(p, 0, sizeof(*p));
    p->w = WmOpenLayer(title, mon, r.x, r.y, r.w, r.h, look);
    if (!p->w) { UiLog("[SHELL] Cannot show %s\n", title); return false; }
    p->w->user = p;
    p->w->on_active = pane_active;
    p->w->on_close = pane_gone;
    p->w->hover = p->w->rbutton = p->w->by_hand = true;
    return true;
}

void PaneClose(Pane *p)
{
    WND *w = p->w;
    p->w = NULL;                                       /* (it goes because we want it to) */
    p->n = 0;
    if (!w) return;
    WmDestroyWindow(w);
}

void PaneHot(Pane *p, GdiRect r, int kind, int arg)
{
    if (p->n < HOT_MAX) p->hot[p->n++] = (Hot){ r, kind, arg };
}

const Hot *PaneAt(const Pane *p, int x, int y)
{
    for (int i = p->n - 1; i >= 0; i--) if (UiHit(p->hot[i].r, x, y)) return &p->hot[i];
    return NULL;
}

bool PaneHover(Pane *p, WmMouseMsg msg, int x, int y)
{
    const Hot *h = msg == WM_MOUSE_LEAVE ? NULL : PaneAt(p, x, y);
    int kind = h ? h->kind : 0, arg = h ? h->arg : 0;
    if (Over(p, kind, arg)) return false;
    p->over_kind = kind;
    p->over_arg = arg;
    return true;
}

/* -----------------------------------------------------------------------
 * The windows there are
 * ----------------------------------------------------------------------- */
static NovaShellWindow g_windows[SHELL_WINDOWS_MAX];
static int g_app[SHELL_WINDOWS_MAX], g_nwindows;

static void windows_look(void)
{
    g_nwindows = (int)SysShell(0, SHELL_WINDOWS, g_windows);
    for (int i = 0; i < g_nwindows; i++) g_app[i] = g_windows[i].program[0] ? AppForProgram(g_windows[i].program) : -1;
}

const NovaShellWindow *Windows(int *n) { *n = g_nwindows; return g_windows; }

const NovaShellWindow *WindowById(int id)
{
    for (int i = 0; i < g_nwindows; i++) if (g_windows[i].id == id) return &g_windows[i];
    return NULL;
}

const NovaShellWindow *WindowOfApp(AppId id)
{
    for (int i = 0; i < g_nwindows; i++) if (g_app[i] == (int)id && !(g_windows[i].flags & SHELL_W_OWNED)) return &g_windows[i];
    return NULL;
}

int  AppOfWindow(const NovaShellWindow *w) { return g_app[w - g_windows]; }
void WindowHas(int id, unsigned waited)    { for (int i = 0; i < g_nwindows; i++) if (g_windows[i].id == id) g_windows[i].flags &= ~waited; }
void WindowDo(int id, int what)            { SysShell((unsigned)id, SHELL_DO, (void *)(uintptr_t)what); }

void WindowToggle(const NovaShellWindow *w)
{
    WindowDo(w->id, (w->flags & SHELL_W_ACTIVE) && !(w->flags & SHELL_W_MINIMIZED) ? SHELL_DO_MINIMIZE : SHELL_DO_ACTIVATE);
}

/* -----------------------------------------------------------------------
 * The clock and the user
 * ----------------------------------------------------------------------- */
const char *Greeting(void)
{
    UiTime t;
    UiLocalTime(&t);
    return t.hour < 12 ? "Good morning" : t.hour < 18 ? "Good afternoon" : "Good evening";
}

/* The dock's and the workspace's clock: true once each time it changes */
static bool clock_look(void)
{
    static const char *const months[12] = { "January", "February", "March", "April", "May", "June", "July",
                                            "August", "September", "October", "November", "December" };
    static const char *const days[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const int off[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    UiTime t;
    char was[sizeof(g_clock_time) + sizeof(g_clock_date)], now[sizeof(was)];
    snprintf(was, sizeof(was), "%s%s", g_clock_time, g_clock_date);
    UiLocalTime(&t);
    int m = t.month >= 1 && t.month <= 12 ? t.month : 1, y = t.year - (t.month < 3);
    int dow = (y + y / 4 - y / 100 + y / 400 + off[m - 1] + t.day) % 7;        /* (Sakamoto) */
    snprintf(g_clock_time, sizeof(g_clock_time), "%d:%02d %s", t.hour % 12 ? t.hour % 12 : 12, t.minute, t.hour < 12 ? "AM" : "PM");
    snprintf(g_clock_date, sizeof(g_clock_date), "%02d/%02d/%04d", t.month, t.day, t.year);
    snprintf(g_clock_short, sizeof(g_clock_short), "%.3s, %.3s %d, %d", days[dow], months[m - 1], t.day, t.year);
    snprintf(g_clock_long, sizeof(g_clock_long), "%s, %s %d, %d", days[dow], months[m - 1], t.day, t.year);
    snprintf(now, sizeof(now), "%s%s", g_clock_time, g_clock_date);
    return strcmp(was, now) != 0;
}

/* "Dean Plude": "DP" */
static bool user_look(void)
{
    char was[sizeof(g_user)], pic[sizeof(g_user_picture)];
    snprintf(was, sizeof(was), "%s", g_user);
    snprintf(pic, sizeof(pic), "%s", g_user_picture);
    SysMe(g_user, sizeof(g_user), g_user_picture, sizeof(g_user_picture));
    int n = 0;
    for (int i = 0; g_user[i] && n < 2; i++) {
        if (g_user[i] == ' ' || (i && g_user[i - 1] != ' ')) continue;
        g_initials[n++] = g_user[i] >= 'a' && g_user[i] <= 'z' ? (char)(g_user[i] - 32) : g_user[i];
    }
    g_initials[n] = '\0';
    return strcmp(was, g_user) || strcmp(pic, g_user_picture);
}

/* -----------------------------------------------------------------------
 * The theme (Settings writes it: programs/novasettings.c)
 * ----------------------------------------------------------------------- */
static int theme_now(void)
{
    char name[32];
    if (SysRegText(true, PERSONALIZE, "Theme", name, sizeof(name)))
        for (int i = 0; i < ThemeCount(); i++) if (!strcmp(name, ThemeName(i))) return i;
    return THEME_AURORA;
}

static void theme_set(int theme)
{
    g_theme = theme;
    SysShell(Aurora(), SHELL_THEME, NULL);
}

void ThemeNext(void) { SysRegSetText(PERSONALIZE, "Theme", ThemeName((g_theme + 1) % ThemeCount())); }

/* -----------------------------------------------------------------------
 * News
 * ----------------------------------------------------------------------- */
void ShellCloseAll(void)
{
    MenuClose();
    StartOpen(false);
}

static bool screens_differ(const NovaShellState *a, const NovaShellState *b)
{
    return a->monitors != b->monitors || memcmp(a->monitor, b->monitor, a->monitors * sizeof(a->monitor[0])) != 0;
}

static void open_asked(void)
{
    char what[SHELL_PATH];
    while (SysShell(0, SHELL_OPEN, what)) OpenAsked(what);
}

/* The first thing the kernel says: everything shows */
static void begin(void)
{
    theme_set(theme_now());
    clock_look();
    user_look();
    windows_look();
    DeskInit();
    DockPlace();
    StartInit();
    if (g_state.flags & SHELL_FIRST_START) FirstStart();
    UiLog("[SHELL] Desktop shell ready (%dx%d)\n", g_state.monitor[0].w, g_state.monitor[0].h);
}

static void on_news(void)
{
    static NovaShellState was;
    static bool begun;
    was = g_state;
    SysState(&g_state);
    if (g_state.monitors && g_state.monitor[0].w > 0) {
        if (!begun) {
            begun = true;
            begin();
        } else if (screens_differ(&g_state, &was)) {
            ShellCloseAll();
            DeskPlace();
            DockPlace();
        }
        if (g_state.windows != was.windows || g_state.scale != was.scale) windows_look();   /* (titles are drawn for a scale) */
        if (g_state.windows != was.windows || g_state.tray != was.tray || g_state.balloon != was.balloon ||
            ((g_state.flags ^ was.flags) & SHELL_COVERED)) DockUpdate();
        SwitcherUpdate();

        bool here = (g_state.flags & SHELL_ON_SCREEN) != 0;
        if (!here || (g_state.ask & SHELL_ASK_CLOSE)) ShellCloseAll();
        if (here && (g_state.ask & SHELL_ASK_START)) {
            MenuClose();
            StartOpen(!StartIsOpen());
        }
        if (here && (g_state.ask & SHELL_ASK_SEARCH)) {
            MenuClose();
            StartOpen(true);
        }
        if (here && (g_state.ask & SHELL_ASK_MENU)) {
            ShellCloseAll();
            MenuForWindow(g_state.menu, g_state.menu_x, g_state.menu_y);
        }
        if (here) open_asked();
    }
    if (!begun) return;
    StartNews();
    DeskNews();
    IconsNews();
    IconsForWindows();
}

/* Ten times a second (the dock's window has the timer) */
void ShellTick(void)
{
    static UINT64 settings_at, user_at;
    UINT64 now = UiTicks();
    if (clock_look()) { DockUpdate(); DeskRedraw(); }
    if (now - settings_at >= 50) {
        settings_at = now;
        int theme = theme_now();
        if (theme != g_theme) { theme_set(theme); DockPlace(); DeskRedraw(); }
    }
    if (now - user_at >= 200) {
        user_at = now;
        if (user_look()) DeskRedraw();
    }
    DeskTick();
    MenuTick();
}

int main(void)
{
    UiStay(on_news);
    return SysListen() ? WmRun() : 1;
}
