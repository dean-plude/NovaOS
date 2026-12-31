/*
 * menu.c — the shell's menus: a window that takes the keyboard while it
 *          shows (shell.h)
 */
#include "shell.h"
#include <stdio.h>
#include <string.h>

#define MENU_MAX 20
#define MENU_W   232
#define ROW      32
#define MARGIN   20                                        /* round it, for its shadow */

typedef struct {
    char    label[64];
    MenuAct act;
    int     arg, arg2;
    char    text[UI_PATH_MAX];
    bool    sep;
} Item;
static Item   g_it[MENU_MAX];
static int    g_n;
static Pane   g_menu;
static UINT64 g_lost;                                      /* since when none of these windows has the keyboard; 0 one has */
static NovaShellTasks g_tasks;                             /* what a window's menu shows of its program's */

void MenuBegin(void) { MenuClose(); g_n = 0; }

void MenuAdd(const char *label, MenuAct act, int arg, int arg2, const char *text, bool sep)
{
    if (g_n >= MENU_MAX) return;
    Item *m = &g_it[g_n++];
    m->act = act;
    m->arg = arg;
    m->arg2 = arg2;
    m->sep = sep && g_n > 1;
    snprintf(m->label, sizeof(m->label), "%s", label);
    snprintf(m->text, sizeof(m->text), "%s", text ? text : "");
}

/* -----------------------------------------------------------------------
 * What an item does
 * ----------------------------------------------------------------------- */
/* Task @i of the jump list that the menu showed */
static void jump(int i)
{
    if (i >= g_tasks.njump) return;
    const char *title = g_tasks.jump[i].title, *path = g_tasks.jump[i].path, *args = g_tasks.jump[i].args;
    char cmd[600], dir[UI_PATH_MAX];
    if (!UiFileExists(path)) { UiLog("[DOCK] jump task %s: no program %s\n", title, path); return; }
    snprintf(cmd, sizeof(cmd), "\"%s\"%s%s", path, args[0] ? " " : "", args);
    UiLog("[DOCK] jump task %s: %s\n", title, cmd);
    snprintf(dir, sizeof(dir), "%s", path);
    char *end = strrchr(dir, '\\');
    if (end) end[end - dir == 2 ? 1 : 0] = '\0';
    int app = AppForProgram(path);
    if (app >= 0 && app != APP_FIREFOX) AppStart((AppId)app);
    else RunCommand(path, cmd, dir);
}

static void run(const Item *m)
{
    const NovaShellWindow *w;
    switch (m->act) {
    case MA_OPEN:         OpenPath(m->text); break;
    case MA_TERMINAL:     TerminalAt(m->text[0] ? m->text : NULL, NULL); break;
    case MA_SETTINGS:     OpenSettings(m->text); break;
    case MA_APP:          AppStart((AppId)m->arg); break;
    case MA_CLOSE_APP:    if ((w = WindowOfApp((AppId)m->arg))) WindowDo(w->id, SHELL_DO_CLOSE); break;
    case MA_WINDOW:       WindowDo(m->arg, m->arg2); break;
    case MA_SHOW_DESKTOP: SysShell(0, SHELL_SHOW_DESKTOP, NULL); break;
    case MA_THEME_NEXT:   ThemeNext(); break;
    case MA_SLEEP:        SysSleep(); break;
    case MA_RESTART:      SysRestart(); break;
    case MA_SHUTDOWN:     SysShutDown(); break;
    case MA_LOCK:         SysLock(); break;
    case MA_SIGN_OUT:     SysSignOut(); break;
    case MA_SWITCH_USER:  SysShell((unsigned)m->arg, SHELL_SWITCH_USER, NULL); break;
    case MA_JUMP:         jump(m->arg2); break;
    case MA_THUMB:        SysShell((unsigned)m->arg, SHELL_THUMB_CLICK, (void *)(uintptr_t)m->arg2); break;
    default: break;
    }
}

static void pick(int i)
{
    static Item it;
    it = g_it[i];
    ShellCloseAll();                                       /* (the keyboard goes back to the window that had it) */
    run(&it);
}

/* -----------------------------------------------------------------------
 * Its window
 * ----------------------------------------------------------------------- */
static int height(void)
{
    int h = 8 + g_n * ROW;
    for (int i = 0; i < g_n; i++) if (g_it[i].sep) h += 9;
    return h;
}

