/*
 * start.c — Start: pinned apps, installed programs and what was opened
 *           last; and, once something is typed, the apps, programs,
 *           settings, folders and files whose names have it (shell.h)
 *
 * The programs are looked for each time it opens, and the files' names
 * soon after, on threads of their own; what is there from the last time
 * shows until then.  Enter waits for them.
 */
#include "shell.h"
#include <novasettings.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { K_APP = 1, K_PROG, K_RECENT, K_RESULT, K_USER, K_POWER };

#define MARGIN_X 26                                        /* round it, for its shadow */
#define MARGIN_Y 22

static Pane g_start;
static char g_query[48];
static int  g_len, g_sel;                                  /* the result chosen */
static bool g_enter;                                       /* Enter waits for the programs, or the files */

/* -----------------------------------------------------------------------
 * The programs (a thread's work)
 * ----------------------------------------------------------------------- */
typedef struct {
    char name[64], path[UI_PATH_MAX];
    char logo[UI_PATH_MAX];                                /* a packaged app's tile logo (the manifest's), or "" */
    bool hidden, link, pkg;
} Prog;
/* (room for every one a full C:\Programs holds, so search finds the last ones too) */
#define MAX_PROGS 256
typedef struct { int n; Prog p[MAX_PROGS]; } Progs;
static Progs g_lists[2], *g_progs = &g_lists[0];           /* the other one is the thread's */
static bool  g_looking, g_look_again, g_looked;            /* (SysMutex) a thread is at it; ... and is to start over; it is done */

static Progs *g_new;                                       /* the thread's */

static Prog *add(const char *name, const char *path)
{
    if (g_new->n >= MAX_PROGS) return NULL;
    Prog *p = &g_new->p[g_new->n++];
    memset(p, 0, sizeof(*p));
    snprintf(p->name, sizeof(p->name), "%s", name);
    snprintf(p->path, sizeof(p->path), "%s", path);
    return p;
}

/* Shortcuts installers put in the Start menu's Programs folder (and one
 * level of folders below it) */
static void find_links(const char *dir, int depth)
{
    UiDirEntry *e = NULL;
    int n = UiDirList(dir, &e);
    for (int i = 0; i < n; i++) {
        static Link l;
        char path[UI_PATH_MAX], name[UI_NAME_MAX];
        UiPathJoin(path, sizeof(path), dir, e[i].name);
        if (e[i].dir) { if (depth < 1) find_links(path, depth + 1); continue; }
        if (!EndsWith(e[i].name, ".lnk") || !LinkRead(path, &l) || !UiFileExists(l.target)) continue;
        snprintf(name, sizeof(name), "%s", e[i].name);
        name[strlen(name) - 4] = '\0';
        Prog *p = add(name, path);
        if (p) { p->link = true; p->hidden = Find(name, "uninstall") == 0; }
    }
    UiFree(e);
}

static void package(const char *name, const char *exe, const char *logo)
{
    Prog *p = UiFileExists(exe) ? add(name, exe) : NULL;
    if (!p) return;
    p->pkg = true;
    snprintf(p->logo, sizeof(p->logo), "%s", logo);
}

