/*
 * apps.c — app registry, launching, icons, shared UI helpers, and the
 * "not available yet" dialog for placeholder apps.
 */

#include "apps.h"
#include "ui_button.h"
#include "simple_native_view.h"
#include "ui_scroll_view.h"
#include "iconset.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../mm/pmm.h"
#include "../ke/printf.h"
#include "../ke/scheduler.h"
#include "../arch/x86_64/cpu.h"
#include "../um/um.h"
#include "../gdi/icon.h"
#include "../../include/nova_icon_glyph_view.h"
#ifdef NOVA_WM_SURFACES_ONLY
#include "../gdi/raster.h"
#include "../fs/recovery.h"
#include "../fs/setup.h"
#include "../wm/consent.h"
#include "../wm/logon.h"
#endif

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

/* Task Manager is a Windows program (userland/programs/taskmgr.c) */
static void taskmgr_launch(void)
{
    RamNode *exe = RamfsResolve(NULL, "\\Windows\\System32\\taskmgr.exe");
    if (!exe || !UmSpawnDetached(exe, "taskmgr", exe->parent))
        kprintf("[APPS] Cannot start Task Manager: %s\n", exe ? "out of memory" : "not installed");
}

/* Calendar is a regular Ring 3 GUI process; the kernel owns only launch. */
static void calendar_launch(void)
{
    static const char image[] = "C:\\Windows\\System32\\calendar.exe";
    RamNode *exe = RamfsResolve(NULL, image);
    if (!exe || !UmIsGuiProgram(exe)) {
        kprintf("[APPS] Cannot start calendar.exe: packaged GUI image unavailable\n");
        return;
    }
    if (!UmSpawnDetached(exe, image, exe->parent))
        kprintf("[APPS] Cannot start calendar.exe: process creation failed\n");
}

/* Quote one Windows command-line argument. Backslashes before a quote
 * (including the closing quote of a drive root) need to be doubled. */
static void append_windows_arg(char *command, const char *argument)
{
    char *out = command + strlen(command);
    *out++ = ' ';
    *out++ = '"';
    for (;;) {
        const char *slashes = argument;
        while (*argument == '\\') ++argument;
        for (const char *backslash = slashes; backslash != argument; ++backslash) {
            *out++ = '\\';
            if (!*argument || *argument == '"') *out++ = '\\';
        }
        if (!*argument) break;
        if (*argument == '"') *out++ = '\\';
        *out++ = *argument++;
    }
    *out++ = '"';
    *out = 0;
}

static bool ordinary_app_session(void)
{
    UINT32 session = um_session_rid();
    return session && um_session_signed_in(session) && !SetupIsLive() && !RecoverySafeMode() &&
           !LogonActive() && !ConsentActive();
}

static bool launch_independent_app(AppId id, RamNode *document)
{
    static const char *const images[APP_COUNT] = {
        [APP_TERMINAL] = "terminal.exe",
        [APP_EXPLORER] = "fileexplorer.exe",
        [APP_NOTEPAD] = "notepad.exe",
        [APP_SETTINGS] = "settings.exe",
        [APP_CALENDAR] = "calendar.exe",
        [APP_STORE] = "appstore.exe",
        [APP_PHOTOS] = "photos.exe",
    };
    if (id < 0 || id >= APP_COUNT || !images[id])
        return false;

    char image[64];
    ksnprintf(image, sizeof(image), "C:\\Windows\\System32\\%s", images[id]);
    RamNode *exe = RamfsResolve(NULL, image);
    if (!exe || !UmIsGuiProgram(exe)) {
        kprintf("[APPS] Cannot start %s: packaged GUI image unavailable\n", images[id]);
        return true;
    }

    char command[sizeof(image) + 2 * RAMFS_PATH_MAX + 5];
    ksnprintf(command, sizeof(command), "\"%s\"", image);
    if (document) {
        char path[RAMFS_PATH_MAX];
        RamfsPath(document, path, sizeof(path));
        append_windows_arg(command, path);
    }
    RamNode *cwd = document && document->dir ? document : document ? document->parent : exe->parent;
    if (!UmSpawnDetached(exe, command, cwd))
        kprintf("[APPS] Cannot start %s: process creation failed\n", images[id]);
    return true;
}