static void paint(WND *w)
{
    Pane *p = w->user;
    GdiRect box = RECT(MARGIN, MARGIN, MENU_W, height());
    p->n = 0;
    GdiDropShadowAround(RECT(box.x, box.y + 3, box.w, box.h), 8, 14, 80, box, 8);
    GdiRoundRect(box, 8, POP_BG, POP_LINE);
    int y = box.y + 4;
    for (int i = 0; i < g_n; i++) {
        char label[64];
        if (g_it[i].sep) {
            GdiFillRect(RECT(box.x + 10, y + 4, MENU_W - 20, 1), POP_LINE);
            y += 9;
        }
        GdiRect row = RECT(box.x + 4, y, MENU_W - 8, ROW);
        if (Over(p, 1, i)) GdiRoundRect(row, 5, POP_HOVER, GDI_TRANSPARENT);
        Fit(g_it[i].label, MENU_W - 32, label, sizeof(label), false);
        GdiTextT(box.x + 16, y + (ROW - GDI_FONT_H) / 2, label, POP_TEXT);
        PaneHot(p, row, 1, i);
        y += ROW;
    }
}

static void mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    Pane *p = w->user;
    if (PaneHover(p, msg, x, y)) UiRedraw(w);
    const Hot *h = msg == WM_MOUSE_DOWN || msg == WM_MOUSE_DBLCLK ? PaneAt(p, x, y) : NULL;
    if (h) pick(h->arg);
}

static void key(WND *w, const KeyEvent *k)
{
    Pane *p = w->user;
    int at = p->over_kind ? p->over_arg : -1;
    if (k->scancode == KEY_ESC && !k->extended) MenuClose();
    else if (k->extended && (k->scancode == KEY_UP || k->scancode == KEY_DOWN)) {
        p->over_kind = 1;
        p->over_arg = k->scancode == KEY_DOWN ? (at + 1) % g_n : (at <= 0 ? g_n : at) - 1;
        UiRedraw(w);
    } else if (k->ch == '\n' && at >= 0 && at < g_n) pick(at);
}

void MenuShow(int x, int y, bool up)
{
    int mon = 0, h = height();
    if (!g_n) return;
    for (int i = 0; i < (int)g_state.monitors; i++) {
        NovaShellRect m = g_state.monitor[i];
        if (UiHit(RECT(m.x, m.y, m.w, m.h), x, y)) mon = i;
    }
    NovaShellRect m = g_state.monitor[mon];
    x -= m.x;
    y -= m.y;
    if (x + MENU_W > m.w - 4) x = m.w - 4 - MENU_W;
    if (up || y + h > m.h - 4) y -= h;
    if (y < 4) y = 4;
    if (x < 4) x = 4;
    NovaLayer look = PlainLayer(false);
    look.rect[0] = (NovaLayerRect){ MARGIN, MARGIN, MENU_W, h };
    if (!PaneOpen(&g_menu, "Menu", mon, RECT(x - MARGIN, y - MARGIN, MENU_W + 2 * MARGIN, h + 2 * MARGIN), &look)) return;
    g_menu.w->on_paint = paint;
    g_menu.w->on_mouse = mouse;
    g_menu.w->on_key = key;
    WmShow(g_menu.w);
    DockUpdate();                                          /* (its tooltip goes) */
}

bool MenuIsOpen(void) { return g_menu.w != NULL; }

void MenuClose(void)
{
    if (!g_menu.w) return;
    PaneClose(&g_menu);
    DockUpdate();
}

void MenuLost(void) { g_lost = UiTicks(); }

void MenuTick(void)
{
    if (!g_lost || UiTicks() - g_lost < 10 || (g_menu.w && !g_menu.seen)) return;   /* (a new menu is about to have it) */
    g_lost = 0;
    if (g_menu.w && g_menu.w->active) return;
    if (!StartIsActive()) ShellCloseAll();
    else MenuClose();
}

/* -----------------------------------------------------------------------
 * The menus there are
 * ----------------------------------------------------------------------- */
/* The window's own items (Restore ... Close), with a line above them if @sep */
static void window_items(const NovaShellWindow *w, bool sep)
{
    bool can_min = (w->flags & SHELL_W_CAN_MIN) != 0, can_tile = (w->flags & SHELL_W_CAN_TILE) != 0;
    bool max = (w->flags & SHELL_W_MAXIMIZED) != 0;
    if (can_tile && (max || (w->flags & SHELL_W_SNAPPED))) { MenuAdd("Restore", MA_WINDOW, w->id, SHELL_DO_RESTORE, NULL, sep); sep = false; }
    if (can_tile && !max) { MenuAdd("Maximize", MA_WINDOW, w->id, SHELL_DO_MAXIMIZE, NULL, sep); sep = false; }
    if (can_tile) MenuAdd("Snap left", MA_WINDOW, w->id, SHELL_DO_LEFT, NULL, false);
    if (can_tile) MenuAdd("Snap right", MA_WINDOW, w->id, SHELL_DO_RIGHT, NULL, false);
    if (can_min) { MenuAdd("Minimize", MA_WINDOW, w->id, SHELL_DO_MINIMIZE, NULL, sep); sep = false; }
    MenuAdd("Close", MA_WINDOW, w->id, SHELL_DO_CLOSE, NULL, sep || can_min);
}

void MenuForWindow(int id, int x, int y)
{
    const NovaShellWindow *w = WindowById(id);
    if (!w) return;
    MenuBegin();
    window_items(w, false);
    MenuShow(x, y, false);
}