static void look(void)
{
    /* Programs in C:\Windows\System32 that Start lists by name, as Windows
     * lists Calculator and its Windows Tools */
    static const struct { const char *name, *path; } tools[] = {
        { "Calculator", "C:\\Windows\\System32\\calc.exe" }, { "Device Manager", "C:\\Windows\\System32\\devmgmt.exe" },
        { "Event Viewer", "C:\\Windows\\System32\\eventvwr.exe" }, { "Disk Management", "C:\\Windows\\System32\\diskmgmt.exe" },
    };
    g_new->n = 0;
    find_links("C:\\AppData\\Roaming\\Start Menu\\Programs", 0);        /* installed apps first */
    SysPackages(package);                                                 /* ... and packaged apps */
    for (int i = 0; i < 4; i++) if (UiFileExists(tools[i].path)) add(tools[i].name, tools[i].path);
    UiDirEntry *e = NULL;
    int n = UiDirList("C:\\Programs", &e);
    for (int i = 0; i < n; i++) {
        char path[UI_PATH_MAX], name[UI_NAME_MAX];
        snprintf(name, sizeof(name), "%s", e[i].name);
        if (e[i].dir) {                                                   /* C:\Programs\NAME\NAME.exe */
            snprintf(path, sizeof(path), "C:\\Programs\\%s\\%s.exe", name, name);
            if (!UiFileExists(path)) continue;
        } else if (EndsWith(name, ".exe")) {
            UiPathJoin(path, sizeof(path), "C:\\Programs", name);
            name[strlen(name) - 4] = '\0';
        } else continue;
        if (AppForProgram(path) >= 0) continue;                           /* has its own tile */
        Prog *p = add(name, path);
        /* self-tests and fault demos stay out of the grid (search finds them) */
        if (p) p->hidden = EndsWith(name, "test") || !strcmp(name, "crash") || !strcmp(name, "spin") || !strcmp(name, "threads");
    }
    UiFree(e);
}

static void looker(void *arg)
{
    (void)arg;
    bool again;
    do {
        look();
        SysMutex(true);
        again = g_look_again;
        g_look_again = false;
        g_looked = !again;
        SysMutex(false);
    } while (again);
    UiNews();
}

/* The programs are the thread's until StartNews takes them */
static void look_for_programs(void)
{
    SysMutex(true);
    bool busy = g_looking && !g_looked;
    if (busy) g_look_again = true;
    bool start = !g_looking;
    g_looking = true;
    SysMutex(false);
    if (!start) return;
    g_new = g_progs == &g_lists[0] ? &g_lists[1] : &g_lists[0];
    if (!UiThread(looker, NULL)) g_looking = false;
}

static void launch(int i)
{
    if (i < 0 || i >= g_progs->n) return;
    const Prog *p = &g_progs->p[i];
    if (p->link) { OpenPath(p->path); return; }
    if (p->pkg) {                                          /* a packaged app: by its program's path, in its folder */
        char cmd[UI_PATH_MAX + 4];
        snprintf(cmd, sizeof(cmd), "\"%s\"", p->path);
        UiLog("[START] %s: a packaged app\n", p->name);
        RunProgram(p->path, cmd);
    } else RunProgram(p->path, p->name);
}

static void draw_prog(int i, int x, int y, int size)
{
    const Prog *p = &g_progs->p[i];
    if (p->logo[0]) DrawPathIcon(p->logo, false, x, y, size);
    else if (p->link) DrawPathIcon(p->path, false, x, y, size);
    else DrawProgramIcon(p->path, x, y, size);
}

/* -----------------------------------------------------------------------
 * The files' names (a thread's work): all of C:, but for Windows and
 * Programs, whose files would drown the results
 * ----------------------------------------------------------------------- */
#define DEPTH     7
#define MAX_FILES 50000
typedef struct { char *text; size_t len, cap; int n; } Names;            /* 'd' or 'f', the path and a NUL for each */
static Names  g_names, g_names_new;
static bool   g_indexing, g_indexed;                       /* (SysMutex) */
static UINT64 g_indexed_at;

static bool keep(Names *t, char kind, const char *path)
{
    size_t n = strlen(path) + 2;
    if (t->n >= MAX_FILES) return false;
    if (t->len + n > t->cap) {
        size_t cap = t->cap ? 2 * t->cap : 65536;
        while (cap < t->len + n) cap *= 2;
        char *more = realloc(t->text, cap);
        if (!more) return false;
        t->text = more;
        t->cap = cap;
    }
    t->text[t->len] = kind;
    memcpy(t->text + t->len + 1, path, n - 1);
    t->len += n;
    t->n++;
    return true;
}

