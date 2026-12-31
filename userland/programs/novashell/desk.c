/*
 * desk.c — the desktop itself: the wallpaper on every monitor, and on the
 *          primary one the icons and the Aurora theme's workspace (shell.h)
 *
 * Its windows are under every other.  The kernel keeps what they drew, so
 * they are drawn again only when something on them changed.
 */
#include "shell.h"
#include <stdio.h>
#include <string.h>

#define DESKTOP   "C:\\Desktop"
#define WALLPAPER "C:\\Windows\\Web\\Wallpaper\\Aurora-Sunrise.png"

enum { K_ICON = 1, K_NAV, K_SEARCH, K_MONTH, K_APP };

static Pane g_desk[SHELL_MONITORS];
static bool g_shown;                                       /* the picture has been read, or there is none */

/* -----------------------------------------------------------------------
 * The wallpaper: a PNG picture on drive C:, read on a thread of its own
 * ----------------------------------------------------------------------- */
static char    g_path[UI_PATH_MAX];                        /* the one chosen */
static UINT32 *g_px;
static int     g_pw, g_ph;
static struct { bool busy, done; char path[UI_PATH_MAX]; UINT32 *px; int w, h; } g_read;      /* (SysMutex: done) */

static void read_picture(void *arg)
{
    (void)arg;
    g_read.px = UiLoadPicture(g_read.path, &g_read.w, &g_read.h);
    if (!g_read.px) {
        UiLog("[WALLPAPER] %s: not a picture NovaOS can show\n", g_read.path);
        if (!g_shown && strcmp(g_read.path, WALLPAPER)) g_read.px = UiLoadPicture(WALLPAPER, &g_read.w, &g_read.h);   /* (gone: the default) */
    }
    SysMutex(true);
    g_read.done = true;
    SysMutex(false);
    UiNews();
}

/* Settings writes the choice (HKCU\Control Panel\Desktop) */
static void picture_look(void)
{
    char path[UI_PATH_MAX];
    if (g_read.busy) return;
    if (!SysRegText(true, "Control Panel\\Desktop", "Wallpaper", path, sizeof(path)) || path[1] != ':') snprintf(path, sizeof(path), "%s", WALLPAPER);
    if (!strcmp(path, g_path)) return;
    snprintf(g_path, sizeof(g_path), "%s", path);
    snprintf(g_read.path, sizeof(g_read.path), "%s", path);
    g_read.busy = true;
    if (!UiThread(read_picture, NULL)) g_read.busy = false;
}

void DeskNews(void)
{
    SysMutex(true);
    bool done = g_read.done;
    g_read.done = false;
    SysMutex(false);
    if (!done) return;
    g_read.busy = false;
    if (g_read.px) {
        UiFree(g_px);
        g_px = g_read.px;
        g_pw = g_read.w;
        g_ph = g_read.h;
        g_read.px = NULL;
    }
    if (g_shown) DeskRedraw();
    else { g_shown = true; DeskPlace(); }
}

static void wallpaper(GdiRect r)
{
    if (Aurora() && g_px) UiDrawCover(r, g_px, g_pw, g_ph);
    else ThemeDraw(g_theme, r);
    if (Aurora()) GdiAlphaFill(r, THEME_PICTURE_TINT, THEME_PICTURE_SHADE);
}

/* Safe mode: a black desktop with "Safe Mode" in its four corners, as
 * Windows shows it */
static void safe_mode(GdiRect r)
{
    static const char text[] = "Safe Mode";
    int tw = GdiTextW(text), m = 8, low = r.h - GDI_FONT_H - m - 56;       /* (above the dock) */
    GdiFillRect(r, GDI_BLACK);
    GdiTextT(m, m, text, GDI_WHITE);
    GdiTextT(r.w - tw - m, m, text, GDI_WHITE);
    GdiTextT(m, low, text, GDI_WHITE);
    GdiTextT(r.w - tw - m, low, text, GDI_WHITE);
}

/* -----------------------------------------------------------------------
 * The Aurora theme's workspace: a search box, a sidebar, a calendar and
 * shortcuts, where the screen has the room
 * ----------------------------------------------------------------------- */
static bool workspace(GdiRect r) { return Aurora() && r.w >= 900 && r.h >= 640; }

static const struct { const char *name; Glyph glyph; int app; } g_nav[] = {      /* @app -1: Start */
    { "Home", GL_FOLDER, APP_EXPLORER }, { "Apps", GL_WINDOWS, -1 }, { "Create", GL_PLUS, APP_NOTEPAD },
    { "Explore", GL_NETWORK, APP_FIREFOX }, { "Notes", GL_DOCUMENTS, APP_NOTEPAD }, { "Calendar", GL_FILE, APP_CALENDAR },
    { "Photos", GL_PICTURES, APP_PHOTOS }, { "Terminal", GL_CODE, APP_TERMINAL }, { "Settings", GL_GEAR, APP_SETTINGS },
    { "Install NovaOS", GL_PC, APP_SETUP },                /* only on the installation disc */
};
static int g_nav_sel;

