/*
 * apps.c — app registry, launching, icons, shared UI helpers, and the
 * "not available yet" dialog for placeholder apps.
 */

#include "apps.h"
#include "iconset.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../mm/pmm.h"
#include "../ke/printf.h"
#include "../ke/scheduler.h"
#include "../arch/x86_64/cpu.h"
#include "../um/um.h"
#include "../gdi/icon.h"
#include "shapes.h"

static const AppInfo g_apps[APP_COUNT] = {
    [APP_TERMINAL]    = { "Terminal",               ">_", GDI_C(0x1E,0x1E,0x1E), true,  true  },
    [APP_EXPLORER]    = { "File Explorer",          "",   GDI_C(0xF6,0xCE,0x52), true,  true  },
    [APP_NOTEPAD]     = { "Notepad",                "",   GDI_C(0x4A,0x7B,0xD0), true,  true  },
    [APP_SETTINGS]    = { "Settings",               "",   GDI_C(0x5A,0x5A,0x64), true,  false },
    [APP_CALENDAR]    = { "Calendar",               "",   GDI_C(0xD0,0x40,0x40), true,  false },
    [APP_FIREFOX]     = { "Firefox",                "Fx", GDI_C(0xE6,0x5A,0x1C), true, true },
    [APP_NETSURF]     = { "NetSurf",                "",   GDI_C(0x3A,0x6E,0xF0), true,  true  },
    [APP_STORE]       = { "App Store",              "",   GDI_C(0x18,0x6A,0xD8), true,  false },
    [APP_PHOTOS]      = { "Photos",                 "",   GDI_C(0x2E,0xA0,0x8A), true,  true  },
    [APP_SETUP]       = { "Install NovaOS",         "",   GDI_C(0x1C,0x6E,0xC8), true,  false },
    [APP_WELCOME]     = { "Welcome to NovaOS",      "",   GDI_C(0x2A,0x9A,0x7A), true,  false },
    [APP_XBOX]        = { "Xbox",                   "X",  GDI_C(0x10,0x7C,0x10), false, false },
    [APP_SKYPE]       = { "Skype",                  "S",  GDI_C(0x1E,0x9A,0xE0), false, false },
    [APP_PHOTOSHOP]   = { "Adobe Photoshop 2025",   "Ps", GDI_C(0x05,0x1A,0x2E), false, false },
    [APP_ILLUSTRATOR] = { "Adobe Illustrator 2025", "Ai", GDI_C(0x2A,0x12,0x00), false, false },
    [APP_CLIPCHAMP]   = { "Clipchamp",              "C",  GDI_C(0x7A,0x3C,0xE0), false, false },
    [APP_VSTUDIO]     = { "Visual Studio",          "VS", GDI_C(0x6A,0x2A,0xC8), false, false },
    [APP_PAINT]       = { "Paint",                  "",   GDI_C(0xF2,0xC8,0x3A), false, false },
    [APP_TIPS]        = { "Microsoft Tips",         "",   GDI_C(0xF2,0xD0,0x3A), false, false },
    [APP_POWERPOINT]  = { "PowerPoint",             "P",  GDI_C(0xD0,0x4A,0x28), false, false },
    [APP_BLENDER]     = { "Blender",                "",   GDI_C(0xE8,0x7A,0x22), false, false },
    [APP_BING]        = { "Bing Search",            "b",  GDI_C(0x10,0xA0,0x88), false, false },
    [APP_SOLITAIRE]   = { "Solitaire",              "Sol",GDI_C(0x12,0x6A,0x3A), false, false },
    [APP_TODO]        = { "Microsoft To Do",        "",   GDI_C(0x2A,0x6A,0xE0), false, false },
    [APP_TASKMGR]     = { "Task Manager",           "",   GDI_C(0x1C,0x8C,0x5A), true,  false },
};

const AppInfo *AppGetInfo(AppId id)
{
    return (id >= 0 && id < APP_COUNT) ? &g_apps[id] : &g_apps[APP_TERMINAL];
}

/* -----------------------------------------------------------------------
 * Launching
 * ----------------------------------------------------------------------- */
#define RECENT_MAX 9
static AppId g_recent[RECENT_MAX];
static int   g_recent_n;

static void note_recent(AppId id)
{
    int i = 0;
    while (i < g_recent_n && g_recent[i] != id) i++;
    if (i == g_recent_n && g_recent_n < RECENT_MAX) g_recent_n++;
    if (i == RECENT_MAX) i = RECENT_MAX - 1;
    for (; i > 0; i--) g_recent[i] = g_recent[i - 1];
    g_recent[0] = id;
}

int AppRecent(AppId *out, int max)
{
    int n = g_recent_n < max ? g_recent_n : max;
    for (int i = 0; i < n; i++) out[i] = g_recent[i];
    return n;
}

/* NetSurf is a Windows program (tools/build_netsurf.py); started from the
 * desktop it has no console and runs on its own until its window closes */
static void netsurf_launch(void)
{
    RamNode *exe = RamfsResolve(NULL, "\\Programs\\NetSurf\\netsurf.exe");
    if (!exe || !UmSpawnDetached(exe, "netsurf", exe->parent))
        kprintf("[APPS] Cannot start NetSurf: %s\n", exe ? "out of memory" : "not installed");
}