static void walk(const char *dir, int depth)
{
    UiDirEntry *e = NULL;
    int n = UiDirList(dir, &e);
    for (int i = 0; i < n; i++) {
        char *path = malloc(UI_PATH_MAX);
        if (!path) break;
        UiPathJoin(path, UI_PATH_MAX, dir, e[i].name);
        bool system = depth == 1 && (Same(e[i].name, "Windows") || Same(e[i].name, "Programs"));
        if (!system && keep(&g_names_new, e[i].dir ? 'd' : 'f', path) && e[i].dir && depth < DEPTH) walk(path, depth + 1);
        free(path);
    }
    UiFree(e);
}

static void indexer(void *arg)
{
    (void)arg;
    g_names_new.len = 0;
    g_names_new.n = 0;
    walk("C:\\", 1);
    SysMutex(true);
    g_indexed = true;
    SysMutex(false);
    UiNews();
}

static void index_files(void)
{
    if (g_indexing || (g_names.n && UiTicks() - g_indexed_at < 200)) return;
    g_indexing = true;
    if (!UiThread(indexer, NULL)) g_indexing = false;
}

/* -----------------------------------------------------------------------
 * Search
 * ----------------------------------------------------------------------- */
typedef enum { R_APP, R_PROG, R_SETTING, R_FOLDER, R_FILE } Kind;
#define MAX_RESULTS 9
static struct {
    Kind kind;
    int  arg;                                              /* the app, program or Settings page */
    char name[64], sub[UI_PATH_MAX];                       /* sub: the path for folders and files */
    int  score;                                            /* lower is better */
} g_res[MAX_RESULTS];
static int g_nres;

static void result(Kind kind, int arg, const char *name, const char *sub, int score)
{
    /* keep the best MAX_RESULTS, ordered by score (stable) */
    int pos = g_nres;
    while (pos > 0 && g_res[pos - 1].score > score) pos--;
    if (pos >= MAX_RESULTS) return;
    int last = g_nres < MAX_RESULTS ? g_nres : MAX_RESULTS - 1;
    for (int i = last; i > pos; i--) g_res[i] = g_res[i - 1];
    g_res[pos].kind = kind;
    g_res[pos].arg = arg;
    snprintf(g_res[pos].name, sizeof(g_res[0].name), "%s", name);
    snprintf(g_res[pos].sub, sizeof(g_res[0].sub), "%s", sub);
    g_res[pos].score = score;
    if (g_nres < MAX_RESULTS) g_nres++;
}

/* 0: name starts with what is typed, 1: a word does, 2: anywhere; -1: no */
static int match(const char *name)
{
    int at = Find(name, g_query);
    if (at <= 0) return at;
    char before = name[at - 1];
    return before == ' ' || before == '-' || before == '_' || before == '.' ? 1 : 2;
}

static int match_keys(const char *name, const char *keys)
{
    int m = match(name);
    return m < 0 && Find(keys, g_query) >= 0 ? 2 : m;
}

static void search(void)
{
    int m;
    g_nres = 0;
    g_sel = 0;
    if (!g_len) return;
    for (int i = 0; i < APP_COUNT; i++) {
        const AppInfo *a = AppGetInfo((AppId)i);
        if (a->builtin && (m = match(a->name)) >= 0) result(R_APP, i, a->name, "App", m);     /* (placeholders aren't real apps) */
    }
    for (int i = 0; i < g_progs->n; i++)
        if ((m = match(g_progs->p[i].name)) >= 0) result(R_PROG, i, g_progs->p[i].name, g_progs->p[i].path, 10 + m);
    for (int i = 0; i < SETTINGS_PAGES; i++)
        if ((m = match_keys(g_settings_pages[i].name, g_settings_pages[i].keys)) >= 0) result(R_SETTING, i, g_settings_pages[i].name, "Settings", 20 + m);
    if ((m = match_keys("Add an account", "add account user other new")) >= 0) result(R_SETTING, -1, "Add an account", "Settings", 20 + m);
    const char *t = g_names.text;
    for (int i = 0; i < g_names.n; i++, t += strlen(t) + 1)
        if ((m = match(UiFileName(t + 1))) >= 0) result(*t == 'd' ? R_FOLDER : R_FILE, 0, UiFileName(t + 1), t + 1, (*t == 'd' ? 30 : 40) + m);
}