static void launch_terminal(const char *command, RamNode *cwd)
{
    static const char image[] = "C:\\Windows\\System32\\terminal.exe";
    RamNode *exe = RamfsResolve(NULL, image);
    if (!exe || !UmIsGuiProgram(exe)) {
        kprintf("[APPS] Cannot start terminal.exe: packaged GUI image unavailable\n");
        return;
    }
    char *line = kmalloc(65536);
    char *shell = NULL;
    if (!line) return;
    ksnprintf(line, 65536, "\"%s\"", image);
    if (command && *command) {
        size_t length = strlen(command);
        if (length > 32000) { kfree(line); return; }
        shell = kmalloc((UINT32)length + 64);
        if (!shell) { kfree(line); return; }
        ksnprintf(shell, length + 64, "\"C:\\Windows\\System32\\cmd.exe\" /K %s", command);
        strcat(line, " --command");
        append_windows_arg(line, shell);
    }
    if (!cwd || !cwd->dir) cwd = cwd && cwd->parent ? cwd->parent : RamfsResolve(NULL, "\\Documents");
    if (!UmSpawnDetached(exe, line, cwd))
        kprintf("[APPS] Cannot start terminal.exe: process creation failed\n");
    kfree(shell);
    kfree(line);
}

void TerminalOpen(void) { launch_terminal(NULL, NULL); }
void TerminalRun(const char *command, RamNode *cwd) { launch_terminal(command, cwd); }

static bool launch_independent_console(const char *command, RamNode *cwd, bool elevated)
{
    if (!ordinary_app_session()) return false;

    static const char image[] = "C:\\Windows\\System32\\terminal.exe";
    static const char prefix[] = "\"C:\\Windows\\System32\\terminal.exe\" --command";
    RamNode *exe = RamfsResolve(NULL, image);
    if (!exe || !UmIsGuiProgram(exe)) {
        kprintf("[APPS] Cannot start terminal.exe: packaged GUI image unavailable\n");
        return true;
    }

    size_t length = strlen(command);
    if (length > (32767 - sizeof(prefix) - 3) / 2) {
        kprintf("[APPS] Cannot start terminal.exe: command line too long\n");
        return true;
    }
    char *line = kmalloc(sizeof(prefix) + 2 * length + 3);
    if (!line) {
        kprintf("[APPS] Cannot start terminal.exe: out of memory\n");
        return true;
    }
    strcpy(line, prefix);
    append_windows_arg(line, command);
    if (!cwd || !cwd->dir) cwd = RamfsResolve(NULL, "\\Documents");
    bool started = elevated ? UmSpawnDetachedElevated(exe, line, cwd) : UmSpawnDetached(exe, line, cwd);
    if (!started)
        kprintf("[APPS] Cannot start terminal.exe: process creation failed\n");
    kfree(line);
    return true;
}
static void open_notepad(RamNode *file)
{
    if (launch_independent_app(APP_NOTEPAD, file)) return;
}

static void open_photos(RamNode *file)
{
#ifdef NOVA_WM_SURFACES_ONLY
    if (launch_independent_app(APP_PHOTOS, file)) return;
#endif
    PhotosOpen(file);
}

