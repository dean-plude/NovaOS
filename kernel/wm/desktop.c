/*
 * desktop.c — NovaOS desktop shell
 *
 * A software-rendered desktop with an Aurora sunrise workspace:
 *
 *   - wallpaper: an Aurora sunrise city or the original wave themes
 *     (Settings > Personalization)
 *   - desktop icons; double-click opens, right-click shows a menu
 *   - the dock (frosted glass): Start, search, pinned apps with running
 *     indicators, a button for each other window, tooltips; and the tray
 *     (network status and clock) as its own block at the right
 *   - the Start menu: type to search apps, programs, settings pages,
 *     folders and files (arrow keys + Enter); otherwise pinned apps,
 *     installed programs, recent apps and documents, and a power menu
 *   - context menus (desktop, icons, dock, title bars)
 *   - Alt+Tab switcher; Win (Start), Win+E, Win+D, Win+arrows (snap)
 *
 * Everything is drawn with the GDI software rasterizer, on the desktop
 * thread, which also owns input.
 */

#include "../../include/nova_wm_scene.h"
#include "../um/um.h"
#include "desktop.h"
#include "dock_view.h"
#include "../../include/nova_shell_dock_geometry.h"
#include "../../include/nova_gui_windows.h"
#include "menu_view.h"
#include "shell_style.h"
#include "start_search_view.h"
#include "start_home_view.h"
#include "switcher_view.h"
#include "logon.h"
#include "../um/um_scanout_turn.h"
#include "consent.h"
#include "wallpaper.h"
#include "wallpaper_view.h"
#include "workspace_view.h"
#include "../apps/iconset.h"
#include "../hal/display.h"
#include "../fs/setup.h"
#include "../fs/update.h"
#include "wm.h"
#include "input.h"
#include "kbdlayout.h"
#include "tablet.h"
#include "../gdi/gdi.h"
#include "../gdi/png.h"
#include "../mm/vmm.h"
#include "../ke/printf.h"
#include "../ke/scheduler.h"
#include "../ke/smp.h"
#include "../lib/string.h"
#include "../hal/ps2.h"
#include "../hal/rtc.h"
#include "../ke/timezone.h"
#include "../hal/acpi.h"
#include "../hal/aml.h"
#include "../ke/sleep.h"
#include "../arch/x86_64/cpu.h"
#include "../arch/x86_64/apic.h"
#include "../apps/apps.h"
#include "../net/net.h"
#include "../drivers/audio.h"
#include "../drivers/virtio_input.h"
#include "../drivers/gamepad.h"
#include "../fs/recovery.h"

/* -----------------------------------------------------------------------
 * Themes
 * ----------------------------------------------------------------------- */
static int g_theme = NOVA_WM_WALLPAPER_AURORA;

#define ACCENT       UI_ACCENT

static bool g_ready;


static bool pt_in(GdiRect r, int x, int y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* Case-insensitive: does @hay contain @needle?  Returns the offset or -1 */
static int ci_find(const char *hay, const char *needle)
{
    if (!*needle) return 0;
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (needle[j] && hay[i + j] && (hay[i + j] | 0x20) == (needle[j] | 0x20)) j++;
        if (!needle[j]) return i;
    }
    return -1;
}

static bool ends_with_ci(const char *s, const char *suffix)
{
    size_t n = strlen(s), m = strlen(suffix);
    return n >= m && ci_find(s + n - m, suffix) == 0;
}

/* Copy @s into @out, shortened with "..." to fit @maxw logical px */
static void fit_text(const char *s, int maxw, char *out, int cap, bool bold)
{
    strncpy(out, s, (size_t)cap - 1);
    out[cap - 1] = '\0';
    int (*width)(const char *) = bold ? GdiTextBoldW : GdiTextW;
    if (width(out) <= maxw) return;
    int n = (int)strlen(out);
    while (n > 0) {
        out[--n] = '\0';
        if (n + 3 < cap) {
            char tmp[128];
            ksnprintf(tmp, sizeof(tmp), "%s...", out);
            if (width(tmp) <= maxw) { strncpy(out, tmp, (size_t)cap - 1); out[cap - 1] = '\0'; return; }
        }
    }
}

/* -----------------------------------------------------------------------
 * Hotspots: clickable areas recorded while drawing
 *
 * Background hotspots (desktop icons) persist with the cached background;
 * overlay hotspots (dock, Start menu, menus) are rebuilt every frame.
 * ----------------------------------------------------------------------- */
typedef enum {
    ACT_NONE, ACT_APP, ACT_START, ACT_SEARCH, ACT_ICON, ACT_TASK, ACT_CLOCK,
    ACT_PROG, ACT_RECENT, ACT_RESULT, ACT_POWER, ACT_MENU, ACT_SWALLOW, ACT_NET, ACT_WORKSPACE, ACT_USER,
} ActKind;

typedef struct { GdiRect r; ActKind kind; int arg; } Hot;

#define HOT_MAX 96
static Hot g_hot_bg[HOT_MAX], g_hot_ov[HOT_MAX];
static int g_hot_bg_n, g_hot_ov_n;

static void hot_add(Hot *list, int *n, GdiRect r, ActKind k, int arg)
{
    if (*n < HOT_MAX) list[(*n)++] = (Hot){ r, k, arg };
}
#define HOT_BG(r, k, a)  hot_add(g_hot_bg, &g_hot_bg_n, (r), (k), (a))
#define HOT_OV(r, k, a)  hot_add(g_hot_ov, &g_hot_ov_n, (r), (k), (a))

static const Hot *hot_find(const Hot *list, int n, int x, int y)
{
    for (int i = n - 1; i >= 0; i--)           /* later = drawn on top */
        if (pt_in(list[i].r, x, y)) return &list[i];
    return NULL;
}

/* The overlay hotspot under the pointer (for hover highlights) */
static ActKind g_hover_kind;
static int     g_hover_arg;
static bool hovered(ActKind k, int arg) { return g_hover_kind == k && g_hover_arg == arg; }

/* -----------------------------------------------------------------------
 * Desktop icons
 * ----------------------------------------------------------------------- */
typedef enum { ICON_PC, ICON_DOCS, ICON_FOLDER, ICON_PROJECT, ICON_PHOTOS, ICON_APP } IconKind;

static const struct {
    IconKind    kind;
    const char *label;
    const char *path;          /* folder to open, or NULL for an app */
    int         app;
} g_icons[] = {
    { ICON_PC,      "This PC",   "\\",           -1 },
    { ICON_DOCS,    "Documents", "\\Documents",  -1 },
    { ICON_FOLDER,  "Downloads", "\\Downloads",  -1 },
    { ICON_PHOTOS,  "Pictures",  "\\Pictures",   -1 },
    { ICON_PROJECT, "Projects",  "\\Projects",   -1 },
    { ICON_APP,     "Firefox",   NULL,           APP_FIREFOX },
    { ICON_APP,     "Install NovaOS", NULL,      APP_SETUP },   /* last: only on the installation disc */
};
/* the installer's icon shows when running from the installation disc */
#define N_ICONS ((int)(sizeof(g_icons) / sizeof(g_icons[0])) - (SetupIsLive() ? 0 : 1))
static int g_icon_sel = -1;

_Static_assert(sizeof(g_icons) / sizeof(g_icons[0]) == NOVA_WM_WORKSPACE_MAX_BUILTINS,
               "Desktop built-in icon count");

static FolderKind desktop_folder_kind(unsigned index)
{
    static const FolderKind kinds[] = {
        [ICON_DOCS] = FOLDER_DOCUMENTS, [ICON_FOLDER] = FOLDER_DOWNLOADS,
        [ICON_PROJECT] = FOLDER_PROJECTS, [ICON_PHOTOS] = FOLDER_PICTURES,
    };
    return kinds[g_icons[index].kind];
}

static void draw_icon_emblem(GdiRect icon, unsigned index)
{
    if (g_icons[index].kind == ICON_PC) AppDrawPcIcon(icon.x, icon.y, icon.w);
    else if (g_icons[index].kind == ICON_APP) AppDrawIcon((AppId)g_icons[index].app, icon.x, icon.y, icon.w);
    else AppDrawFolderKindIcon(desktop_folder_kind(index), icon.x, icon.y, icon.w);
}

/* What is in C:\\Desktop (shortcuts installers made, files saved there)
 * follows the built-in icons, rescanned whenever the desktop is drawn */
#define MAX_DESK_FILES NOVA_WM_WORKSPACE_MAX_FILES
static char g_dfile[MAX_DESK_FILES][RAMFS_PATH_MAX];
static int g_ndfiles;

static unsigned desktop_file_nodes(RamNode **nodes)
{
    unsigned count = 0;
    RamNode *d = RamfsResolve(NULL, "\\Desktop");
    for (RamNode *c = d && d->dir ? d->child : NULL; c && count < MAX_DESK_FILES; c = c->next)
        if (c->name[0] != '.' && strcmp(c->name, "desktop.ini"))
            nodes[count++] = c;
    return count;
}

static void scan_desktop_files(void)
{
    RamNode *nodes[MAX_DESK_FILES];
    g_ndfiles = (int)desktop_file_nodes(nodes);
    for (int i = 0; i < g_ndfiles; i++)
        RamfsPath(nodes[i], g_dfile[i], RAMFS_PATH_MAX);
}

static UINT64 desktop_files_signature(void)
{
    UINT64 sig = 1469598103934665603ULL;
    RamNode *d = RamfsResolve(NULL, "\\Desktop");
    for (RamNode *c = d && d->dir ? d->child : NULL; c; c = c->next) {
        sig = (sig ^ (UINT64)(uintptr_t)c) * 1099511628211ULL;
        for (const char *n = c->name; *n; n++) sig = (sig ^ (UINT8)*n) * 1099511628211ULL;
    }
    return sig;
}

/* At smaller logical sizes retain the familiar icon grid. */
static bool aurora_workspace_visible(void)
{
    return g_theme == NOVA_WM_WALLPAPER_AURORA && GdiScreenW() >= 900 && GdiScreenH() >= 640;
}

static void draw_aurora_workspace(void);

static void desktop_file_label(char *name, char label[48])
{
    char *dot = strrchr(name, '.');
    if (dot && ends_with_ci(dot, ".lnk")) *dot = '\0';
    fit_text(name, 86, label, 48, false);
}

static void draw_desktop_icons(void)
{
    g_hot_bg_n = 0;
    draw_aurora_workspace();
    FsLock();                                           /* (C:\Desktop's files; not the labels' shadows) */
    scan_desktop_files();
    FsUnlock();
    bool compact = aurora_workspace_visible();
    unsigned builtins = (unsigned)N_ICONS;
    for (unsigned i = compact ? builtins : 0; i < builtins + (unsigned)g_ndfiles; i++) {
        bool small = i < builtins && g_icons[i].kind == ICON_APP;
        WorkspaceGridCell cell = WorkspaceGridLayout(compact, GdiScreenH(), builtins, i, small);
        if ((int)i == g_icon_sel) WorkspacePaintSelection(&cell);
        char label[48];
        if (i < builtins) {
            draw_icon_emblem(cell.icon, i);
            strncpy(label, g_icons[i].label, sizeof(label) - 1);
            label[sizeof(label) - 1] = '\0';
        } else {
            FsLock();
            RamNode *n = RamfsResolve(NULL, g_dfile[i - builtins]);
            if (n) AppDrawNodeIcon(n, cell.icon.x, cell.icon.y, cell.icon.w);
            char name[RAMFS_NAME_MAX];
            if (n) strncpy(name, n->name, sizeof(name) - 1);
            FsUnlock();
            if (!n) continue;
            name[sizeof(name) - 1] = '\0';
            desktop_file_label(name, label);
        }
        WorkspacePaintLabel(&cell, label);
        HOT_BG(cell.hit, ACT_ICON, (int)i);
    }
}

static void open_icon(int i)
{
    if (i >= N_ICONS) {
        RamNode *n = i - N_ICONS < g_ndfiles ? RamfsResolve(NULL, g_dfile[i - N_ICONS]) : NULL;
        if (n && n->dir) AppOpenFolder(n);
        else if (n) AppOpenFile(n);
        return;
    }
    if (g_icons[i].path) AppOpenFolder(RamfsResolve(NULL, g_icons[i].path));
    else AppLaunch((AppId)g_icons[i].app);
}

/* -----------------------------------------------------------------------
 * Context menus
 * ----------------------------------------------------------------------- */
typedef enum {
    MA_NONE, MA_OPEN_ICON, MA_EXPLORER_AT, MA_TERMINAL_AT, MA_SETTINGS_PAGE, MA_APP,
    MA_CLOSE_APP, MA_WIN_CLOSE, MA_WIN_MIN, MA_WIN_MAX, MA_WIN_RESTORE, MA_WIN_SNAP_L,
    MA_WIN_SNAP_R, MA_SHOW_DESKTOP, MA_THEME_NEXT, MA_SLEEP, MA_RESTART, MA_SHUTDOWN,
    MA_LOCK, MA_SIGN_OUT, MA_SWITCH_USER,
} MenuAct;

typedef struct {
    char    label[40];
    MenuAct act;
    int     arg;
    char    path[RAMFS_PATH_MAX];
    bool    sep;               /* separator line above */
} MenuItem;

#define MENU_MAX   NOVA_WM_CONTEXT_MENU_MAX_ROWS
static struct {
    bool     open;
    int      x, y;
    int      n;
    MenuItem it[MENU_MAX];
} g_menu;
static GdiRect L_menu_box;

static void menu_begin(int x, int y) { g_menu.open = true; g_menu.x = x; g_menu.y = y; g_menu.n = 0; }

static void menu_add(const char *label, MenuAct act, int arg, const char *path, bool sep)
{
    if (g_menu.n >= MENU_MAX) return;
    MenuItem *m = &g_menu.it[g_menu.n++];
    strncpy(m->label, label, sizeof(m->label) - 1);
    m->label[sizeof(m->label) - 1] = '\0';
    m->act = act;
    m->arg = arg;
    m->path[0] = '\0';
    if (path) { strncpy(m->path, path, sizeof(m->path) - 1); m->path[sizeof(m->path) - 1] = '\0'; }
    m->sep = sep;
}

static void describe_context_menu(NovaWmContextMenuPaint *out)
{
    *out = (NovaWmContextMenuPaint){
        .x = g_menu.x, .y = g_menu.y, .screen_w = GdiScreenW(), .screen_h = GdiScreenH(),
        .count = (UINT32)g_menu.n,
    };
    for (int i = 0; i < g_menu.n; ++i) {
        NovaWmContextMenuRow *row = &out->rows[i];
        strncpy(row->label, g_menu.it[i].label, sizeof(row->label) - 1);
        if (g_menu.it[i].sep) row->flags |= NOVA_WM_CONTEXT_MENU_SEPARATOR;
        if (hovered(ACT_MENU, i)) row->flags |= NOVA_WM_CONTEXT_MENU_HOVERED;
    }
}

static void draw_menu(bool replayed)
{
    L_menu_box = RECT(0, 0, 0, 0);
    if (!g_menu.open) return;
    NovaWmContextMenuPaint menu;
    GdiRect rows[MENU_MAX];
    describe_context_menu(&menu);
    if (!ShellReplayContextMenu(&menu, !replayed, &L_menu_box, rows)) return;
    HOT_OV(L_menu_box, ACT_SWALLOW, 0);
    for (int i = 0; i < g_menu.n; i++) HOT_OV(rows[i], ACT_MENU, i);
}

/* -----------------------------------------------------------------------
 * Power: the Start menu, the power button and NtShutdownSystem/ExitWindowsEx
 * all end up here, on the desktop thread, which owns the screen and drive C:
 * ----------------------------------------------------------------------- */
static volatile UINT64 g_desktop_beat;             /* the desktop loop's last pass */
static volatile int    g_power_req;                /* POWER_* from another thread */
static volatile UINT32 g_sleeps;                   /* sleep requests carried out */
static volatile bool   g_slept;                    /* ... and whether the last one slept */
static volatile bool   g_sleeping;                 /* (the watchdog's clock jumps meanwhile) */

static void power_screen(const char *msg)
{
    DesktopLockAlone();
    UmWmRolePoll(false);
    WmCursorHide();
    GdiFillRect(RECT(0, 0, GdiScreenW(), GdiScreenH()), 0x0B1E3A);
    GdiTextShadowCenter(0, GdiScreenH() / 2 - GDI_FONT_H / 2, GdiScreenW(), msg, 0xFFFFFF, 0);
    GdiPresent();
    DesktopUnlockAlone();
}

static void power_restart(void)
{
    kprintf("[SHELL] Restarting\n");
    if (g_ready) power_screen("Restarting");
    NetShutdown();                                  /* (a DHCPv6 Release to the server) */
    UmSaveAll();
    AcpiReset();
}

void DesktopRestart(void) { power_restart(); }

static void power_shutdown(void)
{
    kprintf("[SHELL] Shutting down\n");
    if (g_ready) power_screen("Shutting down");
    NetShutdown();                                  /* (a DHCPv6 Release to the server) */
    UmSaveAll();
    AcpiPowerOff();
    kprintf("[SHELL] The machine didn't power off\n");
    if (g_ready) power_screen("It's now safe to turn off your computer");
    cli();
    for (;;) hlt();
}

/* Sleep (S3): drive C: is saved first, in case the machine never wakes */
static bool power_sleep(void)
{
    if (!UmScanoutQuiesce(UM_SCANOUT_TRANSITION_TRY)) return false;
    UmWmRolePoll(false);
    kprintf("[SHELL] Sleeping\n");
    UmSaveAll();
    g_sleeping = true;
    bool ok = SleepEnter();
    sched_sleep_tick();                           /* the tick count catches up */
    g_desktop_beat = sched_ticks();
    g_sleeping = false;
    if (ok) {
        WmCursorHide();
        WmInvalidateBackground();
        WmInvalidate();
        WmCursorShow(WmCursorX(), WmCursorY());
    } else {
        kprintf("[SHELL] Sleep failed\n");
    }
    return ok;
}