/* The bundled payload uses the same location as the App Store package. */
static void firefox_launch(void)
{
    RamNode *exe = RamfsResolve(NULL, "\\Programs\\Mozilla Firefox\\core\\firefox.exe");
    if (!exe) { netsurf_launch(); return; }
    if (!UmSpawnDetached(exe, "\"C:\\Programs\\Mozilla Firefox\\core\\firefox.exe\"", exe->parent))
        kprintf("[APPS] Cannot start Firefox: out of memory\n");
}

/* The apps that are programs of their own in C:\Windows\System32
 * (docs/design/small-kernel.md): the one list of them the shell has */
static const struct { AppId id; const char *exe; } g_system_apps[] = {
    { APP_CALENDAR, "calendar.exe" },      /* userland/programs/calendar.c */
    { APP_NOTEPAD,  "notepad.exe"  },      /* userland/programs/notepad.c */
    { APP_PHOTOS,   "photos.exe"   },      /* userland/programs/photos.c */
    { APP_EXPLORER, "explorer.exe" },      /* userland/programs/explorer.c */
    { APP_TASKMGR,  "taskmgr.exe"  },      /* userland/programs/taskmgr.c */
};
#define N_SYSTEM_APPS (sizeof(g_system_apps) / sizeof(g_system_apps[0]))

/* @file: the document or folder it opens, or NULL */
static bool system_app_launch(AppId id, RamNode *file)
{
    for (size_t i = 0; i < N_SYSTEM_APPS; i++) {
        if (g_system_apps[i].id != id) continue;
        char path[RAMFS_PATH_MAX], cmd[RAMFS_PATH_MAX + 32];
        ksnprintf(path, sizeof(path), "\\Windows\\System32\\%s", g_system_apps[i].exe);
        RamNode *exe = RamfsResolve(NULL, path);
        if (file) {
            RamfsPath(file, path, sizeof(path));
            ksnprintf(cmd, sizeof(cmd), "%s \"%s\"", g_system_apps[i].exe, path);
        } else {
            ksnprintf(cmd, sizeof(cmd), "%s", g_system_apps[i].exe);
        }
        if (!exe || !UmSpawnDetached(exe, cmd, file ? file->parent : exe->parent))
            kprintf("[APPS] Cannot start %s: %s\n", AppGetInfo(id)->name, exe ? "out of memory" : "not installed");
        return true;
    }
    return false;
}

void AppLaunch(AppId id)
{
    const AppInfo *a = AppGetInfo(id);
    note_recent(id);
    if (!a->multi) {
        WND *w = WmFindApp(id);
        if (w) { WmSetActive(w); return; }
    }
    if (system_app_launch(id, NULL)) return;
    switch (id) {
    case APP_TERMINAL: TerminalOpen(); break;
    case APP_SETTINGS: SettingsOpen(); break;
    case APP_NETSURF:  netsurf_launch(); break;
    case APP_FIREFOX:  firefox_launch(); break;
    case APP_STORE:    StoreOpen(); break;
    case APP_SETUP:    SetupOpen(); break;
    case APP_WELCOME:  WelcomeOpen(); break;
    default:           PlaceholderOpen(id); break;
    }
}

void AppActivate(AppId id)
{
    WND *w = WmFindApp(id);
    if (!w)                                   AppLaunch(id);
    else if (w->active && !w->minimized)      WmMinimize(w);
    else                                      WmSetActive(w);
}

bool AppByName(const char *name, AppId *out)
{
    static const struct { const char *cmd; AppId id; } names[] = {
        { "terminal", APP_TERMINAL },            /* "cmd" runs cmd.exe */
        { "explorer", APP_EXPLORER }, { "files", APP_EXPLORER },
        { "notepad",  APP_NOTEPAD  },
        { "settings", APP_SETTINGS }, { "control", APP_SETTINGS },
        { "calendar", APP_CALENDAR }, { "clock", APP_CALENDAR },
        { "browser",  APP_FIREFOX  },    /* "netsurf" itself runs the program */
        { "photos",   APP_PHOTOS   }, { "pictures", APP_PHOTOS },
        { "store",    APP_STORE    }, { "appstore", APP_STORE },
        { "setup",    APP_SETUP    }, { "installer", APP_SETUP },
        { "welcome",  APP_WELCOME  }, { "oobe", APP_WELCOME },
        { "taskmgr",  APP_TASKMGR  }, { "taskmanager", APP_TASKMGR },
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        const char *a = names[i].cmd, *b = name;
        while (*a && (*b | 0x20) == *a) { a++; b++; }
        if (!*a && !*b) { *out = names[i].id; return true; }
    }
    return false;
}

static bool title_icon(const WND *w, int x, int y, int size)
{
    if (w->app < 0 && !w->program[0]) return false;
    AppDrawWindowIcon(w, x, y, size);
    return true;
}

void AppInit(void)
{
    WmSetIconPainter(title_icon);
}

/* -----------------------------------------------------------------------
 * Recent documents and folders (kept as paths: nodes may be deleted)
 * ----------------------------------------------------------------------- */
#define RECENT_FILES 8
static char g_recent_files[RECENT_FILES][RAMFS_PATH_MAX];
static int  g_recent_files_n;