static void open_result(int i)
{
    if (i < 0 || i >= g_nres) return;
    char uri[40];
    switch (g_res[i].kind) {
    case R_APP:  AppStart((AppId)g_res[i].arg); break;
    case R_PROG: launch(g_res[i].arg); break;
    case R_SETTING:
        snprintf(uri, sizeof(uri), "%s", g_res[i].arg < 0 ? "accounts /add" : g_settings_pages[g_res[i].arg].uri);
        if (g_res[i].arg >= 0) uri[strcspn(uri, " ")] = '\0';                               /* (its first name) */
        OpenSettings(uri);
        break;
    default: OpenPath(g_res[i].sub); break;
    }
}

/* What Enter opens is known: a program is there before any file, so only
 * without one are the files waited for */
static bool settled(void)
{
    SysMutex(true);
    bool programs = !g_looking, files = !g_indexing;
    SysMutex(false);
    return programs && (files || (g_nres && g_res[g_sel].kind < R_FOLDER));
}

static void enter(void)
{
    g_enter = false;
    if (!g_len) return;
    if (!settled()) { g_enter = true; return; }
    if (!g_nres) return;
    int sel = g_sel;
    StartOpen(false);
    open_result(sel);
}

/* -----------------------------------------------------------------------
 * Drawing
 * ----------------------------------------------------------------------- */
static void light(Pane *p, GdiRect r, int kind, int arg)
{
    if (Over(p, kind, arg)) GdiRoundAlpha(r, 8, GDI_WHITE, HOVER_ALPHA);
    PaneHot(p, r, kind, arg);
}

static void draw_box(GdiRect r)
{
    GdiRoundRect(r, r.h / 2, SH_FIELD, SH_LINE);
    AppDrawGlyph(GL_SEARCH, r.x + 12, r.y + (r.h - 16) / 2, 16, SH_TEXT2);
    int tx = r.x + 36, ty = r.y + (r.h - GDI_FONT_H) / 2;
    GdiFillRect(RECT(tx + (g_len ? GdiTextW(g_query) + 1 : 0), ty - 1, 2, GDI_FONT_H + 2), ACCENT);          /* the caret */
    if (g_len) GdiTextT(tx, ty, g_query, SH_TEXT);
    else GdiTextT(tx + 6, ty, "Type to search apps, programs, settings and files", SH_TEXT2);
}

static void draw_results(Pane *p, int x, int y, int w)
{
    static const char *const kinds[] = { "App", "Program", "Settings", "Folder" };
    if (!g_nres) {
        bool wait = !settled();
        GdiTextBold(x, y, wait ? "Searching" : "No results", SH_TEXT);
        if (!wait) GdiTextT(x, y + 24, "Nothing on this PC matches that name.", SH_TEXT2);
        return;
    }
    GdiTextBold(x, y, "Best matches", SH_TEXT);
    y += 26;
    for (int i = 0; i < g_nres; i++, y += 48) {
        GdiRect row = RECT(x - 8, y, w + 16, 46);
        Kind k = g_res[i].kind;
        char buf[128], sub[UI_PATH_MAX + 40];
        if (i == g_sel) { GdiRoundRect(row, 8, SH_SELECT, SH_LINE); PaneHot(p, row, K_RESULT, i); }
        else light(p, row, K_RESULT, i);
        switch (k) {
        case R_APP:     AppDrawIcon((AppId)g_res[i].arg, x, y + 7, 32); break;
        case R_PROG:    draw_prog(g_res[i].arg, x, y + 7, 32); break;
        case R_SETTING: AppDrawIcon(APP_SETTINGS, x, y + 7, 32); break;
        default:        DrawPathIcon(g_res[i].sub, k == R_FOLDER, x, y + 7, 32); break;
        }
        Fit(g_res[i].name, w - 60, buf, sizeof(buf), true);
        GdiTextBold(x + 44, y + 6, buf, SH_TEXT);
        const char *kind = k == R_FILE ? FileTypeText(g_res[i].sub, false) : kinds[k];
        if (k == R_APP || k == R_SETTING) snprintf(sub, sizeof(sub), "%s", kind);
        else snprintf(sub, sizeof(sub), "%s  -  %s", kind, g_res[i].sub);
        Fit(sub, w - 60, buf, sizeof(buf), false);
        GdiTextT(x + 44, y + 24, buf, SH_TEXT2);
    }
    GdiTextT(x, y + 8, "Enter opens the highlighted item.  Up/Down to choose, Esc to clear.", SH_TEXT2);
}