bool DesktopPowerRequest(int what)
{
    if (!g_desktop_beat) {                        /* no desktop loop: do it here */
        DesktopLock();
        if (what == POWER_SLEEP) { bool ok = power_sleep(); DesktopUnlock(); return ok; }
        if (what == POWER_RESTART) power_restart(); else power_shutdown();
    }
    UINT32 n = g_sleeps;
    __atomic_store_n(&g_power_req, what, __ATOMIC_RELEASE);
    if (what != POWER_SLEEP) return true;
    while (g_sleeps == n) sched_sleep_tick();     /* until the machine is awake again */
    return g_slept;
}

/* The desktop loop: a pending request, the power button (which shuts
 * down, as Windows does by default), closing the lid (which sleeps) or a
 * thermal zone that got too hot (sleep at _HOT, shut down at _CRT) */
static void power_poll(void)
{
    if (AcpiPowerButtonPressed()) {
        kprintf("[SHELL] Power button pressed\n");
        power_shutdown();
    }
    int heat = AmlThermalRequest();
    if (heat == AML_THERMAL_SHUTDOWN) power_shutdown();
    if (AmlLidClosedEvent() && SleepSupported()) {
        kprintf("[SHELL] Lid closed: sleeping\n");
        g_slept = power_sleep();
    } else if (heat == AML_THERMAL_SLEEP && SleepSupported()) {
        g_slept = power_sleep();
    }
    int req = __atomic_exchange_n(&g_power_req, POWER_NONE, __ATOMIC_ACQ_REL);
    if (req == POWER_RESTART) power_restart();
    else if (req == POWER_SHUTDOWN) power_shutdown();
    else if (req == POWER_SLEEP) {
        g_slept = power_sleep();
        __atomic_fetch_add(&g_sleeps, 1, __ATOMIC_RELEASE);
    }
}

static void run_menu_item(const MenuItem *m)
{
    WND *w = (m->act >= MA_WIN_CLOSE && m->act <= MA_WIN_SNAP_R) ? WmWindowById(m->arg) : NULL;
    switch (m->act) {
    case MA_OPEN_ICON:      open_icon(m->arg); break;
    case MA_EXPLORER_AT:    AppOpenFolder(RamfsResolve(NULL, m->path)); break;
    case MA_TERMINAL_AT:    TerminalRun(NULL, RamfsResolve(NULL, m->path)); break;
    case MA_SETTINGS_PAGE:  SettingsOpenPage(m->arg); break;
    case MA_APP:            AppLaunch((AppId)m->arg); break;
    case MA_CLOSE_APP: {
        WND *aw = WmFindApp(m->arg);
        if (aw) WmRequestClose(aw);
        break; }
    case MA_WIN_CLOSE:      if (w) WmRequestClose(w); break;
    case MA_WIN_MIN:        if (w) WmShellMinimize(w); break;
    case MA_WIN_MAX:        if (w) { WmSetActive(w); WmSnap(w, WM_SNAP_MAX); } break;
    case MA_WIN_RESTORE:    if (w) { WmSetActive(w); WmSnap(w, WM_SNAP_RESTORE); } break;
    case MA_WIN_SNAP_L:     if (w) { WmSetActive(w); WmSnap(w, WM_SNAP_LEFT); } break;
    case MA_WIN_SNAP_R:     if (w) { WmSetActive(w); WmSnap(w, WM_SNAP_RIGHT); } break;
    case MA_SHOW_DESKTOP:   WmShowDesktopToggle(); break;
    case MA_THEME_NEXT:     DesktopSetTheme((g_theme + 1) % NOVA_WM_WALLPAPER_THEME_COUNT); break;
    case MA_SLEEP:          power_sleep(); break;
    case MA_RESTART:        power_restart(); break;
    case MA_SHUTDOWN:       power_shutdown(); break;
    case MA_LOCK:           LogonLock(); break;
    case MA_SIGN_OUT:       LogonSignOut(um_session_rid()); break;
    case MA_SWITCH_USER:    LogonSwitchTo((UINT32)m->arg); break;
    default: break;
    }
}

/* -----------------------------------------------------------------------
 * Start menu
 * ----------------------------------------------------------------------- */
static bool g_start_open;
static GdiRect L_start;
static char g_query[48];
static int  g_query_len;
static int  g_sel;                     /* selected search result */

static const AppId g_pinned[] = {
    APP_TERMINAL, APP_EXPLORER, APP_NOTEPAD, APP_SETTINGS, APP_CALENDAR, APP_FIREFOX,
    APP_STORE,
};
#define N_PINNED ((int)(sizeof(g_pinned) / sizeof(g_pinned[0])))
static const char *g_pinned_cap[N_PINNED] = {
    "Terminal", "Files", "Notepad", "Settings", "Calendar", "Firefox", "Store",
};

/* Programs installed in C:\Programs (rescanned when the menu opens); room
 * for every one a full C:\Programs holds, so search finds the last ones too */
#define MAX_PROGS 256
static struct {
    char name[32]; char path[RAMFS_PATH_MAX]; bool hidden, link, pkg;
    char logo[RAMFS_PATH_MAX];         /* a packaged app's tile logo (the manifest's), or "" */
} g_progs[MAX_PROGS];
static int g_nprogs;

/* Shortcuts installers put in the Start menu's Programs folder (and one
 * level of folders below it) */
#define START_MENU_PROGRAMS "\\AppData\\Roaming\\Start Menu\\Programs"
static void scan_links(RamNode *dir, int depth)
{
    for (RamNode *c = dir ? dir->child : NULL; c && g_nprogs < MAX_PROGS; c = c->next) {
        if (c->dir) { if (depth < 1) scan_links(c, depth + 1); continue; }
        if (!ends_with_ci(c->name, ".lnk") || !AppLinkTarget(c)) continue;
        strncpy(g_progs[g_nprogs].name, c->name, sizeof(g_progs[0].name) - 1);
        g_progs[g_nprogs].name[sizeof(g_progs[0].name) - 1] = '\0';
        char *dot = strrchr(g_progs[g_nprogs].name, '.');
        if (dot && ends_with_ci(dot, ".lnk")) *dot = '\0';
        RamfsPath(c, g_progs[g_nprogs].path, sizeof(g_progs[0].path));
        const char *n = g_progs[g_nprogs].name;
        g_progs[g_nprogs].link = true;
        g_progs[g_nprogs].hidden = !strncmp(n, "Uninstall", 9) || !strncmp(n, "uninstall", 9);
        g_nprogs++;
    }
}

/* A path the package repository holds ("C:\Programs\..."), as the C:
 * drive's ("\Programs\...") */
static const char *drive_c_path(const char *p)
{
    return (p[0] == 'C' || p[0] == 'c') && p[1] == ':' ? p + 2 : p;
}

/* The applications of the packages installed for the account on the
 * screen (Windows' Start lists packaged apps from the package repository,
 * not from shortcuts): userland/programs/appx.c records each one's
 * display name, program and tile logo (HKCU\Software\Classes\Local
 * Settings\...\AppModel\Repository\Packages\<full name>\Applications\<id>);
 * framework packages and AppListEntry="none" applications are left out */
#define PKG_REPO_USER "Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages"
static void scan_packages(void)
{
    char sid[64], repo[256];
    um_account_sid_string(um_session_rid(), sid, sizeof(sid));
    ksnprintf(repo, sizeof(repo), "User\\%s\\" PKG_REPO_USER, sid);
    for (UINT32 i = 0; g_nprogs < MAX_PROGS; i++) {
        UINT16 w[128];
        char full[128], key[256], root[RAMFS_PATH_MAX];
        int n = um_registry_enum_key(repo, i, w, 127, NULL);
        if (n < 0) break;
        for (int k = 0; k < n && k < 127; k++) full[k] = w[k] < 0x80 ? (char)w[k] : '?';
        full[n < 127 ? n : 127] = '\0';
        UINT32 fw = 0;
        ksnprintf(key, sizeof(key), "%s\\%s", repo, full);
        if ((um_registry_get_dword(key, "Framework", &fw) && fw) ||
            !um_registry_get_sz(key, "PackageRootFolder", root, sizeof(root)))
            continue;
        ksnprintf(key, sizeof(key), "%s\\%s\\Applications", repo, full);
        for (UINT32 j = 0; g_nprogs < MAX_PROGS; j++) {
            char id[64], akey[256], exe[RAMFS_PATH_MAX], show[16] = "";
            int m = um_registry_enum_key(key, j, w, 63, NULL);
            if (m < 0) break;
            for (int k = 0; k < m && k < 63; k++) id[k] = w[k] < 0x80 ? (char)w[k] : '?';
            id[m < 63 ? m : 63] = '\0';
            ksnprintf(akey, sizeof(akey), "%s\\%s", key, id);
            um_registry_get_sz(akey, "AppListEntry", show, sizeof(show));
            if (!strcmp(show, "none") || !um_registry_get_sz(akey, "Executable", exe, sizeof(exe))) continue;
            char *e = g_progs[g_nprogs].path;
            ksnprintf(e, sizeof(g_progs[0].path), "%s\\%s", drive_c_path(root), exe);
            if (!RamfsResolve(NULL, e)) continue;
            if (!um_registry_get_sz(akey, "DisplayName", g_progs[g_nprogs].name, sizeof(g_progs[0].name)))
                strncpy(g_progs[g_nprogs].name, id, sizeof(g_progs[0].name) - 1);
            g_progs[g_nprogs].name[sizeof(g_progs[0].name) - 1] = '\0';
            char logo[RAMFS_PATH_MAX] = "";
            um_registry_get_sz(akey, "Logo", logo, sizeof(logo));
            strncpy(g_progs[g_nprogs].logo, drive_c_path(logo), sizeof(g_progs[0].logo) - 1);
            g_progs[g_nprogs].logo[sizeof(g_progs[0].logo) - 1] = '\0';
            g_progs[g_nprogs].link = g_progs[g_nprogs].hidden = false;
            g_progs[g_nprogs].pkg = true;
            g_nprogs++;
        }
    }
}

static RamNode *prog_icon_node(int i)
{
    RamNode *logo = g_progs[i].logo[0] ? RamfsResolve(NULL, g_progs[i].logo) : NULL;
    if (logo && !logo->dir) return logo;      /* a packaged app's tile logo */
    return g_progs[i].link ? RamfsResolve(NULL, g_progs[i].path) : NULL;
}

static const char *prog_icon_name(int i)
{
    return g_progs[i].path[0] ? g_progs[i].path : g_progs[i].name;
}

static void draw_prog_icon(int i, int x, int y, int s)
{
    RamNode *node = prog_icon_node(i);
    if (node) AppDrawNodeIcon(node, x, y, s);
    else AppDrawProgramIcon(prog_icon_name(i), x, y, s);
}

/* Programs in C:\Windows\System32 the Start menu lists by name, as
 * Windows lists Calculator and its Windows Tools */
static const struct { const char *name, *path; } g_tools[] = {
    { "Calculator", "\\Windows\\System32\\calc.exe" },
    { "Device Manager", "\\Windows\\System32\\devmgmt.exe" },
    { "Event Viewer", "\\Windows\\System32\\eventvwr.exe" },
    { "Disk Management", "\\Windows\\System32\\diskmgmt.exe" },
};

static void scan_programs(void)
{
    g_nprogs = 0;
    memset(g_progs, 0, sizeof(g_progs));
    scan_links(RamfsResolve(NULL, START_MENU_PROGRAMS), 0);  /* installed apps first */
    scan_packages();                                         /* ... and packaged apps */
    for (unsigned i = 0; i < sizeof(g_tools) / sizeof(g_tools[0]) && g_nprogs < MAX_PROGS; i++) {
        if (!RamfsResolve(NULL, g_tools[i].path)) continue;
        strncpy(g_progs[g_nprogs].name, g_tools[i].name, sizeof(g_progs[0].name) - 1);
        g_progs[g_nprogs].name[sizeof(g_progs[0].name) - 1] = '\0';
        strncpy(g_progs[g_nprogs].path, g_tools[i].path, sizeof(g_progs[0].path) - 1);
        g_progs[g_nprogs].path[sizeof(g_progs[0].path) - 1] = '\0';
        g_progs[g_nprogs].link = g_progs[g_nprogs].hidden = false;
        g_nprogs++;
    }
    RamNode *pd = RamfsResolve(NULL, "\\Programs");
    for (RamNode *c = pd ? pd->child : NULL; c && g_nprogs < MAX_PROGS; c = c->next) {
        char exe[RAMFS_NAME_MAX + 8];
        RamNode *node = NULL;
        if (c->dir) {                                    /* C:\Programs\NAME\NAME.exe */
            ksnprintf(exe, sizeof(exe), "%s.exe", c->name);
            node = RamfsFind(c, exe);
        } else if (ends_with_ci(c->name, ".exe")) {
            node = c;
        }
        if (!node || node->dir) continue;
        int app = AppForProgram(node->name);
        if (app >= 0) continue;                          /* has its own tile */
        strncpy(g_progs[g_nprogs].name, c->name, sizeof(g_progs[0].name) - 1);
        g_progs[g_nprogs].name[sizeof(g_progs[0].name) - 1] = '\0';
        char *dot = strrchr(g_progs[g_nprogs].name, '.');
        if (dot && !c->dir) *dot = '\0';
        RamfsPath(node, g_progs[g_nprogs].path, sizeof(g_progs[0].path));
        /* self-tests and fault demos stay out of the grid (search finds them) */
        const char *n = g_progs[g_nprogs].name;
        g_progs[g_nprogs].link = false;
        g_progs[g_nprogs].hidden = ends_with_ci(n, "test") || !strcmp(n, "crash") ||
                                   !strcmp(n, "spin") || !strcmp(n, "threads");
        g_nprogs++;
    }
}

static void launch_program(int i)
{
    if (i < 0 || i >= g_nprogs) return;
    RamNode *exe = RamfsResolve(NULL, g_progs[i].path);
    if (exe && g_progs[i].link) AppOpenFile(exe);        /* a shortcut */
    else if (exe && g_progs[i].pkg) {                /* a packaged app: by its program's path, in its folder */
        char cmd[RAMFS_PATH_MAX + 6];
        ksnprintf(cmd, sizeof(cmd), "\"C:%s\"", g_progs[i].path);
        kprintf("[START] %s: a packaged app\n", g_progs[i].name);
        AppRunProgram(exe, cmd);
    }
    else if (exe) AppRunProgram(exe, g_progs[i].name);
}

/* ---- search ---- */
typedef enum { R_APP, R_PROG, R_SETTING, R_FOLDER, R_FILE } ResKind;
#define MAX_RESULTS NOVA_WM_START_MAX_RESULTS
static struct {
    ResKind kind;
    int     arg;                       /* app id / program index / settings page */
    char    name[48];
    char    sub[RAMFS_PATH_MAX];       /* subtitle; the path for folders and files */
    int     score;                     /* lower = better */
} g_res[MAX_RESULTS];
static int g_nres;

/* (besides each Settings page: SettingsPageName/Keys) */
static const struct { const char *name; const char *keys; int page; } g_setting_items[] = {
    { "Add an account",  "add account user other new", SETTINGS_ACCOUNTS_ADD },
};
#define N_SETTING_ITEMS ((int)(sizeof(g_setting_items) / sizeof(g_setting_items[0])))

static void add_result(ResKind kind, int arg, const char *name, const char *sub, int score)
{
    /* keep the best MAX_RESULTS, ordered by score (stable) */
    int pos = g_nres;
    while (pos > 0 && g_res[pos - 1].score > score) pos--;
    if (pos >= MAX_RESULTS) return;
    int last = g_nres < MAX_RESULTS ? g_nres : MAX_RESULTS - 1;
    for (int i = last; i > pos; i--) g_res[i] = g_res[i - 1];
    g_res[pos].kind = kind;
    g_res[pos].arg = arg;
    strncpy(g_res[pos].name, name, sizeof(g_res[0].name) - 1);
    g_res[pos].name[sizeof(g_res[0].name) - 1] = '\0';
    strncpy(g_res[pos].sub, sub, sizeof(g_res[0].sub) - 1);
    g_res[pos].sub[sizeof(g_res[0].sub) - 1] = '\0';
    g_res[pos].score = score;
    if (g_nres < MAX_RESULTS) g_nres++;
}

/* 0: name starts with the query, 1: a word does, 2: anywhere; -1: no */
static int match(const char *name, const char *q)
{
    int at = ci_find(name, q);
    if (at < 0) return -1;
    if (at == 0) return 0;
    char before = name[at - 1];
    return (before == ' ' || before == '-' || before == '_' || before == '.') ? 1 : 2;
}

static void search_tree(RamNode *dir, int depth)
{
    for (RamNode *c = dir->child; c; c = c->next) {
        /* system files and program resources would drown the results */
        if (depth == 0 && (!strcmp(c->name, "Windows") || !strcmp(c->name, "Programs"))) continue;
        int m = match(c->name, g_query);
        if (m >= 0) {
            char path[RAMFS_PATH_MAX];
            RamfsPath(c, path, sizeof(path));
            add_result(c->dir ? R_FOLDER : R_FILE, 0, c->name, path, (c->dir ? 30 : 40) + m);
        }
        if (c->dir && depth < 6) search_tree(c, depth + 1);
    }
}