void AppNoteRecentFile(RamNode *node)
{
    if (!node || node == RamfsRoot()) return;
    char path[RAMFS_PATH_MAX];
    RamfsPath(node, path, sizeof(path));
    int i = 0;
    while (i < g_recent_files_n && strcmp(g_recent_files[i], path)) i++;
    if (i == g_recent_files_n && g_recent_files_n < RECENT_FILES) g_recent_files_n++;
    if (i == RECENT_FILES) i = RECENT_FILES - 1;
    for (; i > 0; i--) memcpy(g_recent_files[i], g_recent_files[i - 1], RAMFS_PATH_MAX);
    memcpy(g_recent_files[0], path, RAMFS_PATH_MAX);
}

int AppRecentFiles(RamNode **out, int max)
{
    int n = 0;
    for (int i = 0; i < g_recent_files_n && n < max; i++) {
        RamNode *node = RamfsResolve(NULL, g_recent_files[i]);
        if (node) out[n++] = node;
    }
    return n;
}

void AppOpenFolder(RamNode *dir)
{
    if (dir) AppNoteRecentFile(dir);
    system_app_launch(APP_EXPLORER, dir);
}

static FileType file_type(const RamNode *f)
{
    return !f || f->dir ? FT_OTHER : FileTypeOf(f->name);
}

const char *AppFileTypeName(const RamNode *f)
{
    return f ? FileTypeText(f->name, f->dir) : "";
}

/* -----------------------------------------------------------------------
 * Shortcuts (.lnk, the Windows format: shell32's IShellLink writes them)
 * ----------------------------------------------------------------------- */
static UINT32 rd32le(const UINT8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (UINT32)p[3] << 24; }
static UINT16 rd16le(const UINT8 *p) { return (UINT16)(p[0] | p[1] << 8); }

/* UTF-16 (n units, or up to a NUL if n < 0) -> UTF-8, bounded */
static void u16_to_utf8(const UINT8 *s, int n, const UINT8 *end, char *out, int cap)
{
    int o = 0;
    for (int i = 0; (n < 0 || i < n) && s + 2 <= end; i++, s += 2) {
        UINT32 c = rd16le(s);
        if (n < 0 && !c) break;
        if (c >= 0xD800 && c < 0xDC00 && s + 4 <= end) {
            UINT32 lo = rd16le(s + 2);
            if (lo >= 0xDC00 && lo < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00); s += 2; i++; }
        }
        int need = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (o + need >= cap) break;
        if (need == 1) out[o++] = (char)c;
        else if (need == 2) { out[o++] = (char)(0xC0 | c >> 6); out[o++] = (char)(0x80 | (c & 0x3F)); }
        else if (need == 3) { out[o++] = (char)(0xE0 | c >> 12); out[o++] = (char)(0x80 | ((c >> 6) & 0x3F)); out[o++] = (char)(0x80 | (c & 0x3F)); }
        else { out[o++] = (char)(0xF0 | c >> 18); out[o++] = (char)(0x80 | ((c >> 12) & 0x3F)); out[o++] = (char)(0x80 | ((c >> 6) & 0x3F)); out[o++] = (char)(0x80 | (c & 0x3F)); }
    }
    out[o] = '\0';
}

static const UINT8 *lnk_string(const UINT8 *p, const UINT8 *end, bool wide, char *out, int cap)
{
    if (out) out[0] = '\0';
    if (p + 2 > end) return end;
    UINT16 n = rd16le(p);
    p += 2;
    UINT32 bytes = wide ? 2u * n : n;
    if (p + bytes > end) return end;
    if (out) {
        if (wide) u16_to_utf8(p, n, end, out, cap);
        else { int k = n < cap - 1 ? n : cap - 1; memcpy(out, p, (size_t)k); out[k] = '\0'; }
    }
    return p + bytes;
}

bool AppLinkRead(const RamNode *lnk, AppLink *out)
{
    memset(out, 0, sizeof(*out));
    if (!lnk || lnk->dir || !RamfsLoad((RamNode *)lnk) || !lnk->data || lnk->size < 0x4C) return false;
    const UINT8 *p = (const UINT8 *)lnk->data, *end = p + lnk->size;
    static const UINT8 clsid[16] = { 0x01, 0x14, 0x02, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };
    if (rd32le(p) != 0x4C || memcmp(p + 4, clsid, 16)) return false;
    UINT32 flags = rd32le(p + 0x14);
    p += 0x4C;
    if ((flags & 0x01) && p + 2 <= end) p += 2 + rd16le(p);             /* LinkTargetIDList */
    if ((flags & 0x02) && p + 0x1C <= end) {                             /* LinkInfo */
        UINT32 li = rd32le(p), hdr = rd32le(p + 4), lf = rd32le(p + 8);
        if (li >= 0x1C && p + li <= end && (lf & 1)) {
            UINT32 base = rd32le(p + 0x10), suffix = rd32le(p + 0x18);
            if (hdr >= 0x24 && rd32le(p + 0x1C) && rd32le(p + 0x1C) < li) {
                u16_to_utf8(p + rd32le(p + 0x1C), -1, p + li, out->target, sizeof(out->target));
            } else if (base < li) {
                const char *b = (const char *)p + base;
                int k = 0;
                while (k < (int)sizeof(out->target) - 1 && (const UINT8 *)b + k < p + li && b[k]) { out->target[k] = b[k]; k++; }
                out->target[k] = '\0';
                if (suffix && suffix < li) {
                    const char *x = (const char *)p + suffix;
                    while (k < (int)sizeof(out->target) - 1 && (const UINT8 *)x < p + li && *x) out->target[k++] = *x++;
                    out->target[k] = '\0';
                }
            }
        }
        p += li;
    }
    bool wide = (flags & 0x80) != 0;
    if (flags & 0x04) p = lnk_string(p, end, wide, out->description, sizeof(out->description));
    if (flags & 0x08) p = lnk_string(p, end, wide, NULL, 0);
    if (flags & 0x10) p = lnk_string(p, end, wide, out->workdir, sizeof(out->workdir));
    if (flags & 0x20) p = lnk_string(p, end, wide, out->args, sizeof(out->args));
    return out->target[0] != '\0';
}