#define MAX_RECENT 6
static char g_recent[MAX_RECENT][UI_PATH_MAX];             /* the files, as they were when it opened */
static bool g_recent_dir[MAX_RECENT];
static int  g_nrecent;

static void draw_home(Pane *p, int x, int y, int w, int bottom)
{
    static const struct { AppId id; const char *name; } pinned[] = {
        { APP_TERMINAL, "Terminal" }, { APP_EXPLORER, "Files" }, { APP_NOTEPAD, "Notepad" }, { APP_SETTINGS, "Settings" },
        { APP_CALENDAR, "Calendar" }, { APP_FIREFOX, "Firefox" }, { APP_STORE, "Store" },
    };
    enum { N = sizeof(pinned) / sizeof(pinned[0]) };
    int col = w / N;
    GdiTextBold(x, y, "Pinned", SH_TEXT);
    y += 28;
    for (int i = 0; i < N; i++) {
        int cx = x + i * col;
        light(p, RECT(cx, y - 4, col, 78), K_APP, pinned[i].id);
        AppDrawIcon(pinned[i].id, cx + (col - 44) / 2, y + 2, 44);
        GdiTextCenter(cx, y + 52, col, pinned[i].name, SH_TEXT);
    }
    y += 96;

    int per_row = 6, k = 0;
    for (int i = 0; i < g_progs->n && k < 2 * per_row; i++) {
        if (g_progs->p[i].hidden) continue;
        if (!k) {
            GdiTextBold(x, y, "Programs", SH_TEXT);
            GdiTextT(x + w - GdiTextW("installed"), y + 1, "installed", SH_TEXT2);
            y += 28;
        }
        int cx = x + (k % per_row) * col, cy = y + (k / per_row) * 72;
        char name[64];
        light(p, RECT(cx, cy - 4, col, 68), K_PROG, i);
        draw_prog(i, cx + (col - 36) / 2, cy + 2, 36);
        Fit(g_progs->p[i].name, col - 8, name, sizeof(name), false);
        GdiTextCenter(cx, cy + 42, col, name, SH_TEXT);
        k++;
    }
    if (k) y += ((k + per_row - 1) / per_row) * 72 + 14;

    /* Apps you opened, and documents and folders */
    AppId apps[4];
    int na = RecentApps(apps, 4), half = w / 2;
    GdiTextBold(x, y, "Recent", SH_TEXT);
    y += 28;
    if (!na && !g_nrecent) GdiTextT(x, y, "Apps, folders and documents you open will show up here.", SH_TEXT2);
    for (int i = 0; i < na + g_nrecent; i++) {
        int cx = x + (i % 2) * half, cy = y + (i / 2) * 44;
        GdiRect cell = RECT(cx - 6, cy - 4, half - 8, 42);
        char name[128], sub[UI_PATH_MAX], in[UI_PATH_MAX];
        if (cy + 40 > bottom) break;
        if (i < na) {
            light(p, cell, K_APP, apps[i]);
            AppDrawIcon(apps[i], cx, cy + 2, 30);
            snprintf(name, sizeof(name), "%s", AppGetInfo(apps[i])->name);
            snprintf(sub, sizeof(sub), "App");
        } else {
            const char *path = g_recent[i - na], *at = UiFileName(path);
            light(p, cell, K_RECENT, i - na);
            DrawPathIcon(path, g_recent_dir[i - na], cx, cy + 2, 30);
            Fit(at, half - 60, name, sizeof(name), false);
            int n = (int)(at - path) - 1;
            snprintf(in, sizeof(in), "%.*s", n > 2 ? n : 3, path);
            Fit(in, half - 60, sub, sizeof(sub), false);
        }
        GdiTextT(cx + 40, cy + 2, name, SH_TEXT);
        GdiTextT(cx + 40, cy + 19, sub, SH_TEXT2);
    }
}