void AppLaunch(AppId id)
{
    const AppInfo *a = AppGetInfo(id);
    note_recent(id);
#ifdef NOVA_WM_SURFACES_ONLY
    if (launch_independent_app(id, NULL)) return;
#endif
    if (!a->multi) {
        WND *w = WmFindApp(id);
        if (w) { WmSetActive(w); return; }
    }
    switch (id) {
    case APP_TERMINAL: launch_terminal(NULL, NULL); break;
    case APP_EXPLORER: ExplorerOpen(NULL); break;
    case APP_NOTEPAD:  open_notepad(NULL); break;
    case APP_SETTINGS: launch_independent_app(APP_SETTINGS, NULL); break;
    case APP_CALENDAR: calendar_launch(); break;
    case APP_NETSURF:  netsurf_launch(); break;
    case APP_FIREFOX:  firefox_launch(); break;
    case APP_PHOTOS:   PhotosOpen(NULL); break;
    case APP_STORE:    StoreOpen(); break;
    case APP_SETUP:    SetupOpen(); break;
    case APP_WELCOME:  WelcomeOpen(); break;
    case APP_TASKMGR:  taskmgr_launch(); break;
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

static GdiColor program_icon_tint(const char *name);

static bool title_icon(const WND *w, int x, int y, int size)
{
    if (w->app < 0 && !w->program[0]) return false;
    AppDrawWindowIcon(w, x, y, size);
    return true;
}

#ifdef NOVA_WM_SURFACES_ONLY
static void paint_stock_title_icon(const void *context, int size)
{
    AppPaintIcon(context, NULL, 0, 0, size);
}

static void export_stock_title_icon(AppId app, int scale, UINT32 *pixels)
{
    enum { MAX_SIDE = WM_TITLE_ICON_SIDE * NOVA_WM_SCENE_ICON_SCALE_MAX };
    UINT32 matte[MAX_SIDE * MAX_SIDE];
    NovaWmIconPaint icon;
    AppDescribeBuiltinIcon(app, &icon);
    GdiRasterCaptureIcon(pixels, matte, WM_TITLE_ICON_SIDE, scale, paint_stock_title_icon, &icon);
}
#endif

static int export_title_icon(const WND *w, int scale, UINT32 *pixels, GdiColor *tint)
{
    if (w->app >= 0) {
        if (IconExport(IconSetApp((AppId)w->app), WM_TITLE_ICON_SIDE, scale, pixels))
            return NOVA_WM_SCENE_ICON_ARGB;
#ifdef NOVA_WM_SURFACES_ONLY
        if (w->presents) {
            if (pixels) export_stock_title_icon((AppId)w->app, scale, pixels);
            return NOVA_WM_SCENE_ICON_ARGB;
        }
#endif
        if (w->app == APP_CALENDAR) return NOVA_WM_SCENE_ICON_CALENDAR;
        if (w->app == APP_NOTEPAD) return NOVA_WM_SCENE_ICON_NOTEPAD;
        if (w->app == APP_TERMINAL) return NOVA_WM_SCENE_ICON_TERMINAL;
        if (w->app == APP_EXPLORER) return NOVA_WM_SCENE_ICON_EXPLORER;
        if (w->app == APP_SETTINGS) return NOVA_WM_SCENE_ICON_SETTINGS;
        if (w->app == APP_PHOTOS) return NOVA_WM_SCENE_ICON_PHOTOS;
        if (w->app == APP_WELCOME) return NOVA_WM_SCENE_ICON_WELCOME;
        if (w->app == APP_STORE) return NOVA_WM_SCENE_ICON_STORE;
        return WM_ICON_UNSUPPORTED;
    }
    if (!w->program[0]) return NOVA_WM_SCENE_ICON_NONE;

    FsLock();
    bool exported = IconExport(AppProgramIcon(w->program), WM_TITLE_ICON_SIDE, scale, pixels);
    FsUnlock();
    if (exported) return NOVA_WM_SCENE_ICON_ARGB;
    *tint = program_icon_tint(w->program);
    return NOVA_WM_SCENE_ICON_TILE;
}

void AppInit(void)
{
    WmSetIconPainter(title_icon, export_title_icon);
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
#ifdef NOVA_WM_SURFACES_ONLY
    if (launch_independent_app(APP_EXPLORER, dir)) return;
#endif
    ExplorerOpen(dir);
}

static bool has_ext(const char *name, const char *ext)     /* case-insensitive */
{
    size_t n = strlen(name), e = strlen(ext);
    if (n < e) return false;
    for (size_t i = 0; i < e; i++)
        if ((name[n - e + i] | 0x20) != (ext[i] | 0x20)) return false;
    return true;
}

typedef enum { FT_OTHER, FT_TEXT, FT_ICON, FT_PNG, FT_EXE, FT_DLL, FT_CURSOR, FT_MSI, FT_APPX, FT_LINK } FileType;

static FileType file_type(const RamNode *f)
{
    if (!f || f->dir) return FT_OTHER;
    if (has_ext(f->name, ".ico")) return FT_ICON;
    if (has_ext(f->name, ".cur")) return FT_CURSOR;
    if (has_ext(f->name, ".png")) return FT_PNG;
    if (has_ext(f->name, ".exe") || has_ext(f->name, ".com")) return FT_EXE;     /* (a DOS .COM runs in ntvdm.exe) */
    if (has_ext(f->name, ".dll")) return FT_DLL;
    if (has_ext(f->name, ".msi")) return FT_MSI;
    if (has_ext(f->name, ".msix") || has_ext(f->name, ".appx")) return FT_APPX;
    if (has_ext(f->name, ".lnk")) return FT_LINK;
    if (has_ext(f->name, ".txt") || has_ext(f->name, ".md") || has_ext(f->name, ".log") ||
        has_ext(f->name, ".ini") || has_ext(f->name, ".c") || has_ext(f->name, ".h"))
        return FT_TEXT;
    return FT_OTHER;
}

const char *AppFileTypeName(const RamNode *f)
{
    if (!f) return "";
    if (f->dir) return "File folder";
    switch (file_type(f)) {
    case FT_ICON:   return "Icon";
    case FT_CURSOR: return "Cursor";
    case FT_PNG:    return "PNG image";
    case FT_EXE:    return "Application";
    case FT_DLL:    return "Application extension";
    case FT_MSI:    return "Windows Installer Package";
    case FT_APPX:   return "App Package";
    case FT_LINK:   return "Shortcut";
    case FT_TEXT:   return "Text Document";
    default:        return "File";
    }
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

/* A GUI program (PE subsystem 2) starts on its own, as Explorer starts
 * it on Windows: no Terminal window opens beside it (only console
 * programs get one).  False if @exe is not a GUI program or did not start */
static bool run_gui_program(RamNode *exe, const char *cmd, RamNode *cwd)
{
    if (!UmIsGuiProgram(exe)) return false;
    if (!UmSpawnDetached(exe, cmd, cwd)) {
        kprintf("[APPS] %s: not enough memory to start it\n", exe->name);
#ifdef NOVA_WM_SURFACES_ONLY
        if (ordinary_app_session()) return true;
#endif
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
    if (!AppLinkRead(lnk, &l)) { open_notepad(lnk); return; }
    RamNode *t = resolve_win_path(l.target);
    if (!t) { kprintf("[APPS] %s: the shortcut's target %s is missing\n", lnk->name, l.target); return; }
    if (t->dir) { AppOpenFolder(t); return; }
    if (file_type(t) != FT_EXE) { AppOpenFile(t); return; }
    int app = AppForProgram(t->name);
    if (app >= 0 && app != APP_FIREFOX) { AppLaunch((AppId)app); return; }
    char cmd[RAMFS_PATH_MAX + sizeof(l.args) + 8];
    ksnprintf(cmd, sizeof(cmd), "\"%s\"%s%s", l.target, l.args[0] ? " " : "", l.args);
    RamNode *dir = resolve_win_path(l.workdir);
    RamNode *cwd = dir && dir->dir ? dir : t->parent;
    if (run_gui_program(t, cmd, cwd)) return;
#ifdef NOVA_WM_SURFACES_ONLY
    if (launch_independent_console(cmd, cwd, false)) return;
#endif
    TerminalRun(cmd, cwd);
}

void AppOpenFile(RamNode *file)
{
    if (!file) { open_notepad(NULL); return; }
    AppNoteRecentFile(file);
    switch (file_type(file)) {
    case FT_LINK:
        open_link(file);
        break;
    case FT_ICON: case FT_CURSOR: case FT_PNG:
        open_photos(file);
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
        open_notepad(file);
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
    if (n > 4 && has_ext(base, ".exe")) base[n - 4] = '\0';
    GdiIcon *ic = AppFileIcon(program_file(base, ".ico"));   /* NAME.ico beside it */
    if (!ic) ic = AppFileIcon(program_file(base, ".exe"));   /* else the program's own */
    return ic;
}

void AppDrawWindowIcon(const WND *w, int x, int y, int size)
{
    if (w->app >= 0) { AppDrawIcon((AppId)w->app, x, y, size); return; }
    AppDrawProgramIcon(w->program[0] ? w->program : w->title, x, y, size);
}

void AppDrawNodeIcon(RamNode *f, int x, int y, int size)
{
    if (!f) return;
    if (f->dir) { AppDrawFolderKindIcon(AppFolderKind(f), x, y, size); return; }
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
static bool name_is(const char *a, const char *b)       /* case-insensitive */
{
    while (*a && *b && (*a | 0x20) == (*b | 0x20)) { a++; b++; }
    return !*a && !*b;
}

int AppForProgram(const char *exe_name)
{
    if (exe_name && (name_is(exe_name, "firefox.exe") || name_is(exe_name, "firefox")))
        return APP_FIREFOX;
    if (exe_name && (name_is(exe_name, "netsurf.exe") || name_is(exe_name, "netsurf")))
        return APP_NETSURF;
    if (exe_name && (name_is(exe_name, "taskmgr.exe") || name_is(exe_name, "taskmgr")))
        return APP_TASKMGR;
    return -1;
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
    char path[RAMFS_PATH_MAX], cmd[RAMFS_PATH_MAX + 56];
    RamfsPath(pkg, path, sizeof(path));
#ifdef NOVA_WM_SURFACES_ONLY
    ksnprintf(cmd, sizeof(cmd), "C:\\Windows\\System32\\appx.exe install \"%s\"", path);
    if (launch_independent_console(cmd, pkg->parent, true)) return true;
#endif
    ksnprintf(cmd, sizeof(cmd), "sudo appx install \"%s\"", path);
    TerminalRun(cmd, pkg->parent);
    return true;
}

void AppRunProgram(RamNode *exe, const char *cmdline)
{
    if (!exe) return;
    int app = AppForProgram(exe->name);
    if (app >= 0 && app != APP_FIREFOX) { AppLaunch((AppId)app); return; }
    /* A GUI program on its own, by its full path, in its own folder (as
     * Explorer starts it); a console program in a Terminal, its console */
    char path[RAMFS_PATH_MAX], cmd[RAMFS_PATH_MAX + 4];
    RamfsPath(exe, path, sizeof(path));
    ksnprintf(cmd, sizeof(cmd), "\"%s\"", path);
    if (run_gui_program(exe, cmd, exe->parent)) return;
    kprintf("[APPS] %s: a console program, in a Terminal\n", exe->name);
    RamNode *cwd = in_programs(exe) ? NULL : exe->parent;
#ifdef NOVA_WM_SURFACES_ONLY
    /* Menu labels can omit the extension. Use the resolved path for these
     * bare launches, including names with spaces. Keep explicit arguments. */
    char stem[RAMFS_NAME_MAX];
    strncpy(stem, exe->name, sizeof(stem) - 1);
    stem[sizeof(stem) - 1] = '\0';
    char *extension = strrchr(stem, '.');
    if (extension) *extension = '\0';
    const char *command = cmdline && *cmdline && !name_is(cmdline, exe->name) && !name_is(cmdline, stem)
                        ? cmdline : cmd;
    if (launch_independent_console(command, cwd, false)) return;
#endif
    TerminalRun(cmdline && *cmdline ? cmdline : exe->name, cwd);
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
    UINT32 style = (id == APP_CALENDAR || !a->builtin) ? WS_TOOLWINDOW : WS_OVERLAPPED;
    if (id == APP_CALENDAR) style |= WS_MINMAXBTN;
    WND *wnd = WmCreateWindow(title, RECT(x, y, w, h), style, client_bg,
                              a->color, NULL, NULL);
    if (wnd) wnd->app = id;
    return wnd;
}

/* -----------------------------------------------------------------------
 * UI helpers
 * ----------------------------------------------------------------------- */
bool UiHit(GdiRect r, int x, int y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

void UiButton(GdiRect r, const char *label, bool primary)
{
    UiPaintButton(r, label, primary);
}

/* Scroll bars: the geometry is user32's (userland/user32/scroll.c), the
 * colours the dark theme's */
#define SB_DELAY  35                      /* ticks before a held part repeats (350 ms) */
#define SB_REPEAT 5                       /* and between repeats (50 ms) */

static int sb_maxpos(const UiScroll *s) { return UiScrollMaxPosition(s->max, s->page); }

static UiScrollGeometry sb_geo(const UiScroll *s)
{
    return UiScrollGeometryFor(s->r, s->vert, s->max, s->page, s->pos);
}

static int sb_part(const UiScroll *s, int x, int y)
{
    if (!UiHit(s->r, x, y)) return UI_SB_NONE;
    UiScrollGeometry g = sb_geo(s);
    int p = s->vert ? y - s->r.y : x - s->r.x;
    if (p < g.t0) return UI_SB_UP;
    if (p >= g.t1) return UI_SB_DOWN;
    if (g.th1 == g.th0) return p < g.len / 2 ? UI_SB_PAGEUP : UI_SB_PAGEDOWN;
    return p < g.th0 ? UI_SB_PAGEUP : p < g.th1 ? UI_SB_THUMB : UI_SB_PAGEDOWN;
}

void UiScrollTo(UiScroll *s, int pos)
{
    int mp = sb_maxpos(s);
    s->pos = pos < 0 ? 0 : pos > mp ? mp : pos;
}

void UiScrollSet(UiScroll *s, int max, int page)
{
    s->max = max < 0 ? 0 : max;
    s->page = page < 1 ? 1 : page;
    UiScrollTo(s, s->pos);
}

bool UiScrollNeeded(const UiScroll *s) { return s->max > s->page; }

static void sb_step(UiScroll *s, int part)
{
    int line = s->line > 0 ? s->line : 1;
    switch (part) {
    case UI_SB_UP:       UiScrollTo(s, s->pos - line); break;
    case UI_SB_DOWN:     UiScrollTo(s, s->pos + line); break;
    case UI_SB_PAGEUP:   UiScrollTo(s, s->pos - s->page); break;
    case UI_SB_PAGEDOWN: UiScrollTo(s, s->pos + s->page); break;
    }
}

void UiScrollDescribe(UiScroll *s, GdiRect r, NovaWmScrollPaint *out)
{
    if (!UiScrollNeeded(s)) {
        s->r = RECT(0, 0, 0, 0);
        s->held = UI_SB_NONE;
    } else {
        s->r = r;
    }
    if (out) {
        *out = (NovaWmScrollPaint){
            .x = s->r.x, .y = s->r.y, .width = s->r.w, .height = s->r.h,
            .max = s->max, .page = s->page, .pos = s->pos, .held = (UINT32)s->held,
            .flags = s->vert ? NOVA_WM_SCROLL_VERTICAL : 0,
        };
    }
}

void UiScrollDraw(UiScroll *s, GdiRect r, GdiRect c)
{
    NovaWmScrollPaint bar;
    UiScrollDescribe(s, r, &bar);
    UiPaintScrollbar(&bar, c);
}

bool UiScrollMouse(UiScroll *s, WmMouseMsg msg, int x, int y)
{
    if (msg == WM_MOUSE_DOWN || msg == WM_MOUSE_DBLCLK) {   /* (quick clicks on an arrow are double clicks) */
        if (!UiScrollNeeded(s) || !s->r.w) return false;
        int part = sb_part(s, x, y);
        if (part == UI_SB_NONE) return false;
        s->held = part;
        s->px = x; s->py = y;
        if (part == UI_SB_THUMB) {
            s->grab = (s->vert ? y - s->r.y : x - s->r.x) - sb_geo(s).th0;
        } else {
            sb_step(s, part);
            s->next = sched_ticks() + SB_DELAY;
        }
        return true;
    }
    if (s->held == UI_SB_NONE) return false;
    if (msg == WM_MOUSE_MOVE) {
        s->px = x; s->py = y;
        if (s->held == UI_SB_THUMB) {
            UiScrollGeometry g = sb_geo(s);
            int track = g.t1 - g.t0, tl = g.th1 - g.th0;
            int p = (s->vert ? y - s->r.y : x - s->r.x) - s->grab - g.t0;
            if (track > tl) UiScrollTo(s, (int)(((INT64)p * sb_maxpos(s) + (track - tl) / 2) / (track - tl)));
        }
        return true;
    }
    if (msg == WM_MOUSE_UP) {
        s->held = UI_SB_NONE;
        return true;
    }
    return false;
}

bool UiScrollTick(UiScroll *s)
{
    if (s->held == UI_SB_NONE || s->held == UI_SB_THUMB || sched_ticks() < s->next) return false;
    s->next = sched_ticks() + SB_REPEAT;
    if (sb_part(s, s->px, s->py) != s->held) return false;   /* (the pointer left it, or the thumb reached it) */
    int was = s->pos;
    sb_step(s, s->held);
    return s->pos != was;
}

void AppFormatSize(UINT64 bytes, char *buf, int cap)
{
    if (bytes < 1024) {
        ksnprintf(buf, (size_t)cap, "%u bytes", (unsigned)bytes);
    } else if (bytes < 1024 * 1024) {
        unsigned tenths = (unsigned)((bytes * 10 + 512) / 1024);
        ksnprintf(buf, (size_t)cap, "%u.%u KB", tenths / 10, tenths % 10);
    } else if (bytes < UINT64_C(1024) * 1024 * 1024) {
        unsigned tenths = (unsigned)((bytes * 10 + 512 * 1024) / (1024 * 1024));
        ksnprintf(buf, (size_t)cap, "%u.%u MB", tenths / 10, tenths % 10);
    } else {
        unsigned tenths = (unsigned)((bytes * 10 + 512 * 1024 * 1024) / (UINT64_C(1024) * 1024 * 1024));
        ksnprintf(buf, (size_t)cap, "%u.%u GB", tenths / 10, tenths % 10);
    }
}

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
void AppDescribeBuiltinIcon(AppId id, NovaWmIconPaint *out)
{
    const AppInfo *app = AppGetInfo(id);
    *out = (NovaWmIconPaint){ .kind = NOVA_WM_ICON_APP, .app_id = (uint32_t)id, .color = app->color };
    strncpy(out->label, app->label, sizeof(out->label) - 1);
}

void AppDrawIcon(AppId id, int x, int y, int size)
{
    if (IconDraw(IconSetApp(id), x, y, size)) return;
    NovaWmIconPaint icon;
    AppDescribeBuiltinIcon(id, &icon);
    AppPaintIcon(&icon, NULL, x, y, size);
}

void AppDescribeIcon(AppId id, int size, int scale, NovaWmIconPaint *out, UINT32 *pixels)
{
    if (IconExport(IconSetApp(id), size, scale, pixels)) {
        *out = (NovaWmIconPaint){ .kind = NOVA_WM_ICON_ARGB };
        return;
    }
    AppDescribeBuiltinIcon(id, out);
}

void AppDrawFolderKindIcon(FolderKind k, int x, int y, int s)
{
    if (IconDraw(IconSetFolder(k), x, y, s)) return;
    NovaWmIconPaint icon = { .kind = NOVA_WM_ICON_FOLDER, .app_id = (uint32_t)k };
    AppPaintIcon(&icon, NULL, x, y, s);
}

void AppDrawFolderIcon(int x, int y, int s) { AppDrawFolderKindIcon(FOLDER_PLAIN, x, y, s); }

void AppDrawFileIcon(int x, int y, int s)
{
    if (IconDraw(IconSetFile(), x, y, s)) return;
    NovaWmIconPaint icon = { .kind = NOVA_WM_ICON_FILE };
    AppPaintIcon(&icon, NULL, x, y, s);
}

void AppDrawPcIcon(int x, int y, int s)
{
    if (IconDraw(IconSetPc(), x, y, s)) return;
    NovaWmIconPaint icon = { .kind = NOVA_WM_ICON_PC };
    AppPaintIcon(&icon, NULL, x, y, s);
}

void AppDescribePcIcon(int size, int scale, NovaWmIconPaint *out, UINT32 *pixels)
{
    if (IconExport(IconSetPc(), size, scale, pixels))
        *out = (NovaWmIconPaint){ .kind = NOVA_WM_ICON_ARGB };
    else
        *out = (NovaWmIconPaint){ .kind = NOVA_WM_ICON_PC };
}

FolderKind AppFolderKind(const RamNode *d)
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

static GdiColor program_icon_tint(const char *name)
{
    static const GdiColor tint[] = {
        GDI_C(0x3A, 0x7B, 0xD5), GDI_C(0x2E, 0xA0, 0x6A), GDI_C(0xC8, 0x5A, 0x3A),
        GDI_C(0x8A, 0x4A, 0xC8), GDI_C(0x1E, 0x9A, 0xA8), GDI_C(0xB8, 0x8A, 0x1E),
    };
    unsigned h = 0;
    const char *nm = name && strrchr(name, '\\') ? strrchr(name, '\\') + 1 : name;
    for (const char *p = nm; p && *p && *p != '.'; p++) h = h * 31 + (unsigned char)(*p | 0x20);
    return tint[h % (sizeof(tint) / sizeof(tint[0]))];
}

static void describe_program_fallback(const char *name, NovaWmIconPaint *out)
{
    const char *base = name && strrchr(name, '\\') ? strrchr(name, '\\') + 1 : name;
    *out = (NovaWmIconPaint){
        .kind = NOVA_WM_ICON_PROGRAM,
        .color = program_icon_tint(name),
        .label = { base && base[0] ? (char)(base[0] & ~0x20) : '?' },
    };
}

/* A window with a coloured title strip and the program's initial */
void AppDrawProgramIcon(const char *name, int x, int y, int s)
{
    FsLock();                                   /* (finds the program's file; the desktop draws without it) */
    bool drawn = IconDraw(AppProgramIcon(name), x, y, s);
    FsUnlock();
    if (drawn) return;
    NovaWmIconPaint icon;
    describe_program_fallback(name, &icon);
    AppPaintIcon(&icon, NULL, x, y, s);
}

void AppDescribeProgramIcon(const char *name, int size, int scale, NovaWmIconPaint *out, UINT32 *pixels)
{
    FsLock();
    bool exported = IconExport(AppProgramIcon(name), size, scale, pixels);
    FsUnlock();
    if (exported) {
        *out = (NovaWmIconPaint){ .kind = NOVA_WM_ICON_ARGB };
        return;
    }
    describe_program_fallback(name, out);
}

void AppDescribeWindowIcon(const WND *w, int size, int scale, NovaWmIconPaint *out, UINT32 *pixels)
{
    if (w->app >= 0)
        AppDescribeIcon((AppId)w->app, size, scale, out, pixels);
    else
        AppDescribeProgramIcon(w->program[0] ? w->program : w->title, size, scale, out, pixels);
}

void AppDescribeFolderIcon(FolderKind kind, int size, int scale, NovaWmIconPaint *out, UINT32 *pixels)
{
    if (IconExport(IconSetFolder(kind), size, scale, pixels))
        *out = (NovaWmIconPaint){ .kind = NOVA_WM_ICON_ARGB };
    else
        *out = (NovaWmIconPaint){ .kind = NOVA_WM_ICON_FOLDER, .app_id = (uint32_t)kind };
}

void AppDescribeFileIcon(int size, int scale, NovaWmIconPaint *out, UINT32 *pixels)
{
    if (IconExport(IconSetFile(), size, scale, pixels))
        *out = (NovaWmIconPaint){ .kind = NOVA_WM_ICON_ARGB };
    else
        *out = (NovaWmIconPaint){ .kind = NOVA_WM_ICON_FILE };
}

void AppDescribeNodeIcon(RamNode *node, int size, int scale, NovaWmIconPaint *out, UINT32 *pixels)
{
    if (!node) {
        *out = (NovaWmIconPaint){0};
        return;
    }
    if (node->dir) {
        AppDescribeFolderIcon(AppFolderKind(node), size, scale, out, pixels);
        return;
    }

    FileType type = file_type(node);
    if (type == FT_LINK) {
        RamNode *target = AppLinkTarget(node);
        if (target && target != node && file_type(target) != FT_LINK) {
            AppDescribeNodeIcon(target, size, scale, out, pixels);
            return;
        }
    }
    if (IconExport(AppFileIcon(node), size, scale, pixels)) {
        *out = (NovaWmIconPaint){ .kind = NOVA_WM_ICON_ARGB };
    } else if (type == FT_EXE) {
        AppDescribeProgramIcon(node->name, size, scale, out, pixels);
    } else {
        AppDescribeFileIcon(size, scale, out, pixels);
    }
}

/* -----------------------------------------------------------------------
 * "Not available yet" dialog for placeholder apps
 * ----------------------------------------------------------------------- */
#define PH_W 440
#define PH_H 170

static void ph_paint(WND *w)
{
    GdiRect c = WmClientRect(w);
    AppId id = (AppId)w->app;
    AppDrawIcon(id, c.x + 24, c.y + 24, NOVA_WM_PLACEHOLDER_ICON_SIDE);
    PaintPlaceholderText(c, AppGetInfo(id)->name);
}

bool PlaceholderIsWindow(const WND *w)
{
    return w && w->on_paint == ph_paint && w->app >= 0 && w->app < APP_COUNT;
}

static void ph_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    GdiRect c = WmClientRect(w);
    if (msg == WM_MOUSE_UP && UiHit(PlaceholderOk(c), x + c.x, y + c.y))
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