/* A Windows path ("C:\...", "D:\...") as a node */
static RamNode *resolve_win_path(const char *path)
{
    if (!path || !path[0]) return NULL;
    return RamfsResolve(NULL, path);
}

RamNode *AppLinkTarget(const RamNode *lnk)
{
    AppLink l;
    return AppLinkRead(lnk, &l) ? resolve_win_path(l.target) : NULL;
}

static int app_for_node(const RamNode *exe);

/* A GUI program (PE subsystem 2) starts on its own, as Explorer starts
 * it on Windows: no Terminal window opens beside it (only console
 * programs get one).  False if @exe is not a GUI program or did not start */
static bool run_gui_program(RamNode *exe, const char *cmd, RamNode *cwd)
{
    if (!UmIsGuiProgram(exe)) return false;
    if (!UmSpawnDetached(exe, cmd, cwd)) {
        kprintf("[APPS] %s: not enough memory to start it\n", exe->name);
        return false;
    }
    kprintf("[APPS] %s: a GUI program, started without a console\n", exe->name);
    return true;
}

/* Open what a shortcut points at: a program runs with the shortcut's
 * arguments in its working folder; a folder or document opens */
static void open_link(RamNode *lnk)
{
    AppLink l;
    if (!AppLinkRead(lnk, &l)) { system_app_launch(APP_NOTEPAD, lnk); return; }
    RamNode *t = resolve_win_path(l.target);
    if (!t) { kprintf("[APPS] %s: the shortcut's target %s is missing\n", lnk->name, l.target); return; }
    if (t->dir) { AppOpenFolder(t); return; }
    if (file_type(t) != FT_EXE) { AppOpenFile(t); return; }
    int app = app_for_node(t);
    if (app >= 0 && app != APP_FIREFOX && !l.args[0]) { AppLaunch((AppId)app); return; }
    char cmd[RAMFS_PATH_MAX + sizeof(l.args) + 8];
    ksnprintf(cmd, sizeof(cmd), "\"%s\"%s%s", l.target, l.args[0] ? " " : "", l.args);
    RamNode *dir = resolve_win_path(l.workdir);
    if (run_gui_program(t, cmd, dir && dir->dir ? dir : t->parent)) return;
    TerminalRun(cmd, dir && dir->dir ? dir : t->parent);
}

void AppOpenFile(RamNode *file)
{
    if (!file) { system_app_launch(APP_NOTEPAD, NULL); return; }
    AppNoteRecentFile(file);
    switch (file_type(file)) {
    case FT_LINK:
        open_link(file);
        break;
    case FT_ICON: case FT_CURSOR: case FT_PNG:
        system_app_launch(APP_PHOTOS, file);
        break;
    case FT_EXE:
        AppRunProgram(file, file->name);
        break;
    case FT_MSI:
        AppRunMsi(file);
        break;
    case FT_APPX:
        AppRunAppx(file);
        break;
    default:
        system_app_launch(APP_NOTEPAD, file);
        break;
    }
}

/* -----------------------------------------------------------------------
 * File and program icons (.ico files, icons in .exe/.dll resources, PNG
 * thumbnails), decoded once and cached by file.  Only the desktop thread
 * uses the cache, and program threads change files only under the desktop
 * lock, so nothing changes under a drawing call.
 * ----------------------------------------------------------------------- */
#define ICON_CACHE 48
static struct {
    const RamNode *node;          /* compared, never dereferenced */
    UINT64         mtime;         /* the file's write time and size when decoded */
    UINT32         size;
    GdiIcon       *icon;          /* NULL: the file has no usable icon */
    UINT32         used;
} g_icache[ICON_CACHE];
static UINT32 g_icache_clock;

GdiIcon *AppFileIcon(RamNode *f)
{
    FileType t = file_type(f);
    if (t != FT_ICON && t != FT_CURSOR && t != FT_PNG && t != FT_EXE && t != FT_DLL) return NULL;
    int slot = -1, lru = 0;
    for (int i = 0; i < ICON_CACHE; i++) {
        if (g_icache[i].node == f) { slot = i; break; }
        if (g_icache[i].used < g_icache[lru].used) lru = i;
    }
    if (slot >= 0 && g_icache[slot].mtime == f->mtime && g_icache[slot].size == f->size) {   /* (its contents may be on the data disk) */
        g_icache[slot].used = ++g_icache_clock;
        return g_icache[slot].icon;
    }
    if (slot < 0) slot = lru;                 /* evict the least recently used */
    IconFree(g_icache[slot].icon);
    GdiIcon *ic = NULL;
    if (f->size && RamfsLoad(f) && f->data) {
        if (t == FT_PNG)                   ic = IconFromPng(f->data, f->size);
        else if (t == FT_EXE || t == FT_DLL) ic = IconFromPe(f->data, f->size);
        else                               ic = IconLoad(f->data, f->size);
    }
    g_icache[slot].node = f;
    g_icache[slot].mtime = f->mtime;
    g_icache[slot].size = f->size;
    g_icache[slot].icon = ic;
    g_icache[slot].used = ++g_icache_clock;
    return ic;
}