/* The dock's menu for window @w: its thumbnail toolbar's buttons
 * (ITaskbarList3::ThumbBarAddButtons: a player's Previous, Play, Next),
 * its program's jump list tasks (ICustomDestinationList::AddUserTasks),
 * then the window's own items */
void MenuForTask(const NovaShellWindow *w, int x, int y)
{
    MenuBegin();
    if (!SysShell((unsigned)w->id, SHELL_TASKS, &g_tasks)) memset(&g_tasks, 0, sizeof(g_tasks));
    for (int i = 0; i < g_tasks.nthumb; i++) {
        char label[48];
        snprintf(label, sizeof(label), "%s", g_tasks.thumb[i].tip);
        if (!label[0]) snprintf(label, sizeof(label), "Button %u", g_tasks.thumb[i].id + 1);
        MenuAdd(label, MA_THUMB, w->id, (int)g_tasks.thumb[i].id, NULL, false);
    }
    for (int i = 0; i < g_tasks.njump; i++)
        MenuAdd(g_tasks.jump[i].title[0] ? g_tasks.jump[i].title : g_tasks.jump[i].path, MA_JUMP, w->id, i, NULL, i == 0);
    window_items(w, true);
    MenuShow(x, y, true);
}

void MenuForApp(AppId id, int x, int y)
{
    const AppInfo *a = AppGetInfo(id);
    bool open = WindowOfApp(id) != NULL;
    char label[64];
    MenuBegin();
    snprintf(label, sizeof(label), open && a->multi ? "New %s window" : "Open %s", a->name);
    MenuAdd(label, MA_APP, (int)id, 0, NULL, false);
    if (open) MenuAdd("Close window", MA_CLOSE_APP, (int)id, 0, NULL, true);
    MenuShow(x, y, true);
}

static void power_items(bool sep)
{
    if (g_state.flags & SHELL_CAN_SLEEP) { MenuAdd("Sleep", MA_SLEEP, 0, 0, NULL, sep); sep = false; }
    MenuAdd("Restart", MA_RESTART, 0, 0, NULL, sep);
    MenuAdd("Shut down", MA_SHUTDOWN, 0, 0, NULL, false);
}

void MenuForStart(int x, int y)
{
    MenuBegin();
    MenuAdd("Terminal", MA_APP, APP_TERMINAL, 0, NULL, false);
    MenuAdd("File Explorer", MA_APP, APP_EXPLORER, 0, NULL, false);
    MenuAdd("Settings", MA_APP, APP_SETTINGS, 0, NULL, false);
    MenuAdd("Task Manager", MA_APP, APP_TASKMGR, 0, NULL, false);
    MenuAdd("Show desktop", MA_SHOW_DESKTOP, 0, 0, NULL, true);
    power_items(true);
    MenuShow(x, y, true);
}

void MenuForPower(int x, int y)
{
    MenuBegin();
    power_items(false);
    MenuShow(x, y, true);
}

/* Windows 11's account menu: settings, lock, sign out, the other accounts */
void MenuForUser(int x, int y)
{
    static SysAccount other[15];
    MenuBegin();
    MenuAdd("Change account settings", MA_SETTINGS, 0, 0, "accounts", false);
    MenuAdd("Lock", MA_LOCK, 0, 0, NULL, false);
    MenuAdd("Sign out", MA_SIGN_OUT, 0, 0, NULL, false);
    int n = SysOthers(other, 15);
    for (int i = 0; i < n; i++) {
        char label[80];
        snprintf(label, sizeof(label), "%s%s", other[i].name, other[i].signed_in ? " (signed in)" : "");
        MenuAdd(label, MA_SWITCH_USER, (int)other[i].rid, 0, NULL, i == 0);
    }
    MenuShow(x, y, true);
}

void MenuForDesktop(int x, int y)
{
    MenuBegin();
    MenuAdd("Open Terminal", MA_TERMINAL, 0, 0, NULL, false);
    MenuAdd("Open File Explorer", MA_OPEN, 0, 0, "C:\\", false);
    MenuAdd("Show desktop", MA_SHOW_DESKTOP, 0, 0, NULL, true);
    MenuAdd("Next wallpaper", MA_THEME_NEXT, 0, 0, NULL, true);
    MenuAdd("Personalize", MA_SETTINGS, 0, 0, "personalization", false);
    MenuAdd("Display settings", MA_SETTINGS, 0, 0, "display", false);
    MenuShow(x, y, false);
}

void MenuForIcon(const char *path, int app, bool folder, int x, int y)
{
    MenuBegin();
    if (path) MenuAdd("Open", MA_OPEN, 0, 0, path, false);
    else MenuAdd("Open", MA_APP, app, 0, NULL, false);
    if (folder) MenuAdd("Open in Terminal", MA_TERMINAL, 0, 0, path, false);
    MenuShow(x, y, false);
}