static bool live(void) { return (g_state.flags & SHELL_IS_LIVE) != 0; }

static void glass(GdiRect r, int radius)
{
    NovaLayer l = GlassLayer(true);
    GdiBackdrop(r, radius, l.blur, (GdiColor)l.tint, l.tint_alpha);
    GdiRoundBorderAlpha(r, radius, GDI_WHITE, EDGE_ALPHA);
}

static void card(GdiRect r)
{
    GdiDropShadow(RECT(r.x, r.y + 4, r.w, r.h), 16, 12, 65);
    glass(r, 16);
}

static void draw_sidebar(Pane *p)
{
    int count = 9 + live(), y = 176;
    card(RECT(16, 164, 160, count * 32 + 60));
    for (int i = 0; i < count; i++) {
        if (i == 4) {
            GdiAlphaFill(RECT(28, y, 136, 1), GDI_WHITE, 24);
            GdiTextT(30, y + 5, "Pinned", SH_TEXT2);
            y += 24;
        }
        if (i == 8) {
            GdiAlphaFill(RECT(28, y + 2, 136, 1), GDI_WHITE, 24);
            y += 12;
        }
        GdiRect row = RECT(24, y, 144, 30);
        if (i == g_nav_sel) {
            GdiRoundAlpha(row, 8, GDI_WHITE, 30);
            GdiRoundRect(RECT(row.x, row.y + 7, 2, 16), 1, ACCENT, GDI_TRANSPARENT);
        }
        if (i >= 4 && i <= 7) AppDrawIcon((AppId)g_nav[i].app, 32, y + 5, 20);
        else AppDrawGlyph(g_nav[i].glyph, 32, y + 7, 16, i == g_nav_sel ? ACCENT : SH_TEXT2);
        GdiTextT(62, y + 7, g_nav[i].name, SH_TEXT);
        PaneHot(p, row, K_NAV, i);
        y += 32;
    }
}

