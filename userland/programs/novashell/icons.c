/*
 * icons.c — files', programs' and windows' icons (shell.h)
 *
 * An icon is read by a thread of its own, once for each file, and what
 * shows it is drawn again when it is there.  A file that changed since is
 * read again the next time its icon is drawn after IconsLookAgain.
 */
#include "shell.h"
#include <stdio.h>
#include <string.h>

enum { I_FREE, I_WANTED, I_READING, I_READ, I_THERE };
enum { L_FILE, L_FOLDER, L_TILE };                         /* what is drawn when there is no icon */
typedef struct {
    int      state;                                        /* (SysMutex, but for I_FREE and I_THERE, the window thread's) */
    bool     program;                                      /* @path is a program's, or only its name */
    bool     desk, others;                                 /* where it shows */
    bool     look;                                         /* its file may have changed */
    char     path[UI_PATH_MAX];
    /* What the thread read (I_READ), and what is drawn */
    struct IconRead { unsigned long long stamp; GdiIcon *icon; int plain; char tile[64], folder[UI_PATH_MAX]; } read, now;
    bool     drawn;                                        /* @now is there */
    unsigned used;
} Icon;
#define ICONS 160
static Icon     g_icons[ICONS];
static unsigned g_clock;
static bool     g_running, g_for_desk;

static bool same_icon(const Icon *a, const char *path, bool program) { return a->state && a->program == program && !strcmp(a->path, path); }

/* -----------------------------------------------------------------------
 * Reading (the thread)
 * ----------------------------------------------------------------------- */
static bool try_file(struct IconRead *r, const char *path)
{
    if (!UiFileExists(path)) return false;
    r->icon = UiLoadFileIcon(path);
    return r->icon != NULL;
}

/* The program's own; else, by its name, NAME.ico or NAME.exe in
 * C:\Programs\NAME or C:\Programs */
static void read_program(struct IconRead *r, const char *path)
{
    static const char *const places[] = { "C:\\Programs\\%s\\%s.ico", "C:\\Programs\\%s.ico", "C:\\Programs\\%s\\%s.exe", "C:\\Programs\\%s.exe" };
    char base[128], p[UI_PATH_MAX];
    r->plain = L_TILE;
    snprintf(r->tile, sizeof(r->tile), "%s", UiFileName(path));
    if (strchr(path, '\\') && try_file(r, path)) return;
    snprintf(base, sizeof(base), "%s", UiFileName(path));
    if (EndsWith(base, ".exe")) base[strlen(base) - 4] = '\0';
    for (int i = 0; base[0] && i < 4; i++) {
        snprintf(p, sizeof(p), places[i], base, base);
        if (try_file(r, p)) return;
    }
}

static void read_file(struct IconRead *r, const char *path, int depth)
{
    Link l;
    UiDirEntry *e = NULL;
    if (depth < 3 && FileTypeOf(path) == FT_LINK && LinkRead(path, &l)) {          /* a shortcut looks like its target */
        int app = l.args[0] ? -1 : AppForProgram(l.target);
        if (app >= 0) { r->plain = -1 - app; return; }
        read_file(r, l.target, depth + 1);
        return;
    }
    switch (FileTypeOf(path)) {
    case FT_ICON: case FT_CURSOR: case FT_PNG: case FT_DLL: try_file(r, path); break;
    case FT_EXE: read_program(r, path); break;
    default:
        if (UiDirList(path, &e) >= 0) {
            r->plain = L_FOLDER;
            snprintf(r->folder, sizeof(r->folder), "%s", path);
        }
        UiFree(e);
        break;
    }
}

static void reader(void *arg)
{
    (void)arg;
    static char path[UI_PATH_MAX];
    for (;;) {
        Icon *ic = NULL;
        unsigned long long had = 0;
        SysMutex(true);
        for (int i = 0; i < ICONS; i++) if (g_icons[i].state == I_WANTED && (!ic || g_icons[i].used > ic->used)) ic = &g_icons[i];
        if (ic) {
            ic->state = I_READING;
            snprintf(path, sizeof(path), "%s", ic->path);
            if (ic->drawn) had = ic->now.stamp;
        } else g_running = false;
        SysMutex(false);
        if (!ic) return;
        struct IconRead *r = &ic->read;
        memset(r, 0, sizeof(*r));
        r->stamp = SysFileStamp(path);
        bool same = ic->drawn && had == r->stamp;
        if (!same && ic->program) read_program(r, path);
        else if (!same) read_file(r, path, 0);
        SysMutex(true);
        ic->state = same ? I_THERE : I_READ;
        SysMutex(false);
        if (!same) UiNews();
    }
}

/* -----------------------------------------------------------------------
 * Drawing (the window thread)
 * ----------------------------------------------------------------------- */
static void want(Icon *ic)
{
    SysMutex(true);
    bool start = !g_running;
    ic->state = I_WANTED;
    ic->look = false;
    g_running = true;
    SysMutex(false);
    if (start && !UiThread(reader, NULL)) { SysMutex(true); g_running = false; SysMutex(false); }
}

