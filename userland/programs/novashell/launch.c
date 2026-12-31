/*
 * launch.c — starting apps and programs, opening documents, folders and
 *            shortcuts, and what was opened last (shell.h)
 */
#include "shell.h"
#include <novasettings.h>
#include <stdio.h>
#include <string.h>

#define SYSTEM32 "C:\\Windows\\System32\\"

/* NovaOS's own apps, all programs in C:\Windows\System32 */
static const struct { AppId id; const char *exe; bool own; } g_apps[] = {      /* @own: SHELL_START's */
    { APP_CALENDAR, "calendar.exe", false },  { APP_NOTEPAD, "notepad.exe", false },
    { APP_PHOTOS, "photos.exe", false },      { APP_EXPLORER, "explorer.exe", false },
    { APP_SETUP, "novasetup.exe", true },     { APP_WELCOME, "welcome.exe", true },
    { APP_SETTINGS, "novasettings.exe", true }, { APP_STORE, "novastore.exe", true },
    { APP_TASKMGR, "taskmgr.exe", false },    { APP_TERMINAL, "novaterminal.exe", false },
};
#define N_APPS ((int)(sizeof(g_apps) / sizeof(g_apps[0])))

/* -----------------------------------------------------------------------
 * What was opened last
 * ----------------------------------------------------------------------- */
#define RECENT 9
static AppId g_recent[RECENT];
static int   g_nrecent;
static char  g_files[RECENT][UI_PATH_MAX];
static int   g_nfiles;

static void note_app(AppId id)
{
    int i = 0;
    while (i < g_nrecent && g_recent[i] != id) i++;
    if (i == g_nrecent && g_nrecent < RECENT) g_nrecent++;
    if (i == RECENT) i--;
    memmove(g_recent + 1, g_recent, (size_t)i * sizeof(g_recent[0]));
    g_recent[0] = id;
}

static void note_file(const char *path)
{
    int i = 0;
    if (strlen(path) <= 3) return;                         /* (a drive) */
    while (i < g_nfiles && strcmp(g_files[i], path)) i++;
    if (i == g_nfiles && g_nfiles < RECENT) g_nfiles++;
    if (i == RECENT) i--;
    memmove(g_files + 1, g_files, (size_t)i * sizeof(g_files[0]));
    snprintf(g_files[0], sizeof(g_files[0]), "%s", path);
}

int RecentApps(AppId *out, int max)
{
    int n = g_nrecent < max ? g_nrecent : max;
    memcpy(out, g_recent, (size_t)n * sizeof(out[0]));
    return n;
}

int RecentFiles(const char **out, int max)
{
    int n = 0;
    for (int i = 0; i < g_nfiles && n < max; i++) if (UiFileExists(g_files[i])) out[n++] = g_files[i];
    return n;
}

/* -----------------------------------------------------------------------
 * Apps
 * ----------------------------------------------------------------------- */
/* The folder @path is in; "C:\" for one in none */
static void folder_of(const char *path, char out[UI_PATH_MAX])
{
    snprintf(out, UI_PATH_MAX, "%s", path);
    char *end = strrchr(out, '\\');
    if (end) end[end - out == 2 ? 1 : 0] = '\0';
}

/* @args: its command line after the name, or NULL */
static bool own_app(AppId id, const char *args, const char *dir)
{
    for (int i = 0; i < N_APPS; i++) {
        if (g_apps[i].id != id) continue;
        char exe[UI_PATH_MAX], cmd[SHELL_PATH];
        snprintf(cmd, sizeof(cmd), args && args[0] ? "%s %s" : "%s", g_apps[i].exe, args);
        UiLog("[APPS] Starting %s\n", cmd);                /* (tests wait for its window after this) */
        snprintf(exe, sizeof(exe), SYSTEM32 "%s", g_apps[i].exe);
        if (!g_apps[i].own) SysRun(exe, cmd, dir ? dir : SYSTEM32);
        else if (!SysShell(0, SHELL_START, cmd)) UiLog("[APPS] Cannot start %s\n", g_apps[i].exe);
        return true;
    }
    return false;
}