/* The month, with today marked; any part of it opens the Calendar app */
static void draw_calendar(Pane *p, int x)
{
    static const char *const months[] = { "January", "February", "March", "April", "May", "June", "July",
                                          "August", "September", "October", "November", "December" };
    static const int offset[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    static const int lengths[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    static const char *const weekdays[] = { "S", "M", "T", "W", "T", "F", "S" };
    GdiRect r = RECT(x, 80, 232, 228);
    UiTime t;
    char text[32];
    UiLocalTime(&t);
    int month = t.month >= 1 && t.month <= 12 ? t.month : 1, y = t.year - (month < 3);
    int first = (y + y / 4 - y / 100 + y / 400 + offset[month - 1] + 1) % 7, count = lengths[month - 1];
    if (month == 2 && t.year % 4 == 0 && (t.year % 100 != 0 || t.year % 400 == 0)) count++;
    card(r);
    snprintf(text, sizeof(text), "%s %d", months[month - 1], t.year);
    GdiTextBold(x + 16, 98, text, SH_TEXT);
    for (int col = 0; col < 7; col++) GdiTextCenter(x + 12 + col * 30, 130, 30, weekdays[col], SH_TEXT2);
    for (int day = 1; day <= count; day++) {
        int cell = first + day - 1, cx = x + 12 + (cell % 7) * 30, cy = 154 + (cell / 7) * 23;
        if (day == t.day) GdiRoundRect(RECT(cx + 3, cy - 3, 24, 22), 11, ACCENT, GDI_TRANSPARENT);
        snprintf(text, sizeof(text), "%d", day);
        GdiTextCenter(cx, cy, 30, text, SH_TEXT);
    }
    PaneHot(p, r, K_MONTH, 0);
}

static void draw_workspace(Pane *p, int sw)
{
    static const struct { const char *title; AppId app; } shortcuts[] = {
        { "Browse your files", APP_EXPLORER }, { "Write a note", APP_NOTEPAD }, { "Explore the web", APP_FIREFOX },
    };
    AppDrawGlyph(GL_NOVA, 26, 22, 24, ACCENT);
    GdiTextBold(62, 27, "N O V A O S", SH_TEXT);
    GdiTextLarge(28, 60, g_clock_time, SH_TEXT);
    GdiTextT(28, 97, g_clock_short, SH_TEXT);
    GdiTextT(28, 122, "A brighter tomorrow lives", SH_TEXT2);
    GdiTextT(28, 140, "in your next idea.", SH_TEXT2);

    int bw = sw >= 1200 ? 520 : 380;
    GdiRect box = RECT((sw - bw) / 2, 18, bw, 40);
    glass(box, 20);
    AppDrawGlyph(GL_SEARCH, box.x + 14, box.y + 12, 16, SH_TEXT);
    GdiTextT(box.x + 40, box.y + 12, "Search apps, files and settings", SH_TEXT);
    GdiRoundAlpha(RECT(box.x + box.w - 74, box.y + 8, 62, 24), 6, GDI_WHITE, 24);
    GdiTextCenter(box.x + box.w - 74, box.y + 12, 62, "Ctrl + K", SH_TEXT2);
    PaneHot(p, box, K_SEARCH, 0);

    draw_sidebar(p);
    char text[128], fitted[128];
    Fit(g_user, 130, fitted, sizeof(fitted), false);
    GdiTextT(sw - 166, 28, fitted, SH_TEXT);
    GdiFillCircle(sw - 26, 36, 14, GDI_C(67, 82, 136));
    GdiTextCenter(sw - 40, 28, 28, g_initials, SH_TEXT);
    PaneHot(p, RECT(sw - 176, 18, 164, 36), K_APP, APP_SETTINGS);

    int x = sw - 252;
    draw_calendar(p, x);
    card(RECT(x, 324, 232, 228));
    AppDrawGlyph(GL_NOVA, x + 16, 340, 20, ACCENT);
    GdiTextBold(x + 46, 342, "Your workspace", SH_TEXT);
    snprintf(text, sizeof(text), "%s, %s", Greeting(), g_user);
    Fit(text, 200, fitted, sizeof(fitted), false);
    GdiTextT(x + 16, 370, fitted, SH_TEXT);
    GdiTextT(x + 16, 388, "What would you like to do?", SH_TEXT2);
    for (int i = 0; i < 3; i++) {
        GdiRect b = RECT(x + 12, 416 + i * 40, 208, 36);
        GdiRoundAlpha(b, 8, GDI_WHITE, 18);
        GdiRoundBorderAlpha(b, 8, GDI_WHITE, 30);
        AppDrawIcon(shortcuts[i].app, b.x + 8, b.y + 6, 24);
        GdiTextT(b.x + 42, b.y + 10, shortcuts[i].title, SH_TEXT);
        PaneHot(p, b, K_APP, shortcuts[i].app);
    }
}

/* -----------------------------------------------------------------------
 * The icons: the desktop's own, then what is in C:\Desktop (shortcuts
 * installers made, files saved there)
 * ----------------------------------------------------------------------- */
static const struct { const char *name, *path; int app; } g_own[] = {
    { "This PC", "C:\\", 0 }, { "Documents", "C:\\Documents", 0 }, { "Downloads", "C:\\Downloads", 0 },
    { "Pictures", "C:\\Pictures", 0 }, { "Projects", "C:\\Projects", 0 }, { "Firefox", NULL, APP_FIREFOX },
    { "Install NovaOS", NULL, APP_SETUP },                 /* last: only on the installation disc */
};
#define OWN (6 + live())
#define MAX_FILES 24
static struct { char path[UI_PATH_MAX]; bool dir; } g_file[MAX_FILES];
static int   g_nfile, g_sel = -1;
static void *g_watch;

static void read_files(void)
{
    UiDirEntry *e = NULL;
    int n = UiDirList(DESKTOP, &e);
    g_nfile = 0;
    for (int i = 0; i < n && g_nfile < MAX_FILES; i++) {
        if (e[i].name[0] == '.' || Same(e[i].name, "desktop.ini")) continue;
        UiPathJoin(g_file[g_nfile].path, UI_PATH_MAX, DESKTOP, e[i].name);
        g_file[g_nfile++].dir = e[i].dir;
    }
    UiFree(e);
}

static void cell(GdiRect r, int i, int *x, int *y)
{
    bool w = workspace(r);                                 /* (its sidebar has the desktop's own) */
    int step = w ? 72 : 96, top = w ? 180 : 24, rows = (r.h - top - (w ? 84 : 120)) / step;
    if (rows < 1) rows = 1;
    *x = (w ? 184 : 20) + (i / rows) * (w ? 88 : 100);
    *y = top + (i % rows) * step;
}

static void draw_icons(Pane *p, GdiRect r)
{
    bool ws = workspace(r);
    int size = ws ? 32 : 48, from = ws ? OWN : 0;
    for (int i = from; i < OWN + g_nfile; i++) {
        int x, y;
        char name[UI_NAME_MAX], label[64];
        cell(r, i - from, &x, &y);
        GdiRect c = RECT(x, y - 6, 88, ws ? 68 : 84);
        if (i == g_sel) GdiRoundAlpha(c, 6, GDI_WHITE, 38);
        if (i >= OWN) {
            const char *path = g_file[i - OWN].path;
            DrawPathIcon(path, g_file[i - OWN].dir, x + (88 - size) / 2, y, size);
            snprintf(name, sizeof(name), "%s", UiFileName(path));
            if (EndsWith(name, ".lnk")) name[strlen(name) - 4] = '\0';                      /* shortcuts go by their name */
        } else {
            snprintf(name, sizeof(name), "%s", g_own[i].name);
            if (!g_own[i].path) AppDrawIcon((AppId)g_own[i].app, x + 23, y + 3, 42);
            else if (!i) AppDrawPcIcon(x + 20, y, 48);
            else DrawPathIcon(g_own[i].path, true, x + 20, y, 48);
        }
        Fit(name, 86, label, sizeof(label), false);
        /* a soft blurred shadow keeps labels readable on any wallpaper */
        GdiTextShadowCenter(x, y + size + 6, 88, label, GDI_WHITE, 205);
        PaneHot(p, c, K_ICON, i);
    }
}

static void open_icon(int i)
{
    if (i >= OWN) { if (i - OWN < g_nfile) OpenPath(g_file[i - OWN].path); }
    else if (g_own[i].path) OpenFolder(g_own[i].path);
    else AppStart((AppId)g_own[i].app);
}

/* -----------------------------------------------------------------------
 * The windows
 * ----------------------------------------------------------------------- */
static void paint(WND *w)
{
    Pane *p = w->user;
    GdiRect r = WmClientRect(w);
    p->n = 0;
    if (p != &g_desk[0]) { wallpaper(r); return; }
    if (g_state.flags & SHELL_IS_SAFE) safe_mode(r); else wallpaper(r);
    IconsForDesk(true);
    if (workspace(r)) draw_workspace(p, r.w);
    draw_icons(p, r);
    IconsForDesk(false);
}

static void mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    Pane *p = w->user;
    const Hot *h = PaneAt(p, x, y);
    int kind = h ? h->kind : 0, arg = h ? h->arg : -1, sel = kind == K_ICON ? arg : -1;
    bool right = msg == WM_MOUSE_RUP, dbl = msg == WM_MOUSE_DBLCLK;
    if (msg != WM_MOUSE_DOWN && !dbl && !right) return;
    if (!right && (StartIsOpen() || MenuIsOpen())) { ShellCloseAll(); return; }         /* a press beside it closes it */
    ShellCloseAll();
    if (sel != g_sel && (sel >= 0 || !kind)) { g_sel = sel; UiRedraw(w); }
    if (right) {
        int mon = (int)(p - g_desk);
        x += g_state.monitor[mon].x;
        y += g_state.monitor[mon].y;
        if (sel < 0) MenuForDesktop(x, y);
        else if (sel >= OWN) MenuForIcon(g_file[sel - OWN].path, 0, false, x, y);
        else MenuForIcon(g_own[sel].path, g_own[sel].app, g_own[sel].path != NULL, x, y);
        return;
    }
    switch (kind) {
    case K_ICON:     if (dbl) open_icon(arg); break;
    case K_SEARCH:   StartOpen(true); break;
    case K_MONTH: AppToggle(APP_CALENDAR); break;
    case K_APP:      AppToggle((AppId)arg); break;
    case K_NAV:
        g_nav_sel = arg;
        UiRedraw(w);
        if (g_nav[arg].app < 0) StartOpen(true);
        else AppToggle((AppId)g_nav[arg].app);
        break;
    }
}

void DeskPlace(void)
{
    static const NovaLayer look = { .layer = LAYER_DESKTOP, .quiet = 1 };
    if (!g_shown) return;                                  /* (DeskNews does, with the picture) */
    for (int i = 0; i < SHELL_MONITORS; i++) {
        PaneClose(&g_desk[i]);
        if (i >= (int)g_state.monitors) continue;
        if (!PaneOpen(&g_desk[i], "Desktop", i, RECT(0, 0, g_state.monitor[i].w, g_state.monitor[i].h), &look)) continue;
        g_desk[i].w->on_paint = paint;
        g_desk[i].w->on_mouse = mouse;
        g_desk[i].w->hover = false;
        WmShow(g_desk[i].w);
    }
}

void DeskRedraw(void) { for (int i = 0; i < SHELL_MONITORS; i++) PaneRedraw(&g_desk[i]); }

void DeskInit(void)
{
    read_files();
    g_watch = UiWatch(DESKTOP);
    picture_look();
    if (!g_read.busy) { g_shown = true; DeskPlace(); }
}

void DeskTick(void)
{
    static int turn;
    if (++turn % 5) return;                                /* twice a second */
    picture_look();
    if (!g_watch && (g_watch = UiWatch(DESKTOP))) { read_files(); PaneRedraw(&g_desk[0]); }       /* (the folder was made) */
    if (UiWatchChanged(g_watch)) {
        read_files();
        g_sel = -1;
        IconsLookAgain();
        PaneRedraw(&g_desk[0]);
    }
}