static void run_search(void)
{
    g_nres = 0;
    g_sel = 0;
    if (!g_query_len) return;
    for (int i = 0; i < APP_COUNT; i++) {
        const AppInfo *a = AppGetInfo((AppId)i);
        if (!a->builtin) continue;                       /* placeholders aren't real apps */
        int m = match(a->name, g_query);
        if (m >= 0) add_result(R_APP, i, a->name, "App", m);
    }
    for (int i = 0; i < g_nprogs; i++) {
        int m = match(g_progs[i].name, g_query);
        if (m >= 0) add_result(R_PROG, i, g_progs[i].name, g_progs[i].path, 10 + m);
    }
    for (int i = 0; i < SettingsPageCount(); i++) {
        int m = match(SettingsPageName(i), g_query);
        if (m < 0 && ci_find(SettingsPageKeys(i), g_query) >= 0) m = 2;
        if (m >= 0) add_result(R_SETTING, i, SettingsPageName(i), "Settings", 20 + m);
    }
    for (int i = 0; i < N_SETTING_ITEMS; i++) {
        int m = match(g_setting_items[i].name, g_query);
        if (m < 0 && ci_find(g_setting_items[i].keys, g_query) >= 0) m = 2;
        if (m >= 0) add_result(R_SETTING, g_setting_items[i].page, g_setting_items[i].name,
                               "Settings", 20 + m);
    }
    search_tree(RamfsRoot(), 0);
}

static void open_result(int i)
{
    if (i < 0 || i >= g_nres) return;
    switch (g_res[i].kind) {
    case R_APP:     AppLaunch((AppId)g_res[i].arg); break;
    case R_PROG:    launch_program(g_res[i].arg); break;
    case R_SETTING: SettingsOpenPage(g_res[i].arg); break;
    case R_FOLDER:  AppOpenFolder(RamfsResolve(NULL, g_res[i].sub)); break;
    case R_FILE:    AppOpenFile(RamfsResolve(NULL, g_res[i].sub)); break;
    }
}

static void result_icon(int i, GdiRect icon)
{
    int x = icon.x, y = icon.y, s = icon.w;
    switch (g_res[i].kind) {
    case R_APP:     AppDrawIcon((AppId)g_res[i].arg, x, y, s); break;
    case R_PROG:    draw_prog_icon(g_res[i].arg, x, y, s); break;
    case R_SETTING: AppDrawIcon(APP_SETTINGS, x, y, s); break;
    case R_FOLDER:  AppDrawFolderIcon(x, y, s); break;
    case R_FILE:    AppDrawNodeIcon(RamfsResolve(NULL, g_res[i].sub), x, y, s); break;
    }
}

static const char *kind_label(ResKind k)
{
    switch (k) {
    case R_APP: return "App";
    case R_PROG: return "Program";
    case R_SETTING: return "Settings";
    case R_FOLDER: return "Folder";
    default: return "File";
    }
}

/* ---- drawing ---- */
static void search_glyph(GdiRect icon, GdiColor color)
{
    AppDrawGlyph(GL_SEARCH, icon.x, icon.y, icon.w, color);
}

static void draw_search_box(GdiRect r)
{
    StartPaintSearch(r, g_query_len ? g_query : "", ACCENT, search_glyph);
}

static void describe_result_labels(int i, int w, char title[96], char subtitle[96])
{
    fit_text(g_res[i].name, w - 60, title, 96, true);
    char sub[RAMFS_PATH_MAX + 16];
    if (g_res[i].kind == R_FOLDER || g_res[i].kind == R_FILE || g_res[i].kind == R_PROG)
        ksnprintf(sub, sizeof(sub), "%s  -  %s", g_res[i].kind == R_FILE
                  ? AppFileTypeName(RamfsResolve(NULL, g_res[i].sub)) : kind_label(g_res[i].kind),
                  g_res[i].sub);
    else
        ksnprintf(sub, sizeof(sub), "%s", kind_label(g_res[i].kind));
    fit_text(sub, w - 60, subtitle, 96, false);
}

static void draw_results(GdiRect body, bool replayed)
{
    int x = body.x, y = body.y;
    if (!replayed) StartPaintResultsHeading(x, y, g_nres != 0);
    if (!g_nres) return;
    y += 26;
    for (int i = 0; i < g_nres; i++) {
        GdiRect row;
        if (replayed) {
            row = StartResultRowRect(x, y, body.w);
        } else {
            row = StartPaintResultRow(x, y, body.w, i == g_sel, hovered(ACT_RESULT, i), i, result_icon);
            char title[96], subtitle[96];
            describe_result_labels(i, body.w, title, subtitle);
            StartPaintResultLabel(x, y, title, true);
            StartPaintResultLabel(x, y, subtitle, false);
        }
        HOT_OV(row, ACT_RESULT, i);
        y += 48;
    }
    if (!replayed) StartPaintResultsHint(x, y + 8);
}

typedef struct {
    NovaWmStartHomePaint *paint;
    UINT32 *pixels;
    unsigned wanted, index;
    bool replayed, copied;
} HomeTraversal;

_Static_assert(N_PINNED + 12 + 10 <= NOVA_WM_START_HOME_MAX_ITEMS, "Start Home slot bound");
_Static_assert(RAMFS_PATH_MAX == sizeof(((NovaWmStartHomeItem *)0)->subtitle), "Start Home subtitle capacity");

static void home_heading(HomeTraversal *home, int x, int y, int w, StartHomeSection section)
{
    if (home->paint) home->paint->heading[section] = y;
    else if (!home->pixels && !home->replayed) StartPaintHomeHeading(x, y, w, section);
}

static void home_asset(ActKind kind, int arg, RamNode *file, int side, int scale,
                       NovaWmIconPaint *icon, UINT32 *pixels)
{
    if (kind == ACT_APP) {
        AppDescribeIcon((AppId)arg, side, scale, icon, pixels);
    } else {
        RamNode *node = kind == ACT_PROG ? prog_icon_node(arg) : file;
        if (node) AppDescribeNodeIcon(node, side, scale, icon, pixels);
        else if (kind == ACT_PROG) AppDescribeProgramIcon(prog_icon_name(arg), side, scale, icon, pixels);
    }
}

static void home_item(HomeTraversal *home, int x, int y, int w, StartHomeSection section,
                      ActKind kind, int arg, RamNode *file, const char *title, const char *subtitle)
{
    bool hot = hovered(kind, arg);
    if (home->paint || home->pixels) {
        unsigned index = home->index++;
        if (index >= NOVA_WM_START_HOME_MAX_ITEMS) return;
        if (!home->paint && index != home->wanted) return;
        NovaWmStartHomeItem item = {
            .x = x, .y = y, .width = w, .section = (UINT32)section,
            .flags = hot ? NOVA_WM_START_HOME_HOVER : 0,
        };
        UINT32 *pixels = index == home->wanted ? home->pixels : NULL;
        home_asset(kind, arg, file, (int)StartHomeIconSide(section), GdiScale(), &item.icon, pixels);
        if (pixels) home->copied = item.icon.kind == NOVA_WM_ICON_ARGB;
        if (home->paint) {
            strncpy(item.name, title, sizeof(item.name) - 1);
            if (subtitle) strncpy(item.subtitle, subtitle, sizeof(item.subtitle) - 1);
            home->paint->items[index] = item;
            home->paint->count = index + 1;
        }
        return;
    }

    StartHomeTile tile = home->replayed ? StartHomeTileFor(x, y, w, section) :
                                        StartPaintHomeTile(x, y, w, section, hot);
    if (!home->replayed) {
        if (kind == ACT_APP) AppDrawIcon((AppId)arg, tile.icon.x, tile.icon.y, tile.icon.w);
        else if (kind == ACT_PROG) draw_prog_icon(arg, tile.icon.x, tile.icon.y, tile.icon.w);
        else AppDrawNodeIcon(file, tile.icon.x, tile.icon.y, tile.icon.w);
        StartPaintHomeLabels(tile.hit, section, title, subtitle);
    }
    HOT_OV(tile.hit, kind, arg);
}

static void draw_home(GdiRect body, HomeTraversal *home)
{
    int x = body.x, y = body.y, w = body.w, bottom = body.y + body.h;
    home_heading(home, x, y, w, START_HOME_PINNED);
    y += 28;
    int col = w / N_PINNED;
    for (int i = 0; i < N_PINNED; i++)
        home_item(home, x + i * col, y, col, START_HOME_PINNED,
                  ACT_APP, g_pinned[i], NULL, g_pinned_cap[i], NULL);
    y += 96;

    /* Programs from C:\Programs */
    int shown = 0;
    for (int i = 0; i < g_nprogs; i++) if (!g_progs[i].hidden) shown++;
    if (shown) {
        home_heading(home, x, y, w, START_HOME_PROGRAM);
        y += 28;
        int per_row = 6, k = 0;
        for (int i = 0; i < g_nprogs && k < 2 * per_row; i++) {
            if (g_progs[i].hidden) continue;
            int cx = x + (k % per_row) * col, cy = y + (k / per_row) * 72;
            char cap[40];
            fit_text(g_progs[i].name, col - 8, cap, sizeof(cap), false);
            home_item(home, cx, cy, col, START_HOME_PROGRAM, ACT_PROG, i, NULL, cap, NULL);
            k++;
        }
        y += ((k + per_row - 1) / per_row) * 72 + 14;
    }

    home_heading(home, x, y, w, START_HOME_RECENT);
    y += 28;
    AppId apps[4];
    RamNode *files[6];
    int na = AppRecent(apps, 4), nf = AppRecentFiles(files, 6);
    if (!na && !nf) {
        if (home->paint) home->paint->flags |= NOVA_WM_START_HOME_EMPTY_RECENTS;
        else if (!home->pixels && !home->replayed) StartPaintHomeEmptyRecents(x, y);
        return;
    }
    int half = w / 2;
    for (int i = 0; i < na + nf; i++) {
        int cx = x + (i % 2) * half, cy = y + (i / 2) * 44;
        if (cy + 40 > bottom) break;
        bool app = i < na;
        char name[48], sub[RAMFS_PATH_MAX];
        RamNode *file = app ? NULL : files[i - na];
        if (app) {
            fit_text(AppGetInfo(apps[i])->name, half - 60, name, sizeof(name), false);
            ksnprintf(sub, sizeof(sub), "App");
        } else {
            fit_text(file->name, half - 60, name, sizeof(name), false);
            char path[RAMFS_PATH_MAX];
            RamfsPath(file->parent ? file->parent : file, path, sizeof(path));
            fit_text(path, half - 60, sub, sizeof(sub), false);
        }
        home_item(home, cx, cy, half, START_HOME_RECENT, app ? ACT_APP : ACT_RECENT,
                  app ? (int)apps[i] : i - na, file, name, sub);
    }
}

static GdiRect start_panel(int sw)
{
    GdiRect work = WmWorkArea();
    int mw = 640; if (mw > sw - 40) mw = sw - 40;
    int mh = 620; if (mh > work.h - 24) mh = work.h - 24;
    int mx = (sw - mw) / 2;
    int my = work.y + work.h - mh - 4;
    if (my < 12) my = 12;
    return RECT(mx, my, mw, mh);
}

static const struct { ActKind kind; int arg; uint32_t hover; } start_controls[] = {
    { ACT_APP, APP_EXPLORER, NOVA_WM_START_FILES_HOVER },
    { ACT_APP, APP_SETTINGS, NOVA_WM_START_PREFS_HOVER },
    { ACT_POWER, 0, NOVA_WM_START_POWER_HOVER },
};

static void describe_start_footer(NovaWmStartFooterPaint *footer)
{
    *footer = (NovaWmStartFooterPaint){0};
    RtcTime t;
    TzLocalNow(&t);
    footer->greeting = t.hour < 12 ? NOVA_WM_START_MORNING :
                       t.hour < 18 ? NOVA_WM_START_AFTERNOON : NOVA_WM_START_EVENING;
    AppUserName(footer->user, sizeof(footer->user));
    for (int i = 0, n = 0; footer->user[i] && n < 2; i++) {
        const char *user = footer->user;
        if (user[i] == ' ' || (i && user[i - 1] != ' ')) continue;
        footer->initials[n++] = user[i] >= 'a' && user[i] <= 'z' ? (char)(user[i] - 32) : user[i];
    }
    if (hovered(ACT_USER, 0)) footer->flags |= NOVA_WM_START_USER_HOVER;
    for (int i = 0; i < 3; i++)
        if (hovered(start_controls[i].kind, start_controls[i].arg))
            footer->flags |= start_controls[i].hover;
}

static const UINT32 *start_account_picture(void)
{
    char pic[96];
    RamNode *node = um_account_picture(um_session_rid(), pic, sizeof(pic)) ? RamfsResolve(NULL, pic + 2) : NULL;
    return node && !node->dir ? WallpaperThumb(node) : NULL;
}

bool DesktopCopyStartAccountPicture(UINT32 *pixels)
{
    if (!g_start_open || LogonActive() || ConsentActive()) return false;
    const UINT32 *picture = start_account_picture();
    if (!picture) return false;
    if (pixels) memcpy(pixels, picture, NOVA_WM_WALLPAPER_THUMB_PIXELS * sizeof(UINT32));
    return true;
}

static void draw_start_menu(bool replayed)
{
    if (!g_start_open) { L_start = RECT(0, 0, 0, 0); return; }
    L_start = start_panel(GdiScreenW());
    if (!replayed) StartPaintPanel(L_start, DesktopAurora());
    HOT_OV(L_start, ACT_SWALLOW, 0);

    StartSearchLayout layout = StartSearchLayoutFor(L_start);
    if (!replayed) draw_search_box(layout.search);
    if (g_query_len) draw_results(layout.body, replayed);
    else {
        HomeTraversal home = {.replayed = replayed};
        draw_home(layout.body, &home);
    }

    NovaWmStartFooterPaint footer;
    describe_start_footer(&footer);
    StartFooterHits hits = StartFooterLayoutFor(L_start, &footer);
    if (!replayed) StartPaintFooter(L_start, &footer, &hits, start_account_picture());
    HOT_OV(hits.user, ACT_USER, 0);
    for (int i = 0; i < 3; i++)
        HOT_OV(hits.controls[i], start_controls[i].kind, start_controls[i].arg);
}

static void start_open(bool open)
{
    if (open && !g_start_open) {
        scan_programs();
        g_query_len = 0;
        g_query[0] = '\0';
        g_nres = 0;
        g_sel = 0;
    }
    g_start_open = open;
    WmInvalidate();
}

/* -----------------------------------------------------------------------
 * Dock
 * ----------------------------------------------------------------------- */
typedef struct { DockKind kind; int arg; char tip[WM_TITLE_MAX]; GdiRect r; } DockItem;

static const AppId g_dock_apps[] = {
    APP_TERMINAL, APP_EXPLORER, APP_NOTEPAD, APP_SETTINGS, APP_CALENDAR, APP_FIREFOX,
    APP_STORE,
};
#define N_DOCK_APPS ((int)(sizeof(g_dock_apps) / sizeof(g_dock_apps[0])))
#define MAX_TASKS   8
#define DOCK_H      NOVA_DOCK_HEIGHT
#define TRAY_W      NOVA_DOCK_TRAY_WIDTH

#define DOCK_FIXED_COUNT (2 + N_DOCK_APPS)
_Static_assert(DOCK_FIXED_COUNT + MAX_TASKS == NOVA_WM_DOCK_MAX_ITEMS, "Dock snapshot capacity");

typedef struct { GdiRect panel, network, clock; } TrayLayout;
typedef struct {
    DockItem items[NOVA_WM_DOCK_MAX_ITEMS];
    int count;
    GdiRect panel;
    TrayLayout tray;
} DesktopDockLayout;

static DesktopDockLayout g_dock;
static int g_dock_hover = -1;            /* index into the dock, -2 = clock, -3 = network */

static TrayLayout tray_layout(int sw, int sh)
{
    int y = sh - DOCK_H - 12;
    GdiRect panel = RECT(sw - TRAY_W - 12, y, TRAY_W, DOCK_H);
    GdiRect net = RECT(panel.x + 6, y + 8, 40, DOCK_H - 16);
    int clock_x = net.x + net.w + 4;
    return (TrayLayout){ panel, net, RECT(clock_x, y + 6, panel.x + panel.w - 6 - clock_x, DOCK_H - 12) };
}

static int dock_task_ids(int ids[WM_MAX_WINDOWS])
{
    WND *wins[WM_MAX_WINDOWS];
    int n = WmListWindows(wins, WM_MAX_WINDOWS);
    /* stable order: by id (creation) */
    int k = 0;
    for (int i = 0; i < n; i++) {             /* windows without a pinned dock app */
        bool pinned = false;
        for (int j = 0; j < N_DOCK_APPS; j++) if (wins[i]->app == (int)g_dock_apps[j]) pinned = true;
        if (!pinned) ids[k++] = wins[i]->id;
    }
    return k;
}

/* The dock's items: fixed ones, then a button per program window that
 * has no dock icon of its own */