static void app_with(AppId id, const char *path)
{
    char args[UI_PATH_MAX + 4], dir[UI_PATH_MAX];
    snprintf(args, sizeof(args), "\"%s\"", path);
    folder_of(path, dir);
    own_app(id, args, dir);
}

void TerminalAt(const char *dir, const char *cmd)
{
    char args[SHELL_PATH], docs[UI_PATH_MAX];
    if (!dir) dir = UiDocuments(docs, sizeof(docs)) ? docs : "C:\\";
    if (cmd) snprintf(args, sizeof(args), "/run %s", cmd);
    own_app(APP_TERMINAL, cmd ? args : NULL, dir);
}

void OpenSettings(const char *args)
{
    note_app(APP_SETTINGS);                                /* (an open Settings window takes the page over) */
    own_app(APP_SETTINGS, args, NULL);
}

/* The bundled Firefox is where the App Store's package puts it */
static void browser(void)
{
    static const char ff[] = "C:\\Programs\\Mozilla Firefox\\core\\firefox.exe", ns[] = "C:\\Programs\\NetSurf\\netsurf.exe";
    if (UiFileExists(ff)) SysRun(ff, "\"C:\\Programs\\Mozilla Firefox\\core\\firefox.exe\"", "C:\\Programs\\Mozilla Firefox\\core");
    else if (UiFileExists(ns)) SysRun(ns, "netsurf", "C:\\Programs\\NetSurf");
    else UiLog("[APPS] No browser is installed\n");
}

void AppStart(AppId id)
{
    const AppInfo *a = AppGetInfo(id);
    note_app(id);
    const NovaShellWindow *w = a->multi ? NULL : WindowOfApp(id);
    if (w) WindowDo(w->id, SHELL_DO_ACTIVATE);
    else if (id == APP_TERMINAL) TerminalAt(NULL, NULL);
    else if (!own_app(id, NULL, NULL)) browser();
}

void AppToggle(AppId id)
{
    const NovaShellWindow *w = WindowOfApp(id);
    if (w) WindowToggle(w);
    else AppStart(id);
}

void FirstStart(void)
{
    if (g_state.flags & SHELL_IS_LIVE) AppStart(APP_SETUP);        /* started from the installation disc: offer to install */
    else own_app(APP_WELCOME, "/firstboot", NULL);
}

int AppForProgram(const char *path)
{
    const char *name = UiFileName(path);
    char full[128];
    for (int i = 0; i < N_APPS; i++) {
        if (!Same(name, g_apps[i].exe)) continue;
        snprintf(full, sizeof(full), SYSTEM32 "%s", name);
        if (name == path || Same(path, full)) return g_apps[i].id;    /* (another program may have the same name) */
    }
    if (Same(name, "firefox.exe") || Same(name, "firefox")) return APP_FIREFOX;
    if (Same(name, "netsurf.exe") || Same(name, "netsurf")) return APP_NETSURF;
    return -1;
}

/* -----------------------------------------------------------------------
 * Shortcuts (.lnk, the Windows format: shell32's IShellLink writes them)
 * ----------------------------------------------------------------------- */
static UINT32 rd32(const UINT8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (UINT32)p[3] << 24; }
static UINT16 rd16(const UINT8 *p) { return (UINT16)(p[0] | p[1] << 8); }

/* UTF-16 (n units, or up to a NUL if n < 0) -> UTF-8, bounded */
static void utf8(const UINT8 *s, int n, const UINT8 *end, char *out, int cap)
{
    int o = 0;
    for (int i = 0; (n < 0 || i < n) && s + 2 <= end; i++, s += 2) {
        UINT32 c = rd16(s);
        if (n < 0 && !c) break;
        if (c >= 0xD800 && c < 0xDC00 && s + 4 <= end) {
            UINT32 lo = rd16(s + 2);
            if (lo >= 0xDC00 && lo < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00); s += 2; i++; }
        }
        int more = c < 0x80 ? 0 : c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
        if (o + more + 1 >= cap) break;
        static const UINT8 lead[] = { 0, 0xC0, 0xE0, 0xF0 };
        out[o++] = (char)(lead[more] | c >> (6 * more));
        while (more--) out[o++] = (char)(0x80 | (c >> (6 * more) & 0x3F));
    }
    out[o] = '\0';
}