/* C:\Programs\NAME\FILE or C:\Programs\FILE */
static RamNode *program_file(const char *base, const char *ext)
{
    char path[RAMFS_PATH_MAX];
    ksnprintf(path, sizeof(path), "\\Programs\\%s\\%s%s", base, base, ext);
    RamNode *n = RamfsResolve(NULL, path);
    if (!n) {
        ksnprintf(path, sizeof(path), "\\Programs\\%s%s", base, ext);
        n = RamfsResolve(NULL, path);
    }
    return n && !n->dir ? n : NULL;
}

GdiIcon *AppProgramIcon(const char *name)
{
    char base[RAMFS_NAME_MAX];
    if (!name || !*name) return NULL;
    if (strchr(name, '\\')) {                         /* a full path: the program there, else by its name */
        RamNode *f = RamfsResolve(NULL, name);
        GdiIcon *ic = f && !f->dir ? AppFileIcon(f) : NULL;
        if (ic) return ic;
        name = strrchr(name, '\\') + 1;
    }
    strncpy(base, name, sizeof(base) - 1);
    base[sizeof(base) - 1] = '\0';
    size_t n = strlen(base);
    if (n > 4 && FileHasExt(base, ".exe")) base[n - 4] = '\0';
    GdiIcon *ic = AppFileIcon(program_file(base, ".ico"));   /* NAME.ico beside it */
    if (!ic) ic = AppFileIcon(program_file(base, ".exe"));   /* else the program's own */
    return ic;
}

void AppDrawWindowIcon(const WND *w, int x, int y, int size)
{
    if (w->app >= 0) { AppDrawIcon((AppId)w->app, x, y, size); return; }
    AppDrawProgramIcon(w->program[0] ? w->program : w->title, x, y, size);
}

static bool name_is(const char *a, const char *b)       /* case-insensitive */
{
    while (*a && *b && (*a | 0x20) == (*b | 0x20)) { a++; b++; }
    return !*a && !*b;
}

static FolderKind folder_kind(const RamNode *d)
{
    if (!d || !d->dir || !d->parent || d->parent != RamfsRoot()) return FOLDER_PLAIN;
    static const struct { const char *name; FolderKind k; } known[] = {
        { "Documents", FOLDER_DOCUMENTS }, { "Downloads", FOLDER_DOWNLOADS },
        { "Pictures", FOLDER_PICTURES }, { "Projects", FOLDER_PROJECTS },
    };
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++)
        if (name_is(d->name, known[i].name)) return known[i].k;
    return FOLDER_PLAIN;
}

void AppDrawNodeIcon(RamNode *f, int x, int y, int size)
{
    if (!f) return;
    if (f->dir) { AppDrawFolderKindIcon(folder_kind(f), x, y, size); return; }
    if (file_type(f) == FT_LINK) {                       /* a shortcut looks like its target */
        RamNode *t = AppLinkTarget(f);
        if (t && t != f && file_type(t) != FT_LINK) { AppDrawNodeIcon(t, x, y, size); return; }
    }
    if (IconDraw(AppFileIcon(f), x, y, size)) return;
    if (file_type(f) == FT_EXE) AppDrawProgramIcon(f->name, x, y, size);
    else                        AppDrawFileIcon(x, y, size);
}

/* -----------------------------------------------------------------------
 * Windows programs
 * ----------------------------------------------------------------------- */
int AppForProgram(const char *exe)
{
    const char *exe_name = exe && strrchr(exe, '\\') ? strrchr(exe, '\\') + 1 : exe;
    for (size_t i = 0; exe_name && i < N_SYSTEM_APPS; i++) {
        if (!name_is(exe_name, g_system_apps[i].exe)) continue;
        char path[RAMFS_PATH_MAX];                    /* (another program may have the same name) */
        ksnprintf(path, sizeof(path), "C:\\Windows\\System32\\%s", exe_name);
        if (exe_name == exe || name_is(exe, path)) return g_system_apps[i].id;
    }
    if (exe_name && (name_is(exe_name, "firefox.exe") || name_is(exe_name, "firefox")))
        return APP_FIREFOX;
    if (exe_name && (name_is(exe_name, "netsurf.exe") || name_is(exe_name, "netsurf")))
        return APP_NETSURF;
    return -1;
}

static int app_for_node(const RamNode *exe)
{
    char path[RAMFS_PATH_MAX];
    RamfsPath(exe, path, sizeof(path));
    return AppForProgram(path);
}

/* Programs directly in C:\Programs are found by name from anywhere;
 * others (including ones in a folder of their own under C:\Programs, as
 * installers and the App Store put them) run from their own folder */