static void build_dock_layout(DesktopDockLayout *layout, int sw, int sh)
{
    layout->count = 0;
    layout->items[layout->count++] = (DockItem){ DK_START, 0, "Start", {0} };
    layout->items[layout->count++] = (DockItem){ DK_SEARCH, 0, "Search", {0} };
    for (int i = 0; i < N_DOCK_APPS; i++) {
        DockItem *d = &layout->items[layout->count++];
        d->kind = DK_APP;
        d->arg = g_dock_apps[i];
        strncpy(d->tip, AppGetInfo(g_dock_apps[i])->name, sizeof(d->tip) - 1);
        d->tip[sizeof(d->tip) - 1] = '\0';
    }
    int ids[WM_MAX_WINDOWS];
    int k = dock_task_ids(ids);
    for (int i = 1; i < k; i++) for (int j = i; j > 0 && ids[j - 1] > ids[j]; j--) {
        int t = ids[j]; ids[j] = ids[j - 1]; ids[j - 1] = t;
    }
    for (int i = 0; i < k && i < MAX_TASKS; i++) {
        WND *w = WmWindowById(ids[i]);
        DockItem *d = &layout->items[layout->count++];
        d->kind = DK_TASK;
        d->arg = ids[i];
        strncpy(d->tip, w->title, sizeof(d->tip) - 1);
        d->tip[sizeof(d->tip) - 1] = '\0';
    }

    /* The dock is centred. The tray is its own glass block at the right edge. */
    layout->tray = tray_layout(sw, sh);
    bool has_tasks = layout->count > DOCK_FIXED_COUNT;
    NovaWmTrayRect panel = NovaDockPanel(sw, sh, layout->count, has_tasks);
    layout->panel = RECT(panel.x, panel.y, panel.w, panel.h);
    for (int i = 0; i < layout->count; i++) {
        NovaWmTrayRect item = NovaDockItem(panel, i, DOCK_FIXED_COUNT);
        layout->items[i].r = RECT(item.x, item.y, item.w, item.h);
    }
}

static void dock_layout(void)
{
    build_dock_layout(&g_dock, GdiScreenW(), GdiScreenH());
}

/* Live clock strings, refreshed from the RTC each minute. */
static char g_clock_time[12] = "12:00 PM";
static char g_clock_date[12] = "01/01/2026";
static char g_clock_long[48] = "";
static char g_clock_short[32] = "";

#include "aurora_workspace.h"

static void draw_tooltip(int cx, int bottom, const char *text)
{
    char buf[WM_TITLE_MAX];
    fit_text(text, 300, buf, sizeof(buf), false);
    DockPaintTooltip(cx, bottom, GdiScreenW(), buf);
}

static bool net_up(char *tip, int cap)
{
    NetStatus st;
    NetGetStatus(&st);
    if (st.configured) {
        char ip[20];
        NetFormatIp(st.ip, ip, sizeof(ip));
        ksnprintf(tip, cap, "Ethernet: connected (%s)", ip);
        return true;
    }
    ksnprintf(tip, cap, st.present ? (st.link ? "Ethernet: getting an address..." : "Ethernet: cable unplugged")
                                   : "No network adapter");
    return false;
}

#ifdef NOVA_WM_SURFACES_ONLY
static bool ordinary_user_desktop(void)
{
    UINT32 session = um_session_rid();
    return session && um_session_signed_in(session) && !SetupIsLive() && !RecoverySafeMode() &&
           !LogonActive() && !ConsentActive() && !UmScanoutProtecting();
}
#endif

static bool external_shell(void)
{
#ifdef NOVA_WM_SURFACES_ONLY
    if (ordinary_user_desktop()) return true;
#endif
    return UmDesktopShellDisabled() || UmDesktopShellVisible();
}

/* Whether the dock (and the tray beside it) steps aside for a full-screen
 * program: the active window covers the whole primary display, as a game
 * in full-screen mode does (SDL's borderless full-screen window, or a
 * captionless window the size of the screen).  Windows' taskbar does the
 * same.  It comes back when the program goes to a window, loses the focus
 * or Start opens (the Windows key). */
static bool dock_hidden(void)
{
    if (external_shell()) return true;
    if (g_start_open || g_menu.open) return false;
    WND *w = WmActiveWindow();
    if (!w || !w->visible || w->minimized) return false;
    GdiRect f = w->frame;
    return f.x <= 0 && f.y <= 0 && f.x + f.w >= GdiScreenW() && f.y + f.h >= GdiScreenH();
}

static DockRunning draw_dock_asset(void *context, DockKind kind, int arg,
                                   GdiRect icon, GdiColor color)
{
    const WND *active = context;
    WND *w = NULL;
    switch (kind) {
    case DK_START:  AppDrawGlyph(GL_NOVA, icon.x, icon.y, icon.w, color); break;
    case DK_SEARCH: AppDrawGlyph(GL_SEARCH, icon.x, icon.y, icon.w, color); break;
    case DK_APP:
        AppDrawIcon((AppId)arg, icon.x, icon.y, icon.w);
        w = WmFindApp(arg);
        break;
    case DK_TASK:
        w = WmWindowById(arg);
        if (w) AppDrawWindowIcon(w, icon.x, icon.y, icon.w);
        break;
    }
    return (DockRunning){ .running = w != NULL, .focused = w && w == active };
}

static NovaWmTrayRect tray_snapshot_rect(GdiRect r)
{
    return (NovaWmTrayRect){ r.x, r.y, r.w, r.h };
}

static void describe_tray(TrayLayout layout, int sw, NovaWmTrayPaint *out)
{
    *out = (NovaWmTrayPaint){
        .panel = tray_snapshot_rect(layout.panel),
        .network = tray_snapshot_rect(layout.network),
        .clock = tray_snapshot_rect(layout.clock),
        .flags = DesktopAurora() ? NOVA_WM_TRAY_AURORA : 0,
        .screen_width = sw,
    };
    strncpy(out->time, g_clock_time, sizeof(out->time) - 1);
    strncpy(out->date, g_clock_date, sizeof(out->date) - 1);

    char net_tip[64];
    if (net_up(net_tip, sizeof(net_tip))) out->flags |= NOVA_WM_TRAY_NETWORK_UP;
    if (g_dock_hover == -3) out->flags |= NOVA_WM_TRAY_NETWORK_HOVER;
    if (g_dock_hover == -2) out->flags |= NOVA_WM_TRAY_CLOCK_HOVER;

    if (!g_menu.open && (g_dock_hover == -3 || g_dock_hover == -2)) {
        bool clock = g_dock_hover == -2;
        GdiRect anchor = clock ? layout.clock : layout.network;
        out->flags |= NOVA_WM_TRAY_TOOLTIP;
        out->tooltip_center = anchor.x + anchor.w / 2;
        out->tooltip_bottom = layout.panel.y - 8;
        fit_text(clock ? g_clock_long : net_tip, 300, out->tooltip, sizeof(out->tooltip), false);
    }
}

typedef enum { DOCK_PAINT_NATIVE, DOCK_REPLAYED } DockPaintMode;

static DockItemVisual dock_item_visual(const DesktopDockLayout *layout, int index, bool aurora)
{
    const DockItem *item = &layout->items[index];
    return (DockItemVisual){
        .rect = item->r, .kind = item->kind, .arg = item->arg,
        .lifted = aurora && index == g_dock_hover,
        .lit = index == g_dock_hover || (item->kind == DK_START && g_start_open && !g_query_len) ||
               (item->kind == DK_SEARCH && g_start_open && g_query_len),
        .separator_after = index == DOCK_FIXED_COUNT - 1 && layout->count > DOCK_FIXED_COUNT,
    };
}

static GdiRect dock_item_hit(GdiRect panel, GdiRect item)
{
    return RECT(item.x - DOCK_GAP / 2, panel.y, item.w + DOCK_GAP, panel.h);
}

static const DockItem *dock_tooltip(const DesktopDockLayout *layout)
{
    if (!g_menu.open && g_dock_hover >= 0 && g_dock_hover < layout->count &&
        !(g_start_open && g_dock_hover < 2))
        return &layout->items[g_dock_hover];
    return NULL;
}

static void draw_dock(DockPaintMode mode)
{
    dock_layout();
    GdiRect panel = g_dock.panel;
    bool aurora = DesktopAurora();
    if (mode != DOCK_REPLAYED) DockPaintPanel(panel, aurora);

    WND *active = WmActiveWindow();
    for (int i = 0; i < g_dock.count; i++) {
        const DockItem *it = &g_dock.items[i];
        if (mode != DOCK_REPLAYED) {
            DockItemVisual item = dock_item_visual(&g_dock, i, aurora);
            DockPaintItem(panel, &item, ACCENT, draw_dock_asset, active);
        }
        ActKind k = it->kind == DK_START ? ACT_START : it->kind == DK_SEARCH ? ACT_SEARCH :
                    it->kind == DK_APP ? ACT_APP : ACT_TASK;
        HOT_OV(dock_item_hit(panel, it->r), k, it->arg);
    }

    if (mode == DOCK_PAINT_NATIVE) {
        NovaWmTrayPaint tray;
        describe_tray(g_dock.tray, GdiScreenW(), &tray);
        DockPaintTray(&tray);
    }
    HOT_OV(g_dock.tray.network, ACT_NET, 0);
    HOT_OV(g_dock.tray.clock, ACT_CLOCK, 0);

    const DockItem *tip = mode == DOCK_REPLAYED ? NULL : dock_tooltip(&g_dock);
    if (tip) draw_tooltip(tip->r.x + tip->r.w / 2, panel.y - 8, tip->tip);
}

static void dock_task_click(int id)
{
    WND *w = WmWindowById(id);
    if (!w) return;
    if (w->active && !w->minimized) WmShellMinimize(w);
    else WmShellActivate(w);
}

/* -----------------------------------------------------------------------
 * Alt+Tab
 * ----------------------------------------------------------------------- */
static struct { bool on; UINT32 session; int n, sel; int ids[WM_MAX_WINDOWS]; } g_switch;

static void switch_begin(bool backwards)
{
    WND *wins[WM_MAX_WINDOWS];
    int n = WmListWindows(wins, WM_MAX_WINDOWS);
    g_switch.session = um_session_rid();
    g_switch.n = 0;
    for (int i = 0; i < n; i++) {
        if (!wins[i]->away && wins[i]->session == g_switch.session)
            g_switch.ids[g_switch.n++] = wins[i]->id;
    }
    if (!g_switch.n) return;
    g_switch.sel = g_switch.n > 1 ? (backwards ? g_switch.n - 1 : 1) : 0;
    g_switch.on = true;
    WmInvalidate();
}

static void switch_step(bool backwards)
{
    if (!g_switch.n) return;
    g_switch.sel = (g_switch.sel + (backwards ? g_switch.n - 1 : 1)) % g_switch.n;
    WmInvalidate();
}

static void switch_end(bool commit)
{
    if (!g_switch.on) return;
    g_switch.on = false;
    if (commit && g_switch.session == um_session_rid()) {
        WND *w = WmWindowById(g_switch.ids[g_switch.sel]);
        if (w && !w->away && w->session == g_switch.session) WmShellActivate(w);
    }
    if (external_shell() && !LogonActive() && !ConsentActive())
        UmGuiHotkey(KEY_TAB, false, 1, false);
    WmInvalidate();
}

_Static_assert(WM_MAX_WINDOWS <= NOVA_WM_SWITCHER_MAX_CARDS, "Switcher snapshot capacity");
_Static_assert(WM_MAX_WINDOWS <= NOVA_GUI_WINDOW_LIMIT, "USER task list capacity");

bool DesktopTaskSwitchState(UINT32 session, NovaGuiTaskSwitch *out)
{
    if (!g_switch.on || g_switch.session != session) return false;
    out->count = (UINT32)g_switch.n;
    out->selected = (UINT32)g_switch.sel;
    for (int i = 0; i < g_switch.n; ++i) {
        const WND *w = WmWindowById(g_switch.ids[i]);
        if (!w || w->away || w->session != session) continue;
        NovaGuiTaskItem *item = &out->items[i];
        item->hwnd = UmGuiTaskHwnd(w, session);
        item->flags = NOVA_GUI_TASK_PRESENT | (w->minimized ? NOVA_GUI_TASK_MINIMIZED : 0);
        strncpy(item->title, w->title, sizeof(item->title) - 1);
    }
    return true;
}

static void describe_switcher(NovaWmSwitcherPaint *out)
{
    memset(out, 0, sizeof(*out));
    out->screen_width = GdiScreenW();
    out->screen_height = GdiScreenH();
    out->count = (uint32_t)g_switch.n;
    out->selected = (uint32_t)g_switch.sel;
    for (int i = 0; i < g_switch.n; i++) {
        WND *w = WmWindowById(g_switch.ids[i]);
        if (!w) continue;
        NovaWmSwitcherCard *card = &out->cards[i];
        card->window_id = (uint32_t)w->id;
        if (w->minimized) card->flags = NOVA_WM_SWITCHER_MINIMIZED;
        fit_text(w->title, SWITCHER_CARD_WIDTH - 16, card->title, sizeof(card->title), false);
    }
}

static void draw_switcher_icon(void *context, uint32_t window_id, GdiRect icon)
{
    (void)context;
    const WND *w = WmWindowById((int)window_id);
    if (w) AppDrawWindowIcon(w, icon.x, icon.y, icon.w);
}

static void draw_switcher(void)
{
    /* This scratch snapshot is only used while painting under the desktop lock. */
    static NovaWmSwitcherPaint snapshot;
    if (!g_switch.on) return;
    describe_switcher(&snapshot);
    SwitcherPaint(&snapshot, draw_switcher_icon, NULL);
}

/* -----------------------------------------------------------------------
 * Themes (public)
 * ----------------------------------------------------------------------- */
int         DesktopThemeCount(void)      { return NOVA_WM_WALLPAPER_THEME_COUNT; }
const char *DesktopThemeName(int i)      { return WallpaperThemeName((unsigned)i); }
int         DesktopTheme(void)           { return g_theme; }
bool        DesktopAurora(void)          { return g_theme == NOVA_WM_WALLPAPER_AURORA; }

void DesktopSetTheme(int i)
{
    if (i < 0 || i >= NOVA_WM_WALLPAPER_THEME_COUNT || i == g_theme) return;
    g_theme = i;
    um_registry_set_sz(PERSONALIZE_KEY, "Theme", WallpaperThemeName((unsigned)i));
    WmInvalidateBackground();
}

void DesktopSetPicture(const char *path)
{
    DesktopSetTheme(NOVA_WM_WALLPAPER_AURORA);              /* (pictures are the Aurora theme's) */
    WallpaperSet(path);
}

/* The theme chosen last time (Settings > Personalization) */
static void load_theme(void)
{
    char name[32];
    if (!um_registry_get_sz(PERSONALIZE_KEY, "Theme", name, sizeof(name))) return;
    for (int i = 0; i < NOVA_WM_WALLPAPER_THEME_COUNT; i++)
        if (!strcmp(name, WallpaperThemeName((unsigned)i))) g_theme = i;
}

bool DesktopDescribeWallpaperPaint(NovaWmWallpaperPaint *out)
{
    if (!out || !g_ready || RecoverySafeMode() || LogonActive() || ConsentActive()) return false;
    *out = (NovaWmWallpaperPaint){ .theme = (uint32_t)g_theme };
    if (g_theme == NOVA_WM_WALLPAPER_AURORA)
        WallpaperDescribeAdopted(&out->image);
    return true;
}

bool DesktopCopyWallpaperPixels(const NovaWmWallpaperPaint *expected, size_t offset, void *out, size_t bytes)
{
    if (!expected || expected->reserved || expected->theme != NOVA_WM_WALLPAPER_AURORA ||
        !g_ready || g_theme != NOVA_WM_WALLPAPER_AURORA ||
        RecoverySafeMode() || LogonActive() || ConsentActive())
        return false;
    return WallpaperCopyAdopted(&expected->image, offset, out, bytes);
}

static bool workspace_snapshot_allowed(void)
{
    int w = GdiScreenW(), h = GdiScreenH();
    return g_ready && w > 0 && w <= 32768 && h > 0 && h <= 32768 &&
           !RecoverySafeMode() && !LogonActive() && !ConsentActive();
}

static RamNode *resolve_desktop_node(RamNode *node)
{
    char path[RAMFS_PATH_MAX];
    RamfsPath(node, path, sizeof(path));
    return RamfsResolve(NULL, path);
}

static void describe_builtin_grid_icon(unsigned index, int size, int scale,
                                       NovaWmIconPaint *out, UINT32 *pixels)
{
    if (g_icons[index].kind == ICON_PC) AppDescribePcIcon(size, scale, out, pixels);
    else if (g_icons[index].kind == ICON_APP) AppDescribeIcon((AppId)g_icons[index].app, size, scale, out, pixels);
    else AppDescribeFolderIcon(desktop_folder_kind(index), size, scale, out, pixels);
}

bool DesktopDescribeWorkspacePaint(uint32_t scale, NovaWmWorkspacePaint *out)
{
    if (!out || !workspace_snapshot_allowed() || (scale != 1 && scale != 2) ||
        scale != (uint32_t)GdiScale())
        return false;
    bool external = external_shell();
    bool compact = !external && aurora_workspace_visible();
    RamNode *nodes[MAX_DESK_FILES];
    unsigned builtins = (unsigned)N_ICONS;
    unsigned count = builtins + (external ? 0 : desktop_file_nodes(nodes));
    *out = (NovaWmWorkspacePaint){
        .width = GdiScreenW(), .height = GdiScreenH(), .scale = scale,
        .builtin_count = builtins, .grid_count = count,
        .flags = compact ? NOVA_WM_WORKSPACE_AURORA : 0,
    };
    if (external) return true;
    if (compact) {
        workspace_text(out);
        for (unsigned i = 0; i < NOVA_WM_WORKSPACE_CARD_ASSETS; i++)
            AppDescribeIcon(workspace_card_app(i), WorkspaceAssetSide(out, i), (int)scale, &out->cards[i], NULL);
    }
    for (unsigned i = compact ? builtins : 0; i < count; i++) {
        NovaWmWorkspaceGridIcon *g = &out->grid[i];
        if ((int)i == g_icon_sel) g->flags |= NOVA_WM_WORKSPACE_GRID_SELECTED;
        if (i < builtins) {
            g->flags |= NOVA_WM_WORKSPACE_GRID_PRESENT;
            if (g_icons[i].kind == ICON_APP) g->flags |= NOVA_WM_WORKSPACE_GRID_SMALL_APP;
            strncpy(g->label, g_icons[i].label, sizeof(g->label) - 1);
            int size = WorkspaceAssetSide(out, NOVA_WM_WORKSPACE_CARD_ASSETS + i);
            describe_builtin_grid_icon(i, size, (int)scale, &g->icon, NULL);
        } else {
            RamNode *file = resolve_desktop_node(nodes[i - builtins]);
            if (!file) continue;
            g->flags |= NOVA_WM_WORKSPACE_GRID_PRESENT;
            char name[RAMFS_NAME_MAX];
            strncpy(name, file->name, sizeof(name) - 1);
            name[sizeof(name) - 1] = '\0';
            desktop_file_label(name, g->label);
            int size = WorkspaceAssetSide(out, NOVA_WM_WORKSPACE_CARD_ASSETS + i);
            AppDescribeNodeIcon(file, size, (int)scale, &g->icon, NULL);
        }
    }
    return true;
}