/* A counted string at @p, into @out if there is one; what follows it */
static const UINT8 *string(const UINT8 *p, const UINT8 *end, bool wide, char *out, int cap)
{
    if (out) out[0] = '\0';
    if (p + 2 > end) return end;
    UINT16 n = rd16(p);
    p += 2;
    UINT32 bytes = wide ? 2u * n : n;
    if (bytes > (size_t)(end - p)) return end;
    if (out && wide) utf8(p, n, end, out, cap);
    else if (out) snprintf(out, (size_t)cap, "%.*s", n, (const char *)p);
    return p + bytes;
}

static bool link_in(const UINT8 *p, UINT32 size, Link *out)
{
    static const UINT8 clsid[16] = { 0x01, 0x14, 0x02, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };
    const UINT8 *end = p + size;
    if (size < 0x4C || rd32(p) != 0x4C || memcmp(p + 4, clsid, 16)) return false;
    UINT32 flags = rd32(p + 0x14);
    p += 0x4C;
    if ((flags & 0x01) && p + 2 <= end) p += 2 + rd16(p);              /* LinkTargetIDList */
    if ((flags & 0x02) && p < end && end - p >= 0x1C) {                  /* LinkInfo */
        UINT32 li = rd32(p), hdr = rd32(p + 4), lf = rd32(p + 8);
        if (li >= 0x1C && li <= (size_t)(end - p) && (lf & 1)) {
            const UINT8 *stop = p + li;
            UINT32 base = rd32(p + 0x10), suffix = rd32(p + 0x18);
            if (hdr >= 0x24 && li >= 0x24 && rd32(p + 0x1C) && rd32(p + 0x1C) < li) utf8(p + rd32(p + 0x1C), -1, stop, out->target, sizeof(out->target));
            else {
                size_t k = 0;
                for (const UINT8 *b = p + base; base < li && b < stop && *b && k < sizeof(out->target) - 1; b++) out->target[k++] = (char)*b;
                for (const UINT8 *b = p + suffix; suffix && suffix < li && b < stop && *b && k < sizeof(out->target) - 1; b++) out->target[k++] = (char)*b;
                out->target[k] = '\0';
            }
        }
        if (li > (size_t)(end - p)) return false;
        p += li;
    }
    bool wide = (flags & 0x80) != 0;
    if (flags & 0x04) p = string(p, end, wide, NULL, 0);               /* its description */
    if (flags & 0x08) p = string(p, end, wide, NULL, 0);
    if (flags & 0x10) p = string(p, end, wide, out->dir, sizeof(out->dir));
    if (flags & 0x20) p = string(p, end, wide, out->args, sizeof(out->args));
    return out->target[0] != '\0';
}

bool LinkRead(const char *lnk, Link *out)
{
    UINT32 n = 0;
    memset(out, 0, sizeof(*out));
    void *d = UiFileLoad(lnk, 1u << 20, &n);
    bool ok = d && link_in(d, n, out);
    UiFree(d);
    return ok;
}

/* -----------------------------------------------------------------------
 * Programs and documents
 * ----------------------------------------------------------------------- */
static bool is_folder(const char *path)
{
    UiDirEntry *e = NULL;
    int n = UiDirList(path, &e);
    UiFree(e);
    return n >= 0;
}

void RunCommand(const char *exe, const char *cmd, const char *dir)
{
    /* A program with windows starts on its own, as Explorer starts it on
     * Windows: no Terminal window opens beside it (only a console's
     * programs get one) */
    if (SysIsGui(exe)) {
        UiLog("[APPS] %s: a GUI program, started without a console\n", UiFileName(exe));
        SysRun(exe, cmd, dir);
    } else {
        UiLog("[APPS] %s: a console program, in a Terminal\n", UiFileName(exe));
        TerminalAt(dir, cmd);
    }
}