static bool in_programs(const RamNode *n)
{
    return n->parent && n->parent == RamfsResolve(NULL, "\\Programs");
}

/* Install a Windows Installer package: msiexec /i, on its own */
bool AppRunMsi(RamNode *msi)
{
    RamNode *exe = RamfsResolve(NULL, "\\Windows\\System32\\msiexec.exe");
    if (!exe || !msi) return false;
    char path[RAMFS_PATH_MAX], cmd[RAMFS_PATH_MAX + 32];
    RamfsPath(msi, path, sizeof(path));
    ksnprintf(cmd, sizeof(cmd), "msiexec /i \"%s\"", path);
    /* (installing for the machine: UAC asks, as Windows' installer service does) */
    return UmSpawnDetachedElevated(exe, cmd, msi->parent);
}

/* Install an app package (.msix, .appx): appx.exe as administrator (UAC
 * asks: it writes C:\Programs\WindowsApps), in a Terminal that shows what
 * it installed (or why it would not) */
bool AppRunAppx(RamNode *pkg)
{
    if (!pkg || !RamfsResolve(NULL, "\\Windows\\System32\\appx.exe")) return false;
    char path[RAMFS_PATH_MAX], cmd[RAMFS_PATH_MAX + 32];
    RamfsPath(pkg, path, sizeof(path));
    ksnprintf(cmd, sizeof(cmd), "sudo appx install \"%s\"", path);
    TerminalRun(cmd, pkg->parent);
    return true;
}

void AppRunProgram(RamNode *exe, const char *cmdline)
{
    if (!exe) return;
    int app = app_for_node(exe);
    if (app >= 0 && app != APP_FIREFOX) { AppLaunch((AppId)app); return; }
    /* A GUI program on its own, by its full path, in its own folder (as
     * Explorer starts it); a console program in a Terminal, its console */
    char path[RAMFS_PATH_MAX], cmd[RAMFS_PATH_MAX + 4];
    RamfsPath(exe, path, sizeof(path));
    ksnprintf(cmd, sizeof(cmd), "\"%s\"", path);
    if (run_gui_program(exe, cmd, exe->parent)) return;
    kprintf("[APPS] %s: a console program, in a Terminal\n", exe->name);
    TerminalRun(cmdline && *cmdline ? cmdline : exe->name, in_programs(exe) ? NULL : exe->parent);
}

WND *AppCreateWindow(AppId id, const char *title, int client_w, int client_h,
                     GdiColor client_bg)
{
    static int cascade;
    GdiRect work = WmWorkArea();
    int w = client_w + 2, h = client_h + WM_TITLEBAR_H + 1;
    if (w > work.w - 40) w = work.w - 40;
    if (h > work.h - 40) h = work.h - 40;
    /* The first of the 8 cascade steps whose top edge no open window has
     * (closed windows give their step back, so the same windows open in
     * the same places however many came and went before); all 8 taken:
     * the next step round */
    WND *open[WM_MAX_WINDOWS];
    int nopen = WmListWindows(open, WM_MAX_WINDOWS);
    int x = 0, y = 0, step = -1;
    for (int s = 0; s <= 8; s++) {
        int k = s < 8 ? s : cascade % 8;
        x = work.x + (work.w - w) / 2 - 120 + k * 32;
        y = work.y + 30 + k * 28;
        if (x < work.x + 10) x = work.x + 10;
        if (x + w > work.x + work.w) x = work.x + work.w - w;
        if (y + h > work.y + work.h) y = work.y + work.h - h;
        if (s == 8) break;
        bool taken = false;
        for (int i = 0; i < nopen && !taken; i++) {
            const GdiRect *f = open[i]->maximized || open[i]->snapped ? &open[i]->restore : &open[i]->frame;
            taken = f->y == y;
        }
        if (!taken) { step = k; break; }
    }
    cascade = step >= 0 ? step + 1 : cascade + 1;

    const AppInfo *a = AppGetInfo(id);
    UINT32 style = !a->builtin ? WS_TOOLWINDOW : WS_OVERLAPPED;
    WND *wnd = WmCreateWindow(title, RECT(x, y, w, h), style, client_bg,
                              a->color, NULL, NULL);
    if (wnd) wnd->app = id;
    return wnd;
}

/* -----------------------------------------------------------------------
 * Helpers
 * ----------------------------------------------------------------------- */
UINT64 UiTicks(void) { return sched_ticks(); }

/* (Free space on drives D:, ... comes from the volume's writer when there is one) */
extern UINT64 RamfsDriveFree(const RamNode *n) __attribute__((weak));

void AppDriveSpace(RamNode *n, UINT64 *total, UINT64 *free)
{
    *total = *free = 0;
    while (n && n->parent) n = n->parent;
    if (!n || n == RamfsRoot()) {                  /* drive C: lives in memory */
        uint64_t t = 0, f = 0, u = 0;
        pmm_stats(&t, &f, &u);
        *total = t * 4096; *free = f * 4096;
        return;
    }
    RamfsDriveInfo(n, NULL, NULL, total);
    if (RamfsDriveFree) *free = RamfsDriveFree(n);
}