bool DesktopCopyWorkspaceIcon(unsigned asset, uint32_t scale, UINT32 *pixels)
{
    if (asset >= NOVA_WM_WORKSPACE_MAX_ASSETS || !pixels || !workspace_snapshot_allowed() ||
        (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    bool compact = aurora_workspace_visible();
    NovaWmIconPaint icon = {0};
    if (asset < NOVA_WM_WORKSPACE_CARD_ASSETS) {
        if (!compact) return false;
        int size = asset < NOVA_WM_WORKSPACE_PINNED ? 20 : 24;
        AppDescribeIcon(workspace_card_app(asset), size, (int)scale, &icon, pixels);
    } else {
        unsigned i = asset - NOVA_WM_WORKSPACE_CARD_ASSETS;
        unsigned builtins = (unsigned)N_ICONS;
        if (i < builtins) {
            if (compact) return false;
            int size = g_icons[i].kind == ICON_APP ? 42 : 48;
            describe_builtin_grid_icon(i, size, (int)scale, &icon, pixels);
        } else {
            RamNode *nodes[MAX_DESK_FILES];
            unsigned n = desktop_file_nodes(nodes);
            if (i - builtins >= n) return false;
            RamNode *file = resolve_desktop_node(nodes[i - builtins]);
            if (!file) return false;
            AppDescribeNodeIcon(file, compact ? 32 : 48, (int)scale, &icon, pixels);
        }
    }
    return icon.kind == NOVA_WM_ICON_ARGB;
}

bool DesktopCommitWorkspacePaint(void)
{
    if (!workspace_snapshot_allowed()) return false;
    bool compact = aurora_workspace_visible();
    unsigned builtins = (unsigned)N_ICONS;
    g_hot_bg_n = 0;
    if (external_shell()) return true;
    if (compact) {
        unsigned count = WORKSPACE_NAV_COUNT;
        WorkspaceHits hits = WorkspaceHitLayout(GdiScreenW(), count);
        register_workspace_hits(&hits, count);
    }
    scan_desktop_files();
    for (unsigned i = compact ? builtins : 0; i < builtins + (unsigned)g_ndfiles; i++) {
        if (i >= builtins && !RamfsResolve(NULL, g_dfile[i - builtins])) continue;
        WorkspaceGridCell cell = WorkspaceGridLayout(compact, GdiScreenH(), builtins, i, false);
        HOT_BG(cell.hit, ACT_ICON, (int)i);
    }
    return true;
}

void DesktopDrawThemePreview(int i, GdiRect r)
{
    if (i < 0 || i >= NOVA_WM_WALLPAPER_THEME_COUNT) return;
    WallpaperDrawTheme((unsigned)i, r, false);
    WallpaperPaintPreviewDock(r);
}

/* -----------------------------------------------------------------------
 * Shell layers (registered with the WM)
 * ----------------------------------------------------------------------- */
/* Safe mode: a black desktop with "Safe Mode" in its four corners, as
 * Windows shows it */
static void draw_safe_mode(void)
{
    static const char text[] = "Safe Mode";
    int w = GdiScreenW(), h = GdiScreenH(), tw = GdiTextW(text), m = 8;
    GdiFillRect(RECT(0, 0, w, h), 0x000000);
    GdiTextT(m, m, text, 0xFFFFFF);
    GdiTextT(w - tw - m, m, text, 0xFFFFFF);
    GdiTextT(m, h - GDI_FONT_H - m - 56, text, 0xFFFFFF);         /* (above the dock) */
    GdiTextT(w - tw - m, h - GDI_FONT_H - m - 56, text, 0xFFFFFF);
}

static void shell_background(void)
{
#ifdef NOVA_WM_SURFACES_ONLY
    if (ordinary_user_desktop()) {
        GdiFillRect(GdiVirtualRect(), 0);
        return;
    }
#endif
    if (RecoverySafeMode()) draw_safe_mode();
    else WallpaperDrawTheme((unsigned)g_theme, RECT(0, 0, GdiScreenW(), GdiScreenH()), true);
    for (int i = 1; i < GdiMonitorCount(); i++)        /* the other monitors: wallpaper only */
        WallpaperDrawTheme((unsigned)g_theme, GdiMonitorRect(i), true);
    if (!external_shell()) draw_desktop_icons();
}

static void shell_overlay(void)
{
    g_hot_ov_n = 0;
    if (external_shell()) return;
    bool files = g_start_open;
    if (files) FsLock();
    draw_start_menu(false);
    if (files) FsUnlock();
    if (!dock_hidden()) draw_dock(DOCK_PAINT_NATIVE);
    draw_menu(false);
    draw_switcher();
}

bool DesktopSceneOverlayComplete(UINT32 flags)
{
    if (external_shell()) return !flags;
    UINT32 start = g_query_len ? NOVA_WM_SCENE_PRESENT_START_SEARCH : NOVA_WM_SCENE_PRESENT_START_HOME;
    return (dock_hidden() || (flags & NOVA_WM_SCENE_PRESENT_DOCK)) &&
           (!g_start_open || (flags & start)) &&
           (!g_menu.open || (flags & NOVA_WM_SCENE_PRESENT_CONTEXT_MENU)) &&
           (!g_switch.on || (flags & NOVA_WM_SCENE_PRESENT_SWITCHER));
}

void DesktopCommitSceneOverlay(void)
{
    g_hot_ov_n = 0;
    if (external_shell()) return;
    bool files = g_start_open;
    if (files) FsLock();
    draw_start_menu(true);
    if (files) FsUnlock();
    if (!dock_hidden()) draw_dock(DOCK_REPLAYED);
    draw_menu(true);
}

static bool context_menu_scene_allowed(void)
{
    return g_ready && !external_shell() && g_menu.open && g_menu.n > 0 && !g_switch.on && !g_start_open &&
           !LogonActive() && !ConsentActive() && !RecoverySafeMode() && GdiMonitorCount() > 0 &&
           !dock_hidden() && GdiScreenW() > 0 && GdiScreenH() >= DOCK_H + 12;
}

bool DesktopDescribeContextMenuPaint(NovaWmContextMenuPaint *out)
{
    if (!context_menu_scene_allowed()) return false;
    describe_context_menu(out);
    return true;
}

static bool overlay_replay_allowed(void)
{
    return g_ready && !external_shell() && !g_menu.open && !LogonActive() && !ConsentActive() &&
           !RecoverySafeMode() && GdiMonitorCount() > 0;
}

static bool ordinary_overlay_replay_allowed(void)
{
    return !g_switch.on && overlay_replay_allowed();
}

static bool switcher_scene_allowed(void)
{
    return overlay_replay_allowed() && g_switch.on && !g_start_open &&
           !dock_hidden() && GdiScreenW() > 0 && GdiScreenH() >= DOCK_H + 12;
}

bool DesktopDescribeSwitcherScenePaint(NovaWmSwitcherScenePaint *out)
{
    if (!switcher_scene_allowed()) return false;
    describe_switcher(&out->paint);
    memset(out->icons, 0, sizeof(out->icons));
    for (unsigned i = 0; i < out->paint.count; i++) {
        uint32_t id = out->paint.cards[i].window_id;
        if (!id) continue;
        const WND *window = WmWindowById((int)id);
        if (window)
            AppDescribeWindowIcon(window, NOVA_WM_SWITCHER_ICON_SIDE, GdiScale(), &out->icons[i], NULL);
    }
    return true;
}

bool DesktopCopySwitcherIcon(unsigned index, int scale, UINT32 *pixels)
{
    if (!pixels || scale != GdiScale() || !switcher_scene_allowed() || index >= (unsigned)g_switch.n)
        return false;
    const WND *window = WmWindowById(g_switch.ids[index]);
    if (!window) return false;
    NovaWmIconPaint icon;
    AppDescribeWindowIcon(window, NOVA_WM_SWITCHER_ICON_SIDE, scale, &icon, pixels);
    return icon.kind == NOVA_WM_ICON_ARGB;
}

static bool start_snapshot_allowed(GdiRect panel, bool search)
{
    return ordinary_overlay_replay_allowed() && g_start_open && (g_query_len != 0) == search &&
           panel.w > 116 && panel.h > 154;
}

static void describe_result_icon(int i, int scale, NovaWmIconPaint *out, UINT32 *pixels)
{
    int size = NOVA_WM_START_RESULT_ICON_SIDE;
    switch (g_res[i].kind) {
    case R_APP:
        AppDescribeIcon((AppId)g_res[i].arg, size, scale, out, pixels);
        break;
    case R_PROG: {
        int index = g_res[i].arg;
        RamNode *node = prog_icon_node(index);
        if (node) AppDescribeNodeIcon(node, size, scale, out, pixels);
        else AppDescribeProgramIcon(prog_icon_name(index), size, scale, out, pixels);
        break;
    }
    case R_SETTING:
        AppDescribeIcon(APP_SETTINGS, size, scale, out, pixels);
        break;
    case R_FOLDER:
        AppDescribeFolderIcon(FOLDER_PLAIN, size, scale, out, pixels);
        break;
    case R_FILE:
        AppDescribeNodeIcon(RamfsResolve(NULL, g_res[i].sub), size, scale, out, pixels);
        break;
    }
}

bool DesktopDescribeStartSearchPaint(NovaWmStartSearchPaint *out)
{
    GdiRect panel = start_panel(GdiScreenW());
    if (!start_snapshot_allowed(panel, true)) return false;

    *out = (NovaWmStartSearchPaint){
        .x = panel.x, .y = panel.y, .width = panel.w, .height = panel.h,
        .count = (uint32_t)g_nres,
        .accent = ACCENT,
        .flags = DesktopAurora() ? NOVA_WM_START_AURORA : 0,
    };
    strncpy(out->query, g_query, sizeof(out->query) - 1);
    describe_start_footer(&out->footer);
    if (start_account_picture()) out->footer.flags |= NOVA_WM_START_ACCOUNT_PICTURE;

    StartSearchLayout layout = StartSearchLayoutFor(panel);
    int scale = GdiScale();
    FsLock();
    for (int i = 0; i < g_nres; i++) {
        NovaWmStartResultPaint *result = &out->results[i];
        if (i == g_sel) result->flags |= NOVA_WM_START_RESULT_SELECTED;
        if (hovered(ACT_RESULT, i)) result->flags |= NOVA_WM_START_RESULT_HOVERED;
        describe_result_icon(i, scale, &result->icon, NULL);
        describe_result_labels(i, layout.body.w, result->title, result->subtitle);
    }
    FsUnlock();
    return true;
}

bool DesktopCopyStartResultIcon(unsigned index, int scale, UINT32 *pixels)
{
    if (!pixels || scale != GdiScale() || index >= (unsigned)g_nres ||
        !start_snapshot_allowed(start_panel(GdiScreenW()), true))
        return false;

    NovaWmIconPaint icon = {0};
    FsLock();
    describe_result_icon((int)index, scale, &icon, pixels);
    FsUnlock();
    return icon.kind == NOVA_WM_ICON_ARGB;
}

bool DesktopDescribeStartHomePaint(NovaWmStartHomePaint *paint)
{
    GdiRect panel = start_panel(GdiScreenW());
    if (!start_snapshot_allowed(panel, false)) return false;
    memset(paint, 0, sizeof(*paint));
    paint->x = panel.x;
    paint->y = panel.y;
    paint->width = panel.w;
    paint->height = panel.h;
    paint->accent = ACCENT;
    if (DesktopAurora()) paint->flags = NOVA_WM_START_AURORA;
    describe_start_footer(&paint->footer);
    if (start_account_picture()) paint->footer.flags |= NOVA_WM_START_ACCOUNT_PICTURE;
    HomeTraversal home = {.paint = paint};
    FsLock();
    draw_home(StartSearchLayoutFor(panel).body, &home);
    FsUnlock();
    return true;
}

bool DesktopCopyStartHomeIcon(unsigned index, int scale, UINT32 *pixels)
{
    GdiRect panel = start_panel(GdiScreenW());
    if (!pixels || scale != GdiScale() || index >= NOVA_WM_START_HOME_MAX_ITEMS ||
        !start_snapshot_allowed(panel, false))
        return false;
    HomeTraversal home = {.pixels = pixels, .wanted = index};
    FsLock();
    draw_home(StartSearchLayoutFor(panel).body, &home);
    FsUnlock();
    return home.copied;
}

typedef enum { DOCK_SCENE_ORDINARY, DOCK_SCENE_AFTER_START, DOCK_SCENE_BEFORE_SWITCHER,
               DOCK_SCENE_BEFORE_CONTEXT_MENU } DockSceneOrder;

static bool dock_snapshot_allowed(int sw, int sh, DockSceneOrder order)
{
    if (order == DOCK_SCENE_BEFORE_SWITCHER) return switcher_scene_allowed();
    if (order == DOCK_SCENE_BEFORE_CONTEXT_MENU) return context_menu_scene_allowed();
    if (!ordinary_overlay_replay_allowed() || sw <= 0 || sh < DOCK_H + 12 || dock_hidden())
        return false;
    return order == DOCK_SCENE_AFTER_START ? start_snapshot_allowed(start_panel(sw), g_query_len != 0) : !g_start_open;
}

static DockRunning describe_dock_asset(const DockItem *item, const WND *active, int scale,
                                       NovaWmIconPaint *icon, UINT32 *pixels)
{
    const WND *window = NULL;
    switch (item->kind) {
    case DK_APP:
        AppDescribeIcon((AppId)item->arg, NOVA_WM_DOCK_ICON_SIDE, scale, icon, pixels);
        window = WmFindApp(item->arg);
        break;
    case DK_TASK:
        window = WmWindowById(item->arg);
        if (window)
            AppDescribeWindowIcon(window, NOVA_WM_DOCK_ICON_SIDE, scale, icon, pixels);
        break;
    case DK_START:
    case DK_SEARCH:
        break;
    }
    return (DockRunning){ .running = window != NULL, .focused = window && window == active };
}

static bool describe_dock_paint(NovaWmDockPaint *out, DockSceneOrder order)
{
    int sw = GdiScreenW(), sh = GdiScreenH();
    if (!dock_snapshot_allowed(sw, sh, order)) return false;

    DesktopDockLayout layout;
    build_dock_layout(&layout, sw, sh);
    *out = (NovaWmDockPaint){
        .panel = tray_snapshot_rect(layout.panel),
        .count = (uint32_t)layout.count,
        .accent = ACCENT,
    };
    describe_tray(layout.tray, sw, &out->tray);
    const DockItem *tip = dock_tooltip(&layout);
    if (tip) {
        out->flags |= NOVA_WM_DOCK_TOOLTIP;
        out->tooltip_center = tip->r.x + tip->r.w / 2;
        fit_text(tip->tip, 300, out->tooltip, sizeof(out->tooltip), false);
    }

    const WND *active = WmActiveWindow();
    int scale = GdiScale();
    bool aurora = (out->tray.flags & NOVA_WM_TRAY_AURORA) != 0;
    for (int i = 0; i < layout.count; i++) {
        DockItemVisual visual = dock_item_visual(&layout, i, aurora);
        NovaWmDockItemPaint *item = &out->items[i];
        item->rect = tray_snapshot_rect(visual.rect);
        item->kind = (uint32_t)visual.kind;
        DockRunning state = describe_dock_asset(&layout.items[i], active, scale, &item->icon, NULL);
        item->flags = (visual.lifted          ? NOVA_WM_DOCK_LIFTED    : 0) |
                      (visual.lit             ? NOVA_WM_DOCK_LIT       : 0) |
                      (visual.separator_after ? NOVA_WM_DOCK_SEPARATOR : 0) |
                      (state.running          ? NOVA_WM_DOCK_RUNNING   : 0) |
                      (state.focused          ? NOVA_WM_DOCK_FOCUSED   : 0);
    }
    return true;
}

bool DesktopDescribeDockPaint(NovaWmDockPaint *out)
{
    return describe_dock_paint(out, DOCK_SCENE_ORDINARY);
}

bool DesktopDescribeDockPaintAfterStart(NovaWmDockPaint *out)
{
    return describe_dock_paint(out, DOCK_SCENE_AFTER_START);
}

bool DesktopDescribeDockPaintBeforeSwitcher(NovaWmDockPaint *out)
{
    return describe_dock_paint(out, DOCK_SCENE_BEFORE_SWITCHER);
}

bool DesktopDescribeDockPaintBeforeContextMenu(NovaWmDockPaint *out)
{
    return describe_dock_paint(out, DOCK_SCENE_BEFORE_CONTEXT_MENU);
}

static bool copy_dock_icon(unsigned index, int scale, UINT32 *pixels, DockSceneOrder order)
{
    int sw = GdiScreenW(), sh = GdiScreenH();
    if (!pixels || scale != GdiScale() || !dock_snapshot_allowed(sw, sh, order)) return false;

    DesktopDockLayout layout;
    build_dock_layout(&layout, sw, sh);
    if (index >= (unsigned)layout.count) return false;

    NovaWmIconPaint icon = {0};
    describe_dock_asset(&layout.items[index], NULL, scale, &icon, pixels);
    return icon.kind == NOVA_WM_ICON_ARGB;
}

bool DesktopCopyDockIcon(unsigned index, int scale, UINT32 *pixels)
{
    return copy_dock_icon(index, scale, pixels, DOCK_SCENE_ORDINARY);
}

bool DesktopCopyDockIconAfterStart(unsigned index, int scale, UINT32 *pixels)
{
    return copy_dock_icon(index, scale, pixels, DOCK_SCENE_AFTER_START);
}

bool DesktopCopyDockIconBeforeSwitcher(unsigned index, int scale, UINT32 *pixels)
{
    return copy_dock_icon(index, scale, pixels, DOCK_SCENE_BEFORE_SWITCHER);
}

bool DesktopCopyDockIconBeforeContextMenu(unsigned index, int scale, UINT32 *pixels)
{
    return copy_dock_icon(index, scale, pixels, DOCK_SCENE_BEFORE_CONTEXT_MENU);
}

static void shell_secure_overlay(void)
{
    LogonDraw();                                        /* (the sign-in or lock screen: over everything) */
    ConsentDraw();                                      /* (UAC's prompt: over everything too) */
}

/* -----------------------------------------------------------------------
 * Public API
 * ----------------------------------------------------------------------- */
void DesktopInitialize(void)
{
    if (GdiScreenW() <= 0 || GdiScreenH() <= 0) {
        g_ready = false;
        kprintf("[SHELL] No framebuffer; desktop shell disabled\n");
        return;
    }
    g_ready = true;
    g_start_open = false;
    dock_layout();
    WmSetWorkArea(RECT(0, 0, GdiScreenW(), external_shell() ? GdiScreenH() : g_dock.panel.y - 8));
    WmSetDesktop(shell_background, shell_overlay, shell_secure_overlay);
    AppInit();
    load_theme();
    WallpaperInit();
    IconSetInit();
    aurora_load_user();
    kprintf("[SHELL] Desktop shell ready (%dx%d)\n", GdiScreenW(), GdiScreenH());
}

bool DesktopAvailable(void) { return g_ready; }

static UINT8 g_secure_keys[32];                 /* keys pressed while UAC's prompt showed, by scancode (+128: E0) */
static UINT8 g_secure_stale[32];                /* of those, the ones held when the prompt now showing opened */
static UINT8 g_transition_keys[32];             /* keys held during a pending protected transition */
static UINT32 g_secure_seen;                    /* (the prompt showing at the last key: ConsentSerial) */

bool DesktopOverlayCovers(GdiRect r)
{
    if (g_start_open || g_menu.open || g_switch.on || LogonActive() || ConsentActive()) return true;
    if (dock_hidden()) return false;
    int top = g_dock.panel.y - 64;                    /* (the dock, its tooltips and the tray's: the primary's) */
    return r.y + r.h > top && r.x < GdiScreenW() && r.x + r.w > 0;
}

/* Where Windows keeps each display's settings: ...\Video\{GUID}\0000 for the
 * first, 0001 for the second, ... (DefaultSettings.* and, for the others,
 * Attach.RelativeX/Y: the position next to the primary) */
#define VIDEO_KEY "Machine\\SYSTEM\\CurrentControlSet\\Control\\Video\\{NovaOS-Display}\\000"

static void video_key(int head, char *out, int n)
{
    ksnprintf(out, n, "%s%d", VIDEO_KEY, head);
}

void DesktopSaveHeadMode(int head, int w, int h)
{
    char key[96];
    video_key(head, key, sizeof(key));
    DisplayHeadSetDefaultMode(head, w, h);
    um_registry_set_dword(key, "DefaultSettings.XResolution", (UINT32)w);
    um_registry_set_dword(key, "DefaultSettings.YResolution", (UINT32)h);
    um_registry_set_dword(key, "DefaultSettings.BitsPerPel", 32);
}

void DesktopSaveDisplayMode(int w, int h) { DesktopSaveHeadMode(0, w, h); }

void DesktopRestoreDisplayMode(void)
{
    for (int head = 0; head < DisplayHeadCount(); head++) {
        char key[96];
        UINT32 w, h, x, y;
        video_key(head, key, sizeof(key));
        UINT32 dpi;
        if (um_registry_get_dword(key, "LogPixels", &dpi) && dpi != 96) {
            GdiSetMonitorDpi(head, (int)dpi);
            kprintf("[DISPLAY] Display %d: %u DPI for DPI-aware programs\n", head + 1, dpi);
        }
        if (head > 0 && um_registry_get_dword(key, "Attach.RelativeX", &x) &&
            um_registry_get_dword(key, "Attach.RelativeY", &y)) {
            GdiSetMonitorOrigin(head, (int)x, (int)y);
            kprintf("[DISPLAY] Display %d goes at (%d, %d)\n", head + 1, (int)x, (int)y);
        }
        if (!um_registry_get_dword(key, "DefaultSettings.XResolution", &w) ||
            !um_registry_get_dword(key, "DefaultSettings.YResolution", &h))
            continue;
        DisplayMode cur = DisplayHeadMode(head);
        if (cur.w == (int)w && cur.h == (int)h) { DisplayHeadSetDefaultMode(head, cur.w, cur.h); continue; }
        if (!DisplayHeadModeSupported(head, (int)w, (int)h)) {
            kprintf("[DISPLAY] The saved mode %ux%u is not available on display %d\n", w, h, head + 1);
            continue;
        }
        if (DisplayHeadSetMode(head, (int)w, (int)h)) {
            DisplayHeadSetDefaultMode(head, (int)w, (int)h);
            if (head == 0) kprintf("[DISPLAY] Restored the saved mode %ux%u\n", w, h);
            else kprintf("[DISPLAY] Restored the saved mode %ux%u on display %d\n", w, h, head + 1);
        }
    }
}

/* After a mode or layout change (under the desktop lock): the GDI reads
 * the screens again and the shell and the windows are laid out anew.
 * @ow, @oh, @os: the primary's logical size and the scale before. */
static void relayout(int ow, int oh, int os)
{
    WmGeometryFence(NULL);
    GdiDisplayChanged();
    g_start_open = false;
    dock_layout();
    WmSetWorkArea(RECT(0, 0, GdiScreenW(), external_shell() ? GdiScreenH() : g_dock.panel.y - 8));
    WmDisplayChanged(ow, oh, os);
    WmInvalidateBackground();
}

bool DesktopSetHeadMode(int head, int w, int h)
{
    if (!g_ready) return false;
    DesktopLock();
    DisplayMode cur = DisplayHeadMode(head);
    if (cur.w == w && cur.h == h) { DesktopUnlock(); return true; }
    if (UmScanoutArmed() &&
        (!DisplayHeadModeSupported(head, w, h) || !UmScanoutQuiesce(UM_SCANOUT_TRANSITION_TRY))) {
        DesktopUnlock();
        return false;
    }
    int ow = GdiScreenW(), oh = GdiScreenH(), os = GdiScale();
    UmWmDisplayReset();
    WmCursorHide();
    bool ok = DisplayHeadSetMode(head, w, h);
    relayout(ow, oh, os);                     /* on failure the old mode is back */
    DesktopUnlock();
    if (ok) {
        DisplayMode m = DisplayCurrentMode();
        UmGuiDisplayChanged(m.w, m.h);        /* WM_DISPLAYCHANGE to programs */
    }
    kprintf("[SHELL] Display %d mode %dx%d %s (desktop %dx%d)\n", head + 1, w, h, ok ? "set" : "refused",
            GdiScreenW(), GdiScreenH());
    return ok;
}

bool DesktopSetDisplayMode(int w, int h) { return DesktopSetHeadMode(0, w, h); }

/* Desktop loop (under the desktop lock): monitors plugged in or unplugged
 * (a virtio GPU's outputs).  The desktop is laid out again: a new monitor
 * goes to the right of the others, the windows on one that went move to
 * the nearest one left (WmDisplayChanged keeps every window on a
 * monitor), and programs get WM_DISPLAYCHANGE. */
static void monitors_poll(void)
{
    UINT32 gone;
    int ow = GdiScreenW(), oh = GdiScreenH(), os = GdiScale(), before = GdiMonitorCount();
    if (!DisplayPoll(&gone)) return;
    UmWmDisplayReset();
    GdiCursorForget();                        /* (the screen it was on may be gone) */
    for (int i = GDI_MAX_MONITORS - 1; i > 0; i--)
        if (gone & (1u << i)) GdiForgetMonitor(i);
    WmCursorHide();
    relayout(ow, oh, os);
    DisplayMode m = DisplayCurrentMode();
    UmGuiDisplayChanged(m.w, m.h);            /* WM_DISPLAYCHANGE to programs */
    kprintf("[SHELL] Monitors: %d (were %d)\n", GdiMonitorCount(), before);
}

bool DesktopSetMonitorOrigin(int i, int x, int y, bool save)
{
    if (!g_ready || i <= 0 || i >= GdiMonitorCount()) return false;
    DesktopLock();
    int ow = GdiScreenW(), oh = GdiScreenH(), os = GdiScale();
    UmWmDisplayReset();
    WmCursorHide();
    GdiSetMonitorOrigin(i, x, y);
    relayout(ow, oh, os);
    GdiRect r = GdiMonitorRect(i);
    DesktopUnlock();
    if (save) {
        char key[96];
        video_key(i, key, sizeof(key));
        um_registry_set_dword(key, "Attach.RelativeX", (UINT32)r.x);
        um_registry_set_dword(key, "Attach.RelativeY", (UINT32)r.y);
        um_registry_set_dword(key, "Attach.ToDesktop", 1);
    }
    DisplayMode m = DisplayCurrentMode();
    UmGuiDisplayChanged(m.w, m.h);
    kprintf("[SHELL] Display %d at (%d, %d)%s\n", i + 1, r.x, r.y, r.x == x && r.y == y ? "" : " (moved to touch the others)");
    return r.x == x && r.y == y;
}

void DesktopSetMonitorDpi(int head, int dpi, bool save)
{
    DesktopLock();
    int before = GdiMonitorDpi(head);
    GdiSetMonitorDpi(head, dpi);
    int now = GdiMonitorDpi(head);
    if (now != before) UmWmDisplayReset();
    DesktopUnlock();
    if (save) {
        char key[96];
        video_key(head, key, sizeof(key));
        um_registry_set_dword(key, "LogPixels", (UINT32)(dpi >= 144 ? 192 : 96));
    }
    UmGuiDpiChanged();
    kprintf("[SHELL] Display %d: %d DPI for DPI-aware programs (asked for %d)\n", head + 1, now, dpi);
}

void DesktopToggleStart(void)
{
    if (!external_shell()) start_open(!g_start_open);
}

static void update_clock(void);

/* The time zone changed: the dock clock shows the new local time now */
void DesktopClockChanged(void)
{
    update_clock();
    WmInvalidateBackground();
}

/* Refresh the dock clock strings: local time (ke/timezone.c). */
static void update_clock(void)
{
    RtcTime t;
    TzLocalNow(&t);
    static const char *const months[12] = {
        "January", "February", "March", "April", "May", "June", "July",
        "August", "September", "October", "November", "December",
    };
    static const char *const days[7] = {
        "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday",
    };
    int h24 = t.hour;
    const char *ap = (h24 < 12) ? "AM" : "PM";
    int h12 = h24 % 12; if (h12 == 0) h12 = 12;
    ksnprintf(g_clock_time, sizeof(g_clock_time), "%d:%02u %s", h12, t.minute, ap);
    ksnprintf(g_clock_date, sizeof(g_clock_date), "%02u/%02u/%04u", t.month, t.day, t.year);
    /* day of the week (Sakamoto) */
    static const int off[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    int y = t.year - (t.month < 3);
    int m = t.month >= 1 && t.month <= 12 ? t.month : 1;
    int dow = (y + y / 4 - y / 100 + y / 400 + off[m - 1] + t.day) % 7;
    static const char *const short_months[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
    };
    static const char *const short_days[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    ksnprintf(g_clock_short, sizeof(g_clock_short), "%s, %s %u, %u", short_days[dow],
              short_months[m - 1], t.day, t.year);
    ksnprintf(g_clock_long, sizeof(g_clock_long), "%s, %s %u, %u", days[dow], months[m - 1],
              t.day, t.year);
}

/* ---- menus for right-clicks ---- */
static void menu_for_icon(int i, int x, int y)
{
    menu_begin(x, y);
    menu_add("Open", MA_OPEN_ICON, i, NULL, false);
    if (i < N_ICONS && g_icons[i].path) menu_add("Open in Terminal", MA_TERMINAL_AT, 0, g_icons[i].path, false);
}

static void menu_for_desktop(int x, int y)
{
    menu_begin(x, y);
    menu_add("Open Terminal", MA_TERMINAL_AT, 0, "\\Documents", false);
    menu_add("Open File Explorer", MA_EXPLORER_AT, 0, "\\", false);
    menu_add("Show desktop", MA_SHOW_DESKTOP, 0, NULL, true);
    menu_add("Next wallpaper", MA_THEME_NEXT, 0, NULL, true);
    menu_add("Personalize", MA_SETTINGS_PAGE, SETTINGS_PERSONALIZE, NULL, false);
    menu_add("Display settings", MA_SETTINGS_PAGE, SETTINGS_DISPLAY, NULL, false);
}

static void menu_for_window(WND *w, int x, int y)
{
    menu_begin(x, y);
    bool tiled = w->maximized || w->snapped;
    bool can_tile = (w->style & WS_MINMAXBTN) && !w->fixed_size;
    if (can_tile) {
        if (tiled) menu_add("Restore", MA_WIN_RESTORE, w->id, NULL, false);
        if (!w->maximized) menu_add("Maximize", MA_WIN_MAX, w->id, NULL, false);
        menu_add("Snap left", MA_WIN_SNAP_L, w->id, NULL, false);
        menu_add("Snap right", MA_WIN_SNAP_R, w->id, NULL, false);
    }
    if (w->style & WS_MINMAXBTN) menu_add("Minimize", MA_WIN_MIN, w->id, NULL, false);
    menu_add("Close", MA_WIN_CLOSE, w->id, NULL, can_tile || (w->style & WS_MINMAXBTN));
}

static void menu_for_dock(const Hot *h, int x, int y)
{
    if (h->kind == ACT_APP) {
        const AppInfo *a = AppGetInfo((AppId)h->arg);
        WND *w = WmFindApp(h->arg);
        menu_begin(x, y);
        char label[48];
        ksnprintf(label, sizeof(label), w && a->multi ? "New %s window" : "Open %s", a->name);
        menu_add(label, MA_APP, h->arg, NULL, false);
        if (w) menu_add("Close window", MA_CLOSE_APP, h->arg, NULL, true);
    } else if (h->kind == ACT_TASK) {
        WND *w = WmWindowById(h->arg);
        if (w) menu_for_window(w, x, y);
    } else if (h->kind == ACT_START) {
        menu_begin(x, y);
        menu_add("Terminal", MA_APP, APP_TERMINAL, NULL, false);
        menu_add("File Explorer", MA_APP, APP_EXPLORER, NULL, false);
        menu_add("Settings", MA_APP, APP_SETTINGS, NULL, false);
        menu_add("Task Manager", MA_APP, APP_TASKMGR, NULL, false);
        menu_add("Show desktop", MA_SHOW_DESKTOP, 0, NULL, true);
        if (SleepSupported()) menu_add("Sleep", MA_SLEEP, 0, NULL, true);
        menu_add("Restart", MA_RESTART, 0, NULL, !SleepSupported());
        menu_add("Shut down", MA_SHUTDOWN, 0, NULL, false);
    }
}

/* ---- pointer ---- */
static void close_popups(void)
{
    g_menu.open = false;
    WmInvalidate();
}

static void run_action(const Hot *h)
{
    switch (h->kind) {
    case ACT_APP:
        start_open(false);
        AppLaunch((AppId)h->arg);
        break;
    case ACT_PROG:   start_open(false); launch_program(h->arg); break;
    case ACT_RESULT: start_open(false); open_result(h->arg); break;
    case ACT_RECENT: {
        RamNode *files[6];
        int n = AppRecentFiles(files, 6);
        start_open(false);
        if (h->arg < n) {
            if (files[h->arg]->dir) AppOpenFolder(files[h->arg]);
            else AppOpenFile(files[h->arg]);
        }
        break; }
    case ACT_POWER: {
        GdiRect r = h->r;
        menu_begin(r.x, r.y - 4);
        if (SleepSupported()) menu_add("Sleep", MA_SLEEP, 0, NULL, false);
        menu_add("Restart", MA_RESTART, 0, NULL, false);
        menu_add("Shut down", MA_SHUTDOWN, 0, NULL, false);
        /* open upwards from the button */
        g_menu.y = r.y - (8 + g_menu.n * SHELL_MENU_ROW) - 6;
        break; }
    case ACT_USER: {                        /* Windows 11's account menu: settings, lock, sign out, the other accounts */
        GdiRect r = h->r;
        menu_begin(r.x, r.y - 4);
        menu_add("Change account settings", MA_SETTINGS_PAGE, SETTINGS_ACCOUNTS, NULL, false);
        menu_add("Lock", MA_LOCK, 0, NULL, false);
        menu_add("Sign out", MA_SIGN_OUT, 0, NULL, false);
        static UmAccount all[16];
        int n = um_accounts_list(all, 16), seps = 0;
        UINT32 me = um_session_rid();
        for (int i = 0; i < n && g_menu.n < MENU_MAX; i++) {
            if (all[i].rid == me || (all[i].flags & UM_ACCT_DISABLED)) continue;
            char label[40];
            ksnprintf(label, sizeof(label), "%s%s", all[i].full[0] ? all[i].full : all[i].name,
                      um_session_signed_in(all[i].rid) ? " (signed in)" : "");
            menu_add(label, MA_SWITCH_USER, (int)all[i].rid, NULL, !seps++);
        }
        g_menu.y = r.y - (8 + g_menu.n * SHELL_MENU_ROW + (seps ? 9 : 0)) - 6;
        break; }
    default: break;
    }
}

/* Handle a left press (or double-click) at (x, y), in stacking order:
 * menus, Start, dock, windows, then the desktop itself. */
static void desktop_press(int x, int y, bool dbl, bool delegate_press)
{
    if (external_shell()) {
        WmMouseButton(x, y, dbl ? WM_MOUSE_DBLCLK : WM_MOUSE_DOWN, delegate_press);
        return;
    }
    if (WmGetCapture()) {                  /* a program is tracking the mouse (its menu is open) */
        WmMouseButton(x, y, dbl ? WM_MOUSE_DBLCLK : WM_MOUSE_DOWN, false);
        return;
    }
    const Hot *h = hot_find(g_hot_ov, g_hot_ov_n, x, y);

    if (g_menu.open) {
        g_menu.open = false;
        if (h && h->kind == ACT_MENU) run_menu_item(&g_menu.it[h->arg]);
        WmInvalidate();
        return;
    }
    if (g_start_open && pt_in(L_start, x, y)) {
        if (h && h->kind != ACT_SWALLOW) run_action(h);
        WmInvalidate();
        return;
    }
    if ((pt_in(g_dock.panel, x, y) || pt_in(g_dock.tray.panel, x, y)) && !dock_hidden()) {
        if (h) {
            switch (h->kind) {
            case ACT_START:  start_open(!(g_start_open && !g_query_len)); break;
            case ACT_SEARCH: start_open(true); break;
            case ACT_APP:    start_open(false); AppActivate((AppId)h->arg); break;
            case ACT_TASK:   start_open(false); dock_task_click(h->arg); break;
            case ACT_CLOCK:  start_open(false); AppActivate(APP_CALENDAR); break;
            case ACT_NET:    if (!NetworkPromptOpen()) { start_open(false); SettingsOpenPage(SETTINGS_NETWORK); } break;
            default: break;
            }
        }
        WmInvalidate();
        return;
    }
    if (g_start_open) {                    /* click-away closes the menu */
        start_open(false);
        return;
    }
    if (WmMouseButton(x, y, dbl ? WM_MOUSE_DBLCLK : WM_MOUSE_DOWN, delegate_press))
        return;

    const Hot *ic = hot_find(g_hot_bg, g_hot_bg_n, x, y);
    if (ic && ic->kind != ACT_ICON) {
        if (ic->kind == ACT_WORKSPACE) run_aurora_action(ic->arg);
        else if (ic->kind == ACT_SEARCH) start_open(true);
        else if (ic->kind == ACT_CLOCK) AppActivate(APP_CALENDAR);
        else if (ic->kind == ACT_APP) AppActivate((AppId)ic->arg);
        WmInvalidate();
        return;
    }
    int sel = ic ? ic->arg : -1;
    if (sel != g_icon_sel) {
        g_icon_sel = sel;
        WmInvalidateBackground();
    }
    if (ic && (dbl || (aurora_workspace_visible() && ic->arg < N_ICONS))) open_icon(ic->arg);
}

static void desktop_right_press(int x, int y)
{
    if (external_shell()) return;
    const Hot *h = hot_find(g_hot_ov, g_hot_ov_n, x, y);
    g_menu.open = false;
    if (g_start_open && pt_in(L_start, x, y)) { WmInvalidate(); return; }
    if (g_start_open) start_open(false);
    if ((pt_in(g_dock.panel, x, y) || pt_in(g_dock.tray.panel, x, y)) && !dock_hidden()) {
        if (h) menu_for_dock(h, x, g_dock.panel.y - 6);
        if (g_menu.open) g_menu.y = g_dock.panel.y - 6 - (8 + g_menu.n * SHELL_MENU_ROW + 20);
        WmInvalidate();
        return;
    }
    bool caption;
    WND *w = WmWindowAt(x, y, &caption);
    if (w) {
        WmSetActive(w);
        if (caption) menu_for_window(w, x, y);
        WmInvalidate();
        return;
    }
    const Hot *ic = hot_find(g_hot_bg, g_hot_bg_n, x, y);
    if (ic && ic->kind == ACT_ICON) {
        if (g_icon_sel != ic->arg) { g_icon_sel = ic->arg; WmInvalidateBackground(); }
        menu_for_icon(ic->arg, x, y);
    } else {
        menu_for_desktop(x, y);
    }
    WmInvalidate();
}

static void desktop_hover(int x, int y)
{
    int hover = -1;
    if (dock_hidden()) x = y = -1;      /* (nothing of the dock to light up) */
    if (!WmMouseCaptured() && pt_in(g_dock.panel, x, y)) {
        for (int i = 0; i < g_dock.count; i++) {
            GdiRect r = g_dock.items[i].r;
            if (pt_in(dock_item_hit(g_dock.panel, r), x, y)) hover = i;
        }
    }
    if (!WmMouseCaptured() && pt_in(g_dock.tray.clock, x, y)) hover = -2;
    if (!WmMouseCaptured() && pt_in(g_dock.tray.network, x, y)) hover = -3;
    const Hot *h = WmMouseCaptured() ? NULL : hot_find(g_hot_ov, g_hot_ov_n, x, y);
    ActKind hk = h ? h->kind : ACT_NONE;
    int ha = h ? h->arg : 0;
    if (hover != g_dock_hover || hk != g_hover_kind || ha != g_hover_arg) {
        g_dock_hover = hover;
        g_hover_kind = hk;
        g_hover_arg = ha;
        WmInvalidate();
    }
}

/* ---- keyboard ---- */
static bool g_win_down, g_win_used;

static void start_key(const KeyEvent *k)
{
    if (k->scancode == KEY_ESC && !k->extended) {
        if (g_query_len) { g_query_len = 0; g_query[0] = '\0'; run_search(); }
        else start_open(false);
    } else if (k->extended && (k->scancode == KEY_UP || k->scancode == KEY_DOWN)) {
        if (g_nres) g_sel = (g_sel + (k->scancode == KEY_DOWN ? 1 : g_nres - 1)) % g_nres;
    } else if (k->ch == '\n') {
        if (g_query_len && g_nres) { int s = g_sel; start_open(false); open_result(s); }
    } else if (k->ch == '\b') {
        if (g_query_len) { g_query[--g_query_len] = '\0'; run_search(); }
    } else if (k->ch >= ' ' && k->ch <= '~' && !k->ctrl && !k->alt) {
        if (g_query_len < (int)sizeof(g_query) - 1) {
            g_query[g_query_len++] = k->ch;
            g_query[g_query_len] = '\0';
            run_search();
        }
    }
    WmInvalidate();
}

/* ---- Touch screens ----
 *
 * The drivers post each contact that changed (INPUT_TOUCH, in slots) and
 * then the frame's end.  A contact belongs to the window it touched down
 * on: in a program's client area (WND.on_touch) the program gets it
 * (WM_POINTER* or WM_TOUCH, user32 decides); anywhere else the primary
 * contact (the first one down) works the mouse, its left button held
 * while it touches, so the dock, menus and the built-in apps work by
 * touch. */
static struct { bool changed, down; INT32 rx, ry; } g_tnew[TOUCH_MAX];
typedef struct { bool down, primary, prog; int win; int x, y; INT32 rx, ry; } TouchContact;
static TouchContact g_tc[TOUCH_MAX];

static void touch_frame(void)
{
    WmTouch out[TOUCH_MAX];
    int wins[TOUCH_MAX], n = 0;
    bool any_down = false;
    for (int s = 0; s < TOUCH_MAX; s++) if (g_tc[s].down) any_down = true;
    int sw = GdiScreenW(), sh = GdiScreenH();
    for (int s = 0; s < TOUCH_MAX; s++) {
        if (!g_tnew[s].changed) continue;
        g_tnew[s].changed = false;
        TouchContact *c = &g_tc[s];
        bool down = g_tnew[s].down;
        UINT8 flags;
        if (down) {
            c->rx = g_tnew[s].rx; c->ry = g_tnew[s].ry;
            c->x = (int)((INT64)c->rx * (sw - 1) / 65535);
            c->y = (int)((INT64)c->ry * (sh - 1) / 65535);
        }
        if (down && !c->down) {
            bool caption;
            WND *w = WmWindowAt(c->x, c->y, &caption);
            c->primary = !any_down;
            any_down = true;
            c->prog = w && !caption && w->on_touch && !w->disabled;
            c->win = c->prog ? w->id : 0;
            if (c->prog && !w->no_activate && (!w->active || !w->visible)) WmSetActive(w);
            flags = WM_TOUCH_DOWN;
        } else if (down) {
            flags = WM_TOUCH_MOVE;
        } else if (c->down) {
            flags = WM_TOUCH_UP;
        } else {
            continue;
        }
        c->down = down;
        if (c->primary) flags |= WM_TOUCH_PRIMARY;
        if (c->prog) {
            out[n].id = (UINT8)s; out[n].flags = flags; out[n].x = c->x; out[n].y = c->y;
            wins[n++] = c->win;
        } else if (c->primary) {                 /* the mouse, where it is */
            InputEvent m;
            memset(&m, 0, sizeof(m));
            m.type = INPUT_MOUSE;
            m.absolute = 1;
            m.dx = c->rx; m.dy = c->ry;
            m.buttons = down ? MOUSE_LEFT : 0;
            InputPost(&m);
        }
    }
    /* Each window gets its own contacts, in one call */
    for (int i = 0; i < n; i++) {
        if (!wins[i]) continue;
        WmTouch mine[TOUCH_MAX];
        int k = 0, win = wins[i];
        for (int j = i; j < n; j++) if (wins[j] == win) { mine[k++] = out[j]; wins[j] = 0; }
        WND *w = WmWindowById(win);
        if (w && w->on_touch) w->on_touch(w, mine, k);
    }
}

static void touch_event(const InputEvent *ev)
{
    if (ev->contact == TOUCH_FRAME) { touch_frame(); return; }
    if (ev->contact >= TOUCH_MAX) return;
    g_tnew[ev->contact].changed = true;
    g_tnew[ev->contact].down = ev->pressed != 0;
    if (ev->pressed) { g_tnew[ev->contact].rx = ev->dx; g_tnew[ev->contact].ry = ev->dy; }
}

/* Volume and power keys (USB consumer and system control, or PS/2 E0
 * codes) act system-wide, as Windows' shell makes them; the volume keys
 * still reach the focused program too (VK_VOLUME_*, WM_APPCOMMAND) */
static void system_key(const KeyEvent *k)
{
    if (!k->pressed || !k->extended) return;
    UINT32 l, r;
    bool mute;
    switch (k->scancode) {
    case KEY_VOL_UP: case KEY_VOL_DOWN: {
        AudioGetMaster(0, 0, &l, &r, &mute);
        INT32 v = (INT32)(l > r ? l : r) + (k->scancode == KEY_VOL_UP ? 1311 : -1311);   /* 2% a press */
        if (v < 0) v = 0;
        if (v > 65536) v = 65536;
        AudioSetMaster(0, 0, (UINT32)v, (UINT32)v, false);
        kprintf("[SHELL] Volume %d%%\n", (int)((v * 100 + 32768) / 65536));
        break;
    }
    case KEY_MUTE:
        AudioGetMaster(0, 0, &l, &r, &mute);
        AudioSetMaster(0, 0, l, r, !mute);
        kprintf("[SHELL] Volume %s\n", mute ? "unmuted" : "muted");
        break;
    case KEY_SLEEP:
        if (SleepSupported()) __atomic_store_n(&g_power_req, POWER_SLEEP, __ATOMIC_RELEASE);
        break;
    case KEY_POWER:
        kprintf("[SHELL] Power key pressed\n");
        __atomic_store_n(&g_power_req, POWER_SHUTDOWN, __ATOMIC_RELEASE);
        break;
    }
}

static void desktop_key(const KeyEvent *k)
{
    static bool held[256];                      /* (auto-repeat, for MOD_NOREPEAT hot keys) */
    int ki = (k->scancode & 0x7F) | (k->extended ? 0x80 : 0);
    bool repeat = k->pressed && held[ki];
    held[ki] = k->pressed;
    system_key(k);
    bool win_key = k->extended && k->scancode == KEY_LWIN;

    if (!k->pressed) {
        if (win_key) {
            g_win_down = false;
            if (!g_win_used && !UmGuiHotkey(k->scancode, k->extended, 0, false)) {
                g_menu.open = false;
                DesktopToggleStart();
            }
            return;
        }
        if (k->scancode == KEY_ALT && g_switch.on) { switch_end(true); return; }
        WmKey(k);                               /* releases: to windows that want them */
        return;
    }

    if (win_key) { g_win_down = true; g_win_used = false; return; }

    /* Alt+Tab (Shift reverses), Esc cancels */
    if (k->alt && k->scancode == KEY_TAB && !k->extended) {
        if (!g_switch.on) { g_menu.open = false; start_open(false); switch_begin(k->shift); }
        else switch_step(k->shift);
        if (g_switch.on && external_shell())
            UmGuiHotkey(k->scancode, false, 1 | (k->shift ? 4 : 0), repeat);
        return;
    }
    if (g_switch.on) {
        if (k->scancode == KEY_ESC) switch_end(false);
        return;
    }

    /* Ctrl+Shift+Esc: Task Manager, as on Windows (open already: to the front) */
    if (k->ctrl && k->shift && !k->alt && k->scancode == KEY_ESC && !k->extended) {
        close_popups();
        start_open(false);
        kprintf("[APPS] Ctrl+Shift+Esc: Task Manager\n");
        AppLaunch(APP_TASKMGR);
        return;
    }

    /* Match the HTML omnibar's Ctrl+K, scoped to the Aurora shell. */
    if (!external_shell() && DesktopAurora() && k->ctrl && !k->alt && !k->altgr &&
        (k->ch == 'k' || k->ch == 'K')) {
        close_popups();
        start_open(true);
        return;
    }

    /* A program's RegisterHotKey combination (ShareX's Print Screen) */
    if (k->pressed && UmGuiHotkey(k->scancode, k->extended,
                    (k->alt ? 1u : 0) | (k->ctrl ? 2u : 0) | (k->shift ? 4u : 0) | (g_win_down ? 8u : 0), repeat)) {
        if (g_win_down) g_win_used = true;
        return;
    }

    /* Win+key shortcuts */
    if (g_win_down) {
        g_win_used = true;
        WND *a = WmActiveWindow();
        if (k->extended) {
            WmSnapKey(a, k->scancode);
        } else if (!external_shell() && (k->ch | 0x20) == 'e') {
            start_open(false);
            AppLaunch(APP_EXPLORER);
        } else if ((k->ch | 0x20) == 'd') {
            start_open(false);
            WmShowDesktopToggle();
        } else if (!external_shell() && (k->ch | 0x20) == 's') {
            start_open(true);
        } else if ((k->ch | 0x20) == 'l') {             /* lock the screen */
            close_popups();
            start_open(false);
            LogonLock();
        }
        WmInvalidate();
        return;
    }

    if (g_menu.open && k->scancode == KEY_ESC) { close_popups(); return; }
    if (g_start_open) { start_key(k); return; }
    WmKey(k);
}

/* Window-manager + shell event loop (runs as the 'desktop' kernel thread).
 * Polls PS/2, moves the cursor with save-under, routes input, and
 * recomposites whenever something changed (or once per minute for the
 * clock). */
/* Raw Input (gamepad.h's PAD_RAW_MOUSE and PAD_RAW_KEYBOARD): each mouse
 * event as Windows' RAWMOUSE, with the buttons that went down or up as
 * RI_MOUSE_* flags and a wheel's turn; a turn of the horizontal wheel is
 * a block of its own (the two share usButtonData) */
static void raw_mouse(const InputEvent *ev)
{
    static UINT8 held;
    PadRawMouse m;
    memset(&m, 0, sizeof(m));
    m.flags = ev->absolute ? 1 : 0;                 /* MOUSE_MOVE_ABSOLUTE */
    m.x = ev->dx;
    m.y = ev->dy;
    UINT8 now = ev->buttons & 0x1F, changed = now ^ held;
    for (int b = 0; b < 5; b++)                     /* left, right, middle, back, forward: down 1, up 2 */
        if (changed & (1u << b)) m.button_flags |= (UINT16)((now & (1u << b) ? 1u : 2u) << (2 * b));
    held = now;
    m.raw_buttons = now;
    if (ev->dz) { m.button_flags |= 0x0400; m.button_data = (INT16)(ev->dz * 120); }   /* RI_MOUSE_WHEEL */
    if (m.flags || m.x || m.y || m.button_flags) PadRawInput(PAD_RAW_MOUSE, &m, sizeof(m));
    if (ev->dw) {
        memset(&m, 0, sizeof(m));
        m.button_flags = 0x0800;                    /* RI_MOUSE_HWHEEL */
        m.button_data = (INT16)(ev->dw * 120);
        m.raw_buttons = now;
        PadRawInput(PAD_RAW_MOUSE, &m, sizeof(m));
    }
}

/* ... and each key as RAWKEYBOARD, with the message a program's window
 * gets for it (um_gui.c's gui_key) */
static void raw_key(const InputEvent *ev, const KeyEvent *k)
{
    PadRawKey r;
    memset(&r, 0, sizeof(r));
    r.make = ev->scancode;
    r.flags = (UINT16)((ev->pressed ? 0 : 1) | (ev->extended ? 2 : 0));   /* RI_KEY_BREAK, RI_KEY_E0 */
    r.vkey = (UINT16)(UmScancodeToVk(ev->scancode, ev->extended) & 0xFF);
    bool sys = k && !k->altgr && ((k->alt && !k->ctrl) || r.vkey == 0x12 || r.vkey == 0x79);
    r.message = ev->pressed ? (sys ? 0x0104 : 0x0100) : (sys ? 0x0105 : 0x0101);
    PadRawInput(PAD_RAW_KEYBOARD, &r, sizeof(r));
}

/* Watchdog (called from the timer tick): when the desktop loop has not come
 * round for 3 seconds, log where its thread is, once per stall. */
static Thread *volatile g_desktop_kt;

void DesktopWatchdog(UINT64 now)
{
    static UINT64 reported;
    Thread *kt = g_desktop_kt;
    if (!kt || g_sleeping || now - g_desktop_beat < 300 || reported == g_desktop_beat) return;
    reported = g_desktop_beat;
    bkl_stall_check();
    extern char __text_end[];
    Thread *who[2] = { kt, DesktopLockOwner() };
    for (int i = 0; i < 2; i++) {
        Thread *th = who[i];
        if (!th || (i && th == kt)) continue;
        kprintf("[WATCHDOG] %s: '%s' (TID %llu, state %d); kernel return addresses:\n",
                i ? "the desktop lock is held by" : "the desktop has not responded for 3 s", th->name,
                (unsigned long long)th->tid, th->state);
        if (th->state == THREAD_WAITING && th->in_sleepers) {
            /* A timed sleep that did not end: whose timer, and when it was
             * due (a Hyper-V host showed the desktop asleep for 3 s) */
            UINT64 tsc = rdtsc(), armed = sched_timer_armed(th->sleep_cpu);
            kprintf("[WATCHDOG]   asleep on CPU %u (tick %s) until tick %llu, now %llu; its timer is armed %lld ms from now\n",
                    th->sleep_cpu, sched_tick_stopped(th->sleep_cpu) ? "stopped" : "running",
                    (unsigned long long)th->wake_tick, (unsigned long long)now,
                    g_tsc_per_tick ? (long long)(armed - tsc) / (long long)(g_tsc_per_tick / 10) : 0);
        }
        UINT64 *sp = (UINT64 *)(uintptr_t)th->context.rsp;
        UINT64 *top = (UINT64 *)((uintptr_t)th->kernel_stack + th->stack_size);
        for (int n = 0; sp < top && n < 24; sp++)
            if (*sp >= 0xffffffff80000000ull && *sp < (UINT64)(uintptr_t)__text_end) { kprintf("  %llx\n", *sp); n++; }
    }
}

void DesktopRun(void *arg)
{
    (void)arg;
    if (!g_ready) return;
    g_desktop_kt = sched_current();

    update_clock();
    /* Started from the installation disc: offer to install */
    bool services = false;
    if (SetupIsLive()) AppLaunch(APP_SETUP);
    else {
        /* Installed and started for the first time: the first-boot setup */
        if (WelcomeNeeded()) WelcomeFirstBoot();
        /* The sign-in screen when an account must be chosen or its
         * password typed (logon.c); the automatic services start once an
         * account is signed in, running as it (services.c) */
        LogonStart();
        services = true;
    }
    VirtioInputInit();                          /* touch screens (polled here) */
#ifdef NOVA_WM_SURFACES_ONLY
    if (!ordinary_user_desktop()) WmComposite();
#else
    WmComposite();
#endif
    WmCursorShow(GdiScreenW() / 2, GdiScreenH() / 2);

    RtcTime t; rtc_read(&t);
    int    last_min  = t.minute;
    bool   prev_left = false, prev_right = false, prev_mid = false;
    UINT8  prev_side = 0;
    UINT64 last_press = 0;
    int    last_px = -100, last_py = -100;
    UINT32 pen_serial = 0;                      /* the pen's last packet */
    bool   pen_near = false;                    /* ... said it was in range */

    UINT64 last_desk_check = 0;
    UINT32 last_start_photo_gen = WallpaperThumbsGen();
    UINT64 desk_sig = 0;
    bool   signed_in = false;                   /* the first sign-in happened */
    bool external = false;
    for (;;) {
        g_desktop_beat = sched_ticks();
        /* The window system's lock; the file system's (which program
         * threads take around file access) only for what may use files */
        DesktopLockAlone();
        LogonPoll();
        ConsentPoll();                          /* (a program asking to run as administrator) */
        bool desktop_available = !SetupIsLive() && !RecoverySafeMode() && !LogonActive() && !UmScanoutProtecting();
        if (g_switch.on && (!desktop_available || ConsentActive() || g_switch.session != um_session_rid()))
            switch_end(false);
        UmWmRolePoll(desktop_available);
        UmDesktopShellPoll(desktop_available);
        bool active_external = external_shell();
        if (active_external != external) {
            external = active_external;
            g_start_open = g_menu.open = g_switch.on = false;
            g_hot_ov_n = g_hot_bg_n = 0;
            WmSetWorkArea(RECT(0, 0, GdiScreenW(), external ? GdiScreenH() : g_dock.panel.y - 8));
            WmInvalidateBackground();
        }
        WmGeometryMaintain();
        if (services && LogonTakeFirstSignIn()) {
            signed_in = true;
            RamNode *svc = RamfsResolve(NULL, "\\Windows\\System32\\services.exe");
            if (!svc || !UmSpawnService(svc, "services /autostart", svc->parent))
                kprintf("[SVC] Cannot start services.exe: %s\n", svc ? "out of memory" : "not installed");
        }
        /* an update's first start counts as good once this loop answers
         * with someone signed in or the sign-in screen up (fs/update.h) */
        UpdateDesktopTurn(signed_in || LogonActive());
        ps2_poll();
        VirtioInputPoll();
        monitors_poll();
        if (DisplayTakeMoved()) {               /* (Hyper-V's video memory went elsewhere: hv_video.c) */
            UmWmDisplayReset();
            WmCursorHide();
            relayout(GdiScreenW(), GdiScreenH(), GdiScale());
        }
        power_poll();
        /* C:\\Desktop changed (an installer made a shortcut)? redraw the icons */
        if (g_desktop_beat - last_desk_check >= 50) {
            last_desk_check = g_desktop_beat;
            FsLock();
            UINT64 sig = desktop_files_signature();
            FsUnlock();
            if (sig != desk_sig) { desk_sig = sig; WmInvalidateBackground(); }
        }
        UINT32 start_photo_gen = WallpaperThumbsGen();
        if (last_start_photo_gen != start_photo_gen) {
            last_start_photo_gen = start_photo_gen;
            if (g_start_open) WmInvalidate();
        }
        if (WallpaperChanged()) {
            WallpaperAdoptPending();
            WmInvalidateBackground();
        }

        InputEvent ev;
        bool input = InputPoll(&ev), files = input;
        if (files) FsLock();                    /* (a click may open a file) */
        for (; input; input = InputPoll(&ev)) {
            bool protecting = UmScanoutProtecting();
            if (ev.type == INPUT_KEY) {
                UINT32 kix = (UINT32)(ev.scancode & 0x7F) | (ev.extended ? 0x80u : 0);
                UINT8 bit = (UINT8)(1u << (kix % 8));
                if (protecting || (g_transition_keys[kix / 8] & bit)) {
                    KeyEvent discard;
                    (void)InputTranslateKey(&ev, &discard);
                    if (ev.pressed) g_transition_keys[kix / 8] |= bit;
                    else {
                        g_transition_keys[kix / 8] &= (UINT8)~bit;
                        g_secure_keys[kix / 8] &= (UINT8)~bit;
                        g_secure_stale[kix / 8] &= (UINT8)~bit;
                        if (ev.extended && ev.scancode == KEY_LWIN) g_win_down = false;
                    }
                    continue;
                }
            }
            if (protecting) {
                if (ev.type == INPUT_MOUSE) {
                    prev_left = (ev.buttons & MOUSE_LEFT) != 0;
                    prev_right = (ev.buttons & MOUSE_RIGHT) != 0;
                    prev_mid = (ev.buttons & MOUSE_MIDDLE) != 0;
                    prev_side = ev.buttons & (MOUSE_X1 | MOUSE_X2);
                }
                continue;
            }
            WmGeometryFence(NULL);
            if (ev.type == INPUT_MOUSE && (LogonActive() || ConsentActive())) {   /* (signing in, UAC: the mouse is the screen's) */
                if (ev.absolute) WmCursorMoveAbs(ev.dx, ev.dy);
                else if (ev.dx || ev.dy) WmCursorMoveBy(ev.dx, ev.dy);
                bool left = (ev.buttons & MOUSE_LEFT) != 0;
                if (left && !prev_left) {
                    if (LogonActive()) LogonPress(WmCursorX(), WmCursorY());
                    else ConsentPress(WmCursorX(), WmCursorY());
                }
                prev_left = left;
                prev_right = (ev.buttons & MOUSE_RIGHT) != 0;
                prev_mid = (ev.buttons & MOUSE_MIDDLE) != 0;
            } else if (ev.type == INPUT_MOUSE) {
                bool plain_left = !ev.from_pen && ev.buttons == MOUSE_LEFT &&
                                  !prev_right && !prev_mid && !prev_side && !ev.dz && !ev.dw;
                /* A standalone press can defer to the peer at the end of this record.
                 * The next input fences it before updating buttons or sending release. */
                bool plain_right = !ev.from_pen && ev.buttons == MOUSE_RIGHT &&
                                   !prev_left && !prev_mid && !prev_side && !ev.dz && !ev.dw;
                bool plain_release = !ev.from_pen && !ev.buttons &&
                                     !prev_right && !prev_mid && !prev_side && !ev.dz && !ev.dw;
                bool delegate_motion = plain_left && prev_left;
                raw_mouse(&ev);
                UmSetInputPen(ev.from_pen ? pen_serial : 0);    /* (programs get WM_POINTER* for a pen's) */
                if (ev.absolute) {
                    WmCursorMoveAbs(ev.dx, ev.dy);
                    WmMouseMovePhysical(WmCursorX(), WmCursorY(), delegate_motion);
                    desktop_hover(WmCursorX(), WmCursorY());
                } else if (ev.dx || ev.dy) {
                    WmCursorMoveBy(ev.dx, ev.dy);
                    WmMouseMovePhysical(WmCursorX(), WmCursorY(), delegate_motion);
                    desktop_hover(WmCursorX(), WmCursorY());
                }
                bool left = (ev.buttons & MOUSE_LEFT) != 0;
                bool right = (ev.buttons & MOUSE_RIGHT) != 0;
                bool mid = (ev.buttons & MOUSE_MIDDLE) != 0;
                int  x = WmCursorX(), y = WmCursorY();
                WmSetButtons(ev.buttons & 0x1F);
                if (ev.dz) WmMouseOther(x, y, WM_MOUSE_WHEEL, ev.dz);
                if (ev.dw) WmMouseOther(x, y, WM_MOUSE_HWHEEL, ev.dw);
                if (mid != prev_mid) WmMouseOther(x, y, mid ? WM_MOUSE_MDOWN : WM_MOUSE_MUP, 0);
                prev_mid = mid;
                UINT8 side = ev.buttons & (MOUSE_X1 | MOUSE_X2);
                for (int b = 0; b < 2; b++) {           /* back, forward */
                    UINT8 bit = b ? MOUSE_X2 : MOUSE_X1;
                    if ((side ^ prev_side) & bit) WmMouseOther(x, y, side & bit ? WM_MOUSE_XDOWN : WM_MOUSE_XUP, b + 1);
                }
                prev_side = side;
                if (left && !prev_left) {
                    UINT64 now = sched_ticks();
                    bool dbl = now - last_press <= 45 &&
                               x - last_px <= 4 && last_px - x <= 4 &&
                               y - last_py <= 4 && last_py - y <= 4;
                    last_press = dbl ? 0 : now;     /* no triple-click */
                    last_px = x; last_py = y;
                    desktop_press(x, y, dbl, plain_left);
                } else if (!left && prev_left) {
                    WmMouseButton(x, y, WM_MOUSE_UP, plain_release);
                }
                if (right && !prev_right && !left && !WmMouseRightPress(x, y, plain_right))
                    desktop_right_press(x, y);
                if (!right && prev_right) WmMouseOther(x, y, WM_MOUSE_RUP, 0);
                prev_left = left;
                prev_right = right;
                UmSetInputPen(0);
            } else if (ev.type == INPUT_TOUCH) {
                if (!LogonActive() && !ConsentActive()) touch_event(&ev);
            } else if (ev.type == INPUT_PEN) {
                pen_serial = TabletPacketIn(&ev);
                if (!ev.pressed && pen_near) {
                    /* out of range: no pointer motion comes, so the window it
                     * was over gets one more move, tagged, for WM_POINTERLEAVE */
                    UmSetInputPen(pen_serial);
                    WmMouseMove(WmCursorX(), WmCursorY());
                    UmSetInputPen(0);
                }
                pen_near = ev.pressed != 0;
            } else if (ev.type == INPUT_KEY) {
                KeyEvent k;
                bool key = InputTranslateKey(&ev, &k);
                if (LogonActive()) {                    /* (the keyboard too) */
                    if (key && k.extended && k.scancode == KEY_LWIN && !k.pressed) g_win_down = false;   /* (Win+L's) */
                    if (key) { system_key(&k); LogonKey(&k); }
                    continue;
                }
                /* (the secure desktop: only the dialog hears it, and a key
                 * pressed there is its until released, repeats too, so
                 * Alt+Y types no y once the dialog has gone and a held
                 * Alt+N or Enter does not answer the next one) */
                UINT32 kix = (UINT32)(ev.scancode & 0x7F) | (ev.extended ? 0x80u : 0);
                UINT8 bit = (UINT8)(1u << (kix % 8));
                bool held_here = (g_secure_keys[kix / 8] & bit) != 0, on = ConsentActive();
                if (on && ConsentSerial() != g_secure_seen) {   /* (a new prompt: keys held from the last one are not its) */
                    for (int i = 0; i < 32; i++) g_secure_stale[i] = g_secure_keys[i];
                    g_secure_seen = ConsentSerial();
                }
                if (on || held_here) {
                    bool stale = (g_secure_stale[kix / 8] & bit) != 0;
                    if (ev.pressed) g_secure_keys[kix / 8] |= bit;
                    else { g_secure_keys[kix / 8] &= (UINT8)~bit; g_secure_stale[kix / 8] &= (UINT8)~bit; }
                    if (key && k.extended && k.scancode == KEY_LWIN && !k.pressed) g_win_down = false;
                    if (key && !(stale && k.pressed)) ConsentKey(&k);   /* (no repeats of a key pressed before it opened) */
                    continue;
                }
                raw_key(&ev, key ? &k : NULL);
                if (key) desktop_key(&k);
            }
        }
        if (files) FsUnlock();

        WmTick();                               /* (takes the file-system lock as needed) */
        UmPoll();                               /* reclaim exited programs */
        NetworkPromptPoll();                    /* (the firewall: which network it is on) */
        UmUpdateForeground();                   /* (the active window's process) */
        KbdCurrent();                           /* follow a program's change to the keyboard layout */

        rtc_read(&t);
        if (t.minute != last_min) {
            last_min = t.minute;
            update_clock();
            if (aurora_workspace_visible()) WmInvalidateBackground();
            else WmInvalidate();
        }

#ifdef NOVA_WM_SCENE_TEST
        UmWmSceneMaintain();
#endif
#ifdef NOVA_WM_GL_PROBE
        if (!SetupIsLive() && !RecoverySafeMode() && !LogonActive() && !ConsentActive())
            UmScanoutGlPresenterCheck(um_session_rid());
#endif
#ifdef NOVA_WM_SCANOUT_DIAG
        if (!SetupIsLive() && !RecoverySafeMode() && !LogonActive() && !ConsentActive())
            UmScanoutDiagnosticRequest(um_session_rid());
#endif
        if (WmNeedsRedraw() && !UmWmDisplayActive()
#ifdef NOVA_WM_SCENE_TEST
            && !UmWmSceneRecovery()
#endif
#ifdef NOVA_WM_SURFACES_ONLY
            && (!ordinary_user_desktop() || !UmWmSceneCanPresentDesktop())
#endif
        ) {
            /* Drawing needs only the desktop lock (built-in apps' painters
             * take the big one back, see WND.paint_lock_free): the other
             * CPUs keep entering the kernel meanwhile.  What draws from
             * files (icons, the desktop's files, Start, most built-in
             * apps' painters) takes the file-system lock itself, only for
             * that: a whole redraw takes 50-100 ms in QEMU without KVM,
             * which file services would otherwise wait out */
            bkl_release();
            WmComposite();              /* redraws the pointer too */
            bkl_acquire();
        }
        DesktopUnlockAlone();
        /* Sleep until the next tick (10 ms: input is collected at the
         * tick) instead of spinning.  Sleeping in the scheduler, not
         * halting the CPU, leaves the CPU to its idle thread, which takes
         * work from busy CPUs meanwhile. */
        sched_sleep_tick();
    }
}