static void paint(WND *w)
{
    static const struct { Glyph g; int kind, arg; } foot[] = {
        { GL_FOLDER, K_APP, APP_EXPLORER }, { GL_GEAR, K_APP, APP_SETTINGS }, { GL_POWER, K_POWER, 0 },
    };
    Pane *p = w->user;
    GdiRect c = WmClientRect(w), box = RECT(MARGIN_X, MARGIN_Y, c.w - 2 * MARGIN_X, c.h - 2 * MARGIN_Y);
    int pad = 28, x = box.x + pad, iw = box.w - 2 * pad, by = box.y + box.h - 62;
    p->n = 0;
    GdiDropShadow(RECT(box.x, box.y + 6, box.w, box.h), 16, 16, 80);
    UiClear(box, 16);
    GdiRoundBorderAlpha(box, 16, GDI_WHITE, EDGE_ALPHA);
    draw_box(RECT(x, box.y + 22, iw, 38));
    if (g_len) draw_results(p, x, box.y + 82, iw);
    else       draw_home(p, x, box.y + 82, iw, box.y + box.h - 72);

    GdiFillRect(RECT(box.x + 1, by, box.w - 2, 1), SH_LINE);
    const char *greet = Greeting();
    light(p, RECT(x - 6, by + 8, 46 + 12 + GdiTextW(greet) + 60, 46), K_USER, 0);                /* the account: its menu */
    if (!g_user_picture[0] || !UiDrawPicture(g_user_picture, RECT(x + 1, by + 14, 34, 34))) {
        GdiFillCircle(x + 18, by + 31, 17, GDI_C(0x6A, 0x4A, 0xC8));
        GdiTextCenter(x + 1, by + 24, 36, g_initials, GDI_WHITE);
    }
    GdiTextT(x + 46, by + 14, greet, SH_TEXT2);
    GdiTextBold(x + 46, by + 31, g_user, SH_TEXT);
    for (int i = 0; i < 3; i++) {                          /* Files, Settings and power */
        GdiRect b = RECT(box.x + box.w - pad - 36 - (2 - i) * 44, by + 13, 36, 36);
        light(p, b, foot[i].kind, foot[i].arg);
        AppDrawGlyph(foot[i].g, b.x + 8, b.y + 8, 20, SH_TEXT);
    }
}

/* -----------------------------------------------------------------------
 * Its window
 * ----------------------------------------------------------------------- */
static int g_x, g_y;                                       /* where it is on the screen */

static void mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    static char path[UI_PATH_MAX];
    Pane *p = w->user;
    if (PaneHover(p, msg, x, y)) UiRedraw(w);
    if (msg == WM_MOUSE_DOWN && MenuIsOpen()) { MenuClose(); return; }
    const Hot *h = msg == WM_MOUSE_DOWN || msg == WM_MOUSE_DBLCLK ? PaneAt(p, x, y) : NULL;
    if (!h) return;
    int kind = h->kind, arg = h->arg, hx = g_x + h->r.x, hy = g_y + h->r.y;
    if (kind == K_POWER) { MenuForPower(hx, hy - 6); return; }
    if (kind == K_USER) { MenuForUser(hx, hy - 6); return; }
    if (kind == K_RECENT) snprintf(path, sizeof(path), "%s", g_recent[arg]);
    StartOpen(false);
    switch (kind) {
    case K_APP:    AppStart((AppId)arg); break;
    case K_PROG:   launch(arg); break;
    case K_RECENT: OpenPath(path); break;
    case K_RESULT: open_result(arg); break;
    }
}