void AppCpuName(char *buf, int cap)
{
    if (!buf || cap <= 0) return;
    buf[0] = '\0';
    if (cpuid(0x80000000u, 0).eax < 0x80000004u) {
        ksnprintf(buf, (size_t)cap, "x86-64 processor");
        return;
    }
    char brand[49];
    for (UINT32 i = 0; i < 3; i++) {
        CpuidResult r = cpuid(0x80000002u + i, 0);
        memcpy(brand + i * 16 + 0,  &r.eax, 4);
        memcpy(brand + i * 16 + 4,  &r.ebx, 4);
        memcpy(brand + i * 16 + 8,  &r.ecx, 4);
        memcpy(brand + i * 16 + 12, &r.edx, 4);
    }
    brand[48] = '\0';
    const char *p = brand;
    while (*p == ' ') p++;                       /* brand is left-padded */
    ksnprintf(buf, (size_t)cap, "%s", p);
}

void AppUptime(char *buf, int cap)
{
    UINT64 s = sched_ticks() / 100;
    unsigned h = (unsigned)(s / 3600), m = (unsigned)((s / 60) % 60), sec = (unsigned)(s % 60);
    if (h) ksnprintf(buf, (size_t)cap, "%uh %02um %02us", h, m, sec);
    else   ksnprintf(buf, (size_t)cap, "%um %02us", m, sec);
}

/* -----------------------------------------------------------------------
 * Icons
 * ----------------------------------------------------------------------- */
static void letter_tile(const AppInfo *a, int x, int y, int s)
{
    tile(x, y, s, lighten(a->color, 40), a->color);
    if (a->label[0]) {
        GdiColor fg = (a->color == GDI_WHITE) ? GDI_BLACK : GDI_WHITE;
        GdiTextCenter(x, y + (s - GDI_FONT_H) / 2, s, a->label, fg);
    }
}

void AppDrawIcon(AppId id, int x, int y, int s)
{
    if (IconDraw(IconSetApp(id), x, y, s)) return;     /* the chosen icon set's (iconset.c) */
    GdiColor w = GDI_WHITE;
    switch (id) {
    case APP_TERMINAL: {
        static const P chev[] = { {28,34}, {44,50}, {28,66} }, cur[] = { {52,68}, {72,68} };
        tile(x, y, s, GDI_C(0x4A, 0x50, 0x5E), GDI_C(0x1E, 0x21, 0x28));
        poly(chev, 3, false, x, y, s, w);
        poly(cur, 2, false, x, y, s, GDI_C(0x5C, 0xC8, 0xFF));
        break; }
    case APP_EXPLORER:
        tile(x, y, s, GDI_C(0xFF, 0xCF, 0x4D), GDI_C(0xF0, 0x98, 0x1C));
        poly(G_FOLDER, 6, true, x, y, s, w);
        break;
    case APP_NOTEPAD: {
        static const P l1[] = { {40,52}, {60,52} }, l2[] = { {40,66}, {60,66} };
        tile(x, y, s, GDI_C(0x62, 0xA4, 0xFF), GDI_C(0x2A, 0x64, 0xE0));
        poly(G_PAGE, 5, true, x, y, s, w); poly(G_FOLD, 3, false, x, y, s, w);
        poly(l1, 2, false, x, y, s, w); poly(l2, 2, false, x, y, s, w);
        break; }
    case APP_SETTINGS: {
        GdiColor top = GDI_C(0x8A, 0x93, 0xA4), bot = GDI_C(0x4A, 0x52, 0x62);
        tile(x, y, s, top, bot);
        int cx = x + s / 2, cy = y + s / 2;
        static const signed char dir[8][2] = { {0,-30},{21,-21},{30,0},{21,21},{0,30},{-21,21},{-30,0},{-21,-21} };
        for (int i = 0; i < 8; i++)
            GdiLine(pt(cx, cy, s, 0, 0), pt(cx, cy, s, dir[i][0], dir[i][1]), s * 16 * 14 / 100, w);
        GdiFillCircle(cx, cy, s * 24 / 100, w);
        GdiFillCircle(cx, cy, s * 10 / 100, GdiLerp(top, bot, 128));
        break; }
    case APP_CALENDAR: {
        static const P body[] = { {20,26}, {80,26}, {80,80}, {20,80} }, hdr[] = { {20,42}, {80,42} };
        static const P r1[] = { {36,18}, {36,32} }, r2[] = { {64,18}, {64,32} };
        tile(x, y, s, GDI_C(0xFF, 0x7A, 0x6E), GDI_C(0xE0, 0x3C, 0x3C));
        poly(body, 4, true, x, y, s, w); poly(hdr, 2, false, x, y, s, w);
        poly(r1, 2, false, x, y, s, w); poly(r2, 2, false, x, y, s, w);
        if (s >= 36) GdiTextCenter(x, y + s * 61 / 100 - GDI_FONT_H / 2, s, "31", w);
        else {
            for (int i = 0; i < 3; i++)
                GdiFillCircle(x + s * (34 + 16 * i) / 100, y + s * 62 / 100, s > 20 ? 2 : 1, w);
        }
        break; }
    case APP_FIREFOX:
    case APP_NETSURF: {
        static const P eq[] = { {18,50}, {82,50} };
        tile(x, y, s, GDI_C(0x5E, 0x8E, 0xFF), GDI_C(0x2A, 0x4C, 0xD6));
        ring(x, y, s, 50, 50, 32, 32, w); ring(x, y, s, 50, 50, 14, 32, w);
        poly(eq, 2, false, x, y, s, w);
        break; }
    case APP_PHOTOS: {
        static const P mt[] = { {18,74}, {40,48}, {56,64}, {66,55}, {82,74} };
        static const P base[] = { {18,74}, {82,74} };
        tile(x, y, s, GDI_C(0x4F, 0xDB, 0xC8), GDI_C(0x16, 0x94, 0xA8));
        poly(mt, 5, false, x, y, s, w); poly(base, 2, false, x, y, s, w);
        GdiFillCircle(x + s * 66 / 100, y + s * 32 / 100, s * 8 / 100 + 1, w);
        break; }
    case APP_SETUP: {
        /* a disc over a drive: installing */
        tile(x, y, s, GDI_C(0x5A, 0xA8, 0xF0), GDI_C(0x1C, 0x5E, 0xB8));
        static const P drive[] = { {20,60}, {80,60}, {80,82}, {20,82} };
        poly(drive, 4, true, x, y, s, w);
        GdiFillCircle(x + s * 70 / 100, y + s * 71 / 100, s * 4 / 100 + 1, w);
        static const P arrow[] = { {50,16}, {50,48} }, head[] = { {38,36}, {50,48}, {62,36} };
        poly(arrow, 2, false, x, y, s, w);
        poly(head, 3, false, x, y, s, w);
        break; }
    case APP_WELCOME: {
        /* a person: setting up who uses this PC */
        static const P shoulders[] = { {24,82}, {28,66}, {40,58}, {60,58}, {72,66}, {76,82} };
        tile(x, y, s, GDI_C(0x5C, 0xD6, 0xA8), GDI_C(0x1E, 0x8A, 0x6A));
        ring(x, y, s, 50, 34, 13, 13, w);
        poly(shoulders, 6, false, x, y, s, w);
        break; }
    case APP_TASKMGR: {
        /* a performance graph in a window */
        static const P frame[] = { {18,24}, {82,24}, {82,76}, {18,76} };
        static const P line[] = { {24,62}, {36,62}, {44,40}, {54,58}, {62,34}, {70,52}, {76,52} };
        tile(x, y, s, GDI_C(0x4E, 0xD0, 0x8E), GDI_C(0x16, 0x84, 0x52));
        poly(frame, 4, true, x, y, s, w);
        poly(line, 7, false, x, y, s, w);
        break; }
    case APP_STORE: {
        /* a shopping bag */
        static const P bag[] = { {24,40}, {76,40}, {80,82}, {20,82} };
        static const P handle[] = { {38,40}, {38,32}, {44,22}, {56,22}, {62,32}, {62,40} };
        tile(x, y, s, GDI_C(0x4A, 0xA8, 0xFF), GDI_C(0x18, 0x6A, 0xD8));
        poly(handle, 6, false, x, y, s, w);
        poly(bag, 4, true, x, y, s, w);
        break; }
    default:
        letter_tile(AppGetInfo(id), x, y, s);
        break;
    }
}