/* Programs directly in C:\Programs are found by name from anywhere;
 * others (including ones in a folder of their own under C:\Programs, as
 * installers and the App Store put them) run from their own folder */
void RunProgram(const char *path, const char *cmdline)
{
    int app = AppForProgram(path);
    char cmd[UI_PATH_MAX + 4], dir[UI_PATH_MAX];
    if (app >= 0 && app != APP_FIREFOX) { AppStart((AppId)app); return; }
    folder_of(path, dir);
    snprintf(cmd, sizeof(cmd), "\"%s\"", path);
    if (SysIsGui(path)) RunCommand(path, cmd, dir);
    else RunCommand(path, cmdline && cmdline[0] ? cmdline : UiFileName(path), Same(dir, "C:\\Programs") ? NULL : dir);
}

/* What a shortcut points at: a program runs with the shortcut's arguments
 * in its working folder; a folder or document opens */
static void open_link(const char *path)
{
    Link l;
    if (!LinkRead(path, &l)) { app_with(APP_NOTEPAD, path); return; }
    if (!UiFileExists(l.target)) { UiLog("[APPS] %s: the shortcut's target %s is missing\n", UiFileName(path), l.target); return; }
    if (is_folder(l.target) || FileTypeOf(l.target) != FT_EXE) { OpenPath(l.target); return; }
    int app = AppForProgram(l.target);
    if (app >= 0 && app != APP_FIREFOX && !l.args[0]) { AppStart((AppId)app); return; }
    char cmd[UI_PATH_MAX + sizeof(l.args) + 8], dir[UI_PATH_MAX];
    snprintf(cmd, sizeof(cmd), "\"%s\"%s%s", l.target, l.args[0] ? " " : "", l.args);
    folder_of(l.target, dir);
    RunCommand(l.target, cmd, l.dir[0] && UiFileExists(l.dir) ? l.dir : dir);
}

void OpenFolder(const char *path)
{
    note_file(path);
    app_with(APP_EXPLORER, path);
}

void OpenPath(const char *path)
{
    char cmd[UI_PATH_MAX + 32], dir[UI_PATH_MAX];
    if (is_folder(path)) { OpenFolder(path); return; }
    note_file(path);
    folder_of(path, dir);
    switch (FileTypeOf(path)) {
    case FT_LINK: open_link(path); break;
    case FT_ICON: case FT_CURSOR: case FT_PNG: app_with(APP_PHOTOS, path); break;
    case FT_EXE:  RunProgram(path, NULL); break;
    case FT_MSI:                                           /* (for the machine: UAC asks, as Windows' installer service does) */
        snprintf(cmd, sizeof(cmd), "/i \"%s\"", path);
        SysRunElevated(SYSTEM32 "msiexec.exe", cmd, dir);
        break;
    case FT_APPX:                                          /* (it writes C:\Programs\WindowsApps; the Terminal shows what came of it) */
        snprintf(cmd, sizeof(cmd), "sudo appx install \"%s\"", path);
        TerminalAt(dir, cmd);
        break;
    default:      app_with(APP_NOTEPAD, path); break;
    }
}

void OpenAsked(const char *what)
{
    AppId id;
    if (!strncmp(what, "ms-settings:", 12)) {
        int page = SettingsPageByUri(what);
        char uri[40];
        if (page < 0) UiLog("[SETTINGS] No page \"%s\": opened System\n", what);
        snprintf(uri, sizeof(uri), "%s", g_settings_pages[page < 0 ? SETTINGS_SYSTEM : page].uri);
        uri[strcspn(uri, " ")] = '\0';                     /* (its first name) */
        OpenSettings(uri);
    } else if (!strcmp(what, "nova-app:store /quiet")) {   /* behind the other windows (programs/store.c) */
        own_app(APP_STORE, "/quiet", NULL);
    } else if (!strncmp(what, "nova-app:", 9)) {
        if (AppByName(what + 9, &id)) AppStart(id);
    } else OpenPath(what);
}