static void typed(void)
{
    g_query[g_len] = '\0';
    g_enter = false;
    search();
    DockUpdate();                                          /* (its Start or its search button is lit) */
}

static void key(WND *w, const KeyEvent *k)
{
    if (k->scancode == KEY_ESC && !k->extended) {
        if (!g_len) { StartOpen(false); return; }
        g_len = 0;
        typed();
    } else if (k->extended && (k->scancode == KEY_UP || k->scancode == KEY_DOWN)) {
        if (g_nres) g_sel = (g_sel + (k->scancode == KEY_DOWN ? 1 : g_nres - 1)) % g_nres;
    } else if (k->ch == '\n') {
        enter();
        if (!g_start.w) return;
    } else if (k->scancode == KEY_BACKSPACE && !k->extended) {
        if (g_len) { g_len--; typed(); }
    } else if (k->ch >= ' ' && k->ch <= '~' && !k->ctrl && !k->alt && g_len < (int)sizeof(g_query) - 1) {
        g_query[g_len++] = k->ch;
        typed();
    }
    UiRedraw(w);
}

bool StartIsOpen(void)    { return g_start.w != NULL; }
bool StartSearching(void) { return g_len > 0; }
bool StartIsActive(void)  { return g_start.w && (g_start.w->active || !g_start.seen); }
void StartRedraw(void)    { PaneRedraw(&g_start); }

void StartInit(void)
{
    look_for_programs();
    index_files();
}

void StartOpen(bool open)
{
    if (open == StartIsOpen()) return;
    g_len = 0;
    g_enter = false;
    if (!open) {                                           /* (its results stay: one of them may be what closed it) */
        PaneClose(&g_start);
        DockUpdate();
        return;
    }
    g_query[0] = '\0';
    g_nres = g_sel = 0;
    const char *files[MAX_RECENT];
    g_nrecent = RecentFiles(files, MAX_RECENT);
    for (int i = 0; i < g_nrecent; i++) {
        UiDirEntry *e = NULL;
        snprintf(g_recent[i], sizeof(g_recent[i]), "%s", files[i]);
        g_recent_dir[i] = UiDirList(g_recent[i], &e) >= 0;
        UiFree(e);
    }
    int sw = g_state.monitor[0].w, sh = g_state.monitor[0].h - SHELL_DOCK;
    int w = sw - 40 < 640 ? sw - 40 : 640, h = sh - 24 < 620 ? sh - 24 : 620;
    int x = (sw - w) / 2, y = sh - h - 4;
    if (y < 12) y = 12;
    NovaLayer l = GlassLayer(false);
    l.rect[0] = (NovaLayerRect){ MARGIN_X, MARGIN_Y, w, h };
    g_x = x - MARGIN_X;
    g_y = y - MARGIN_Y;
    if (!PaneOpen(&g_start, "Start", 0, RECT(g_x, g_y, w + 2 * MARGIN_X, h + 2 * MARGIN_Y), &l)) return;
    g_start.w->on_paint = paint;
    g_start.w->on_mouse = mouse;
    g_start.w->on_key = key;
    WmShow(g_start.w);
    IconsLookAgain();
    look_for_programs();
    index_files();
    DockUpdate();
}

void StartNews(void)
{
    SysMutex(true);
    bool programs = g_looked, files = g_indexed;
    if (programs) g_looked = g_looking = false;
    if (files) g_indexed = false;
    SysMutex(false);
    if (programs) g_progs = g_new;
    if (files) {
        Names t = g_names;
        g_names = g_names_new;
        g_names_new = t;
        g_indexed_at = UiTicks();
        g_indexing = false;
    }
    if (!programs && !files) return;
    if (g_len) { int sel = g_sel; search(); if (sel < g_nres) g_sel = sel; }
    StartRedraw();
    if (g_enter) enter();
}