/* A window with a coloured title strip and the program's initial */
void AppDrawProgramIcon(const char *name, int x, int y, int s)
{
    FsLock();                                   /* (finds the program's file; the desktop draws without it) */
    bool drawn = IconDraw(AppProgramIcon(name), x, y, s);
    FsUnlock();
    if (drawn) return;
    AppDrawProgramTile(name, x, y, s);
}

/* -----------------------------------------------------------------------
 * "Not available yet" dialog for placeholder apps
 * ----------------------------------------------------------------------- */
#define PH_W 440
#define PH_H 170

static GdiRect ph_ok(const WND *w)
{
    GdiRect c = WmClientRect(w);
    return RECT(c.x + c.w - 112, c.y + c.h - 48, 96, 32);
}

static void ph_paint(WND *w)
{
    GdiRect c = WmClientRect(w);
    AppId id = (AppId)w->app;
    AppDrawIcon(id, c.x + 24, c.y + 24, 48);
    GdiTextBold(c.x + 92, c.y + 26, AppGetInfo(id)->name, UI_TEXT);
    GdiTextT(c.x + 92, c.y + 48, "isn't available on NovaOS yet.", UI_TEXT2);
    GdiTextT(c.x + 92, c.y + 70, "NovaOS runs Windows programs from C:\\Programs,", UI_TEXT3);
    GdiTextT(c.x + 92, c.y + 88, "but this one isn't installed.", UI_TEXT3);
    UiButton(ph_ok(w), "OK", true);
}

static void ph_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    GdiRect c = WmClientRect(w);
    if (msg == WM_MOUSE_UP && UiHit(ph_ok(w), x + c.x, y + c.y))
        WmDestroyWindow(w);
}

static void ph_key(WND *w, const KeyEvent *k)
{
    if (k->scancode == KEY_ENTER || k->scancode == KEY_ESC)
        WmDestroyWindow(w);
}

void PlaceholderOpen(AppId id)
{
    WND *w = AppCreateWindow(id, AppGetInfo(id)->name, PH_W, PH_H, UI_BG);
    if (!w) return;
    w->on_paint = ph_paint;
    w->on_mouse = ph_mouse;
    w->on_key   = ph_key;
}