static Icon *find(const char *path, bool program)
{
    Icon *old = NULL;
    for (int i = 0; i < ICONS; i++) if (same_icon(&g_icons[i], path, program)) { old = &g_icons[i]; break; }
    if (!old) {
        SysMutex(true);
        for (int i = 0; i < ICONS; i++) {
            Icon *c = &g_icons[i];
            if ((c->state == I_FREE || c->state == I_THERE) && (!old || c->used < old->used)) old = c;
        }
        SysMutex(false);
        if (!old) return NULL;                             /* (all being read) */
        IconFree(old->now.icon);
        memset(old, 0, sizeof(*old));
        old->program = program;
        snprintf(old->path, sizeof(old->path), "%s", path);
        old->used = ++g_clock;
        want(old);
    }
    old->used = ++g_clock;
    if (g_for_desk) old->desk = true; else old->others = true;
    if (old->look && old->state == I_THERE) want(old);
    return old;
}

static FolderKind folder_kind(const char *path)
{
    static const struct { const char *name; FolderKind k; } known[] = {
        { "C:\\Documents", FOLDER_DOCUMENTS }, { "C:\\Downloads", FOLDER_DOWNLOADS },
        { "C:\\Pictures", FOLDER_PICTURES }, { "C:\\Projects", FOLDER_PROJECTS },
    };
    for (int i = 0; i < 4; i++) if (Same(path, known[i].name)) return known[i].k;
    return FOLDER_PLAIN;
}

/* false while it is being read */
static bool draw(const char *path, bool program, int x, int y, int size)
{
    Icon *ic = find(path, program);
    if (!ic || !ic->drawn) return false;
    if (IconDraw(ic->now.icon, x, y, size)) return true;
    if (ic->now.plain < 0) AppDrawIcon((AppId)(-1 - ic->now.plain), x, y, size);
    else if (ic->now.plain == L_FOLDER) AppDrawFolderKindIcon(folder_kind(ic->now.folder), x, y, size);
    else if (ic->now.plain == L_TILE) AppDrawProgramTile(ic->now.tile, x, y, size);
    else AppDrawFileIcon(x, y, size);
    return true;
}

void DrawPathIcon(const char *path, bool dir, int x, int y, int size)
{
    if (dir) AppDrawFolderKindIcon(folder_kind(path), x, y, size);
    else draw(path, false, x, y, size);
}

void DrawProgramIcon(const char *path, int x, int y, int size) { draw(path, true, x, y, size); }

bool DrawWindowIcon(const NovaShellWindow *w, int x, int y, int size)
{
    int app = AppOfWindow(w);
    if (app >= 0) { AppDrawIcon((AppId)app, x, y, size); return true; }
    return draw(w->program[0] ? w->program : w->title, true, x, y, size);
}

void IconsForDesk(bool desk) { g_for_desk = desk; }

void IconsLookAgain(void) { for (int i = 0; i < ICONS; i++) g_icons[i].look = true; }

void IconsNews(void)
{
    bool desk = false, others = false;
    for (int i = 0; i < ICONS; i++) {
        Icon *ic = &g_icons[i];
        SysMutex(true);
        bool read = ic->state == I_READ;
        SysMutex(false);
        if (!read) continue;
        IconFree(ic->now.icon);
        ic->now = ic->read;
        ic->drawn = true;
        desk |= ic->desk;
        others |= ic->others;
        SysMutex(true);
        ic->state = I_THERE;
        SysMutex(false);
    }
    if (desk) DeskRedraw();
    if (others) { DockUpdate(); StartRedraw(); }
}

/* -----------------------------------------------------------------------
 * Title bars
 * ----------------------------------------------------------------------- */
typedef struct { const NovaShellWindow *w; bool there; } Title;
static void draw_title(void *arg)
{
    Title *t = arg;
    t->there = DrawWindowIcon(t->w, 0, 0, SHELL_ICON_PX / 2);
}

void IconsForWindows(void)
{
    static UINT32 px[SHELL_ICON_PX * SHELL_ICON_PX];
    static UINT8 text[SHELL_TITLE_W * GDI_MAX_SCALE * SHELL_TITLE_H * GDI_MAX_SCALE];
    int n, scale = (int)g_state.scale;
    const NovaShellWindow *w = Windows(&n);
    for (int i = 0; i < n; i++) {
        if (w[i].flags & SHELL_W_NO_TITLE) {
            NovaShellTitle t = { w[i].title_seq, (unsigned)scale, (unsigned)(SHELL_TITLE_W * scale), (uintptr_t)text };
            int used = UiTextMask(w[i].title, scale, SHELL_TITLE_LEFT, text, (int)t.w);
            for (int y = 1; y < SHELL_TITLE_H * scale; y++) memmove(text + y * used, text + y * (int)t.w, (size_t)used);
            t.w = (unsigned)used;
            if (used && SysShell((unsigned)w[i].id, SHELL_TITLE, &t)) WindowHas(w[i].id, SHELL_W_NO_TITLE);
        }
        if (!(w[i].flags & SHELL_W_NO_ICON)) continue;
        Title t = { &w[i], false };
        if (UiRender(px, SHELL_ICON_PX, draw_title, &t) && t.there && SysShell((unsigned)w[i].id, SHELL_ICON, px)) WindowHas(w[i].id, SHELL_W_NO_ICON);
    }
}
