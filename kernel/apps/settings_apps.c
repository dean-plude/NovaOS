/*
 * settings_apps.c — Settings' Apps page (Windows 11's Apps > Installed apps)
 *
 * The app packages installed for the account on the screen, as the
 * package installer (userland/programs/appx.c) records them in its
 * package repository (HKCU\Software\Classes\Local Settings\Software\
 * Microsoft\Windows\CurrentVersion\AppModel\Repository\Packages): each
 * one's tile logo, display name, publisher and version, with an Uninstall
 * button.  Framework packages are left out, as Windows' list leaves them
 * out (they go when nothing uses them; appx refuses to remove one that a
 * package still needs).  Uninstall asks first ("Uninstall" again, or
 * Cancel), then runs "appx remove <full name>" as Windows' deployment
 * service removes a package: as the system, so without UAC's prompt
 * (UmSpawnElevated, as the App Store's installers run).  The keyboard
 * works it too: Up and Down choose an app, Delete asks to uninstall it,
 * Enter confirms and Esc cancels.  Each step is logged as "[SETTINGS]
 * Apps: ...", which the core suite's packaged-apps check
 * (tests/selftest/core/179-appxshell.py) waits for.
 */

#include "apps.h"
#include "settings_snapshot.h"
#include "settings_view.h"
#include "../lib/string.h"
#include "../ke/printf.h"
#include "../wm/input.h"
#include "../um/um.h"

#define APPS_REPO  "Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages"

typedef struct {
    char full[128];                     /* the package's full name */
    char name[64], publisher[64], version[24];
    char logo[RAMFS_PATH_MAX];          /* its tile logo (the first application's), C: path without "C:" */
} PkgRow;

static PkgRow g_rows[NOVA_WM_SETTINGS_APPS_MAX_ROWS];
static int  g_n;
static int  g_sel = -1;                 /* the app chosen with the keyboard */
static int  g_ask = -1;                 /* the app whose Uninstall waits for its confirmation */
static UINT32 g_rows_rid, g_note_rid;
static UINT32 g_gen;                    /* the registry generation listed */
static UmProcess *g_job;                /* appx remove, running */
static char g_job_full[128], g_job_name[64];
static char g_note[160];                /* what the last uninstall did */

static const char *no_drive(const char *p) { return (p[0] | 0x20) == 'c' && p[1] == ':' ? p + 2 : p; }

static void repo_path(char *out, int cap)
{
    char sid[64];
    um_account_sid_string(um_session_rid(), sid, sizeof(sid));
    ksnprintf(out, cap, "User\\%s\\" APPS_REPO, sid);
}

static void ascii(const UINT16 *w, int n, char *out, int cap)
{
    int i = 0;
    for (; i < n && i < cap - 1; i++) out[i] = w[i] < 0x80 ? (char)w[i] : '?';
    out[i] = '\0';
}

/* The packages, again (the registry changed since they were listed) */
static void list(void)
{
    char repo[256];
    repo_path(repo, sizeof(repo));
    g_gen = um_registry_generation();
    UINT32 rid = um_session_rid();
    if (g_rows_rid != rid) g_sel = g_ask = -1;
    g_rows_rid = rid;
    g_n = 0;
    for (UINT32 i = 0; g_n < NOVA_WM_SETTINGS_APPS_MAX_ROWS; i++) {
        UINT16 w[128];
        char key[256], akey[256];
        int n = um_registry_enum_key(repo, i, w, 127, NULL);
        if (n < 0) break;
        PkgRow *r = &g_rows[g_n];
        memset(r, 0, sizeof(*r));
        ascii(w, n, r->full, sizeof(r->full));
        ksnprintf(key, sizeof(key), "%s\\%s", repo, r->full);
        UINT32 fw = 0;
        if (um_registry_get_dword(key, "Framework", &fw) && fw) continue;
        if (!um_registry_get_sz(key, "DisplayName", r->name, sizeof(r->name)) || !r->name[0]) {
            const char *us = strchr(r->full, '_');     /* (its name: Name_Version_...) */
            int len = us ? (int)(us - r->full) : (int)strlen(r->full);
            if (len > (int)sizeof(r->name) - 1) len = (int)sizeof(r->name) - 1;
            memcpy(r->name, r->full, (size_t)len);
            r->name[len] = '\0';
        }
        um_registry_get_sz(key, "PublisherDisplayName", r->publisher, sizeof(r->publisher));
        um_registry_get_sz(key, "Version", r->version, sizeof(r->version));
        /* the tile logo: its first application's, else the package's */
        char logo[RAMFS_PATH_MAX] = "";
        ksnprintf(akey, sizeof(akey), "%s\\Applications", key);
        int m = um_registry_enum_key(akey, 0, w, 63, NULL);
        if (m >= 0) {
            char id[64];
            ascii(w, m, id, sizeof(id));
            ksnprintf(akey, sizeof(akey), "%s\\Applications\\%s", key, id);
            um_registry_get_sz(akey, "Logo", logo, sizeof(logo));
        }
        if (!logo[0]) um_registry_get_sz(key, "Logo", logo, sizeof(logo));
        strncpy(r->logo, no_drive(logo), sizeof(r->logo) - 1);
        g_n++;
    }
    if (g_sel >= g_n) g_sel = g_n - 1;
    if (g_ask >= g_n) g_ask = -1;
}

static void refresh_rows(void)
{
    if (um_registry_generation() != g_gen || um_session_rid() != g_rows_rid) list();
}

/* Run "appx remove" for row @i */
static void uninstall(int i)
{
    g_ask = -1;
    if (i < 0 || i >= g_n || g_job || g_rows_rid != um_session_rid()) return;
    g_note_rid = g_rows_rid;
    RamNode *appx = RamfsResolve(NULL, "\\Windows\\System32\\appx.exe");
    char cmd[200], err[160];
    if (!appx) { ksnprintf(g_note, sizeof(g_note), "The package installer (appx.exe) is missing."); return; }
    ksnprintf(cmd, sizeof(cmd), "appx remove %s", g_rows[i].full);
    g_job = UmSpawnElevated(appx, cmd, appx->parent, NULL, err, sizeof(err));
    if (!g_job) {
        ksnprintf(g_note, sizeof(g_note), "%s could not be uninstalled: %s", g_rows[i].name, err);
        kprintf("[SETTINGS] Apps: %s could not be uninstalled: %s\n", g_rows[i].full, err);
        return;
    }
    strcpy(g_job_full, g_rows[i].full);
    strcpy(g_job_name, g_rows[i].name);
    ksnprintf(g_note, sizeof(g_note), "Uninstalling %s...", g_rows[i].name);
    kprintf("[SETTINGS] Apps: uninstalling %s\n", g_job_full);
}

static bool running(const PkgRow *row)
{
    return g_job && g_note_rid == g_rows_rid && !strcmp(g_job_full, row->full);
}

static RamNode *row_logo(const PkgRow *row)
{
    RamNode *logo = row->logo[0] ? RamfsResolve(NULL, row->logo) : NULL;
    return logo && !logo->dir ? logo : NULL;
}

static void describe_row(NovaWmSettingsAppsRow *out, int i)
{
    const PkgRow *row = &g_rows[i];
    *out = (NovaWmSettingsAppsRow){0};
    if (i == g_sel) out->flags |= NOVA_WM_SETTINGS_APP_SELECTED;
    if (i == g_ask) out->flags |= NOVA_WM_SETTINGS_APP_CONFIRM;
    if (running(row)) out->flags |= NOVA_WM_SETTINGS_APP_RUNNING;
    strcpy(out->name, row->name);
    if (i != g_ask)
        ksnprintf(out->detail, sizeof(out->detail), "%s%s%s", row->publisher,
                  row->publisher[0] && row->version[0] ? "  -  " : "", row->version);
}

static void paint_logo(void *context, int x, int y)
{
    RamNode *logo = context;
    if (logo) AppDrawNodeIcon(logo, x, y, NOVA_WM_SETTINGS_APPS_ICON_SIDE);
    else AppDrawGlyph(GL_WINDOWS, x + 4, y + 4, 24, UI_TEXT2);
}

int AppsPagePaint(int x, int y, int w)
{
    refresh_rows();
    SettingsPaintAppsIntro(x, y);
    for (int i = 0; i < g_n; i++) {
        NovaWmSettingsAppsRow row;
        describe_row(&row, i);
        SettingsPaintAppsRow(&row, x, y + SETTINGS_APPS_INTRO_H, w, i, paint_logo, row_logo(&g_rows[i]));
    }
    return SettingsPaintAppsFooter((unsigned)g_n, g_note_rid == g_rows_rid ? g_note : "", x, y);
}

bool AppsPageDescribe(NovaWmSettingsAppsBody *out)
{
    UINT32 rid = um_session_rid();
    if (!rid) return false;
    refresh_rows();
    if (g_rows_rid != rid || g_gen != um_registry_generation()) return false;
    out->total = (unsigned)g_n;
    if (g_note_rid == rid && g_note[0]) {
        out->note_present = 1;
        strcpy(out->note, g_note);
    }
    return true;
}

bool AppsPageDescribeRows(NovaWmSettingsAppsBody *out, uint32_t scale,
                          uint32_t icons[][NOVA_WM_SETTINGS_APPS_ICON_PIXELS])
{
    if (g_rows_rid != um_session_rid() || out->total != (unsigned)g_n ||
        out->first > out->total || out->count > out->total - out->first)
        return false;
    for (unsigned i = 0; i < out->count; ++i) {
        int row = (int)(out->first + i);
        NovaWmSettingsAppsRow *p = &out->rows[i];
        describe_row(p, row);
        RamNode *logo = row_logo(&g_rows[row]);
        if (logo) AppDescribeNodeIcon(logo, NOVA_WM_SETTINGS_APPS_ICON_SIDE, (int)scale, &p->icon, icons[i]);
    }
    return g_gen == um_registry_generation();
}

bool AppsPageMouse(int px, int py, int pw, int mx, int my)
{
    int y = py + SETTINGS_APPS_INTRO_H;
    for (int i = 0; i < g_n; i++) {
        if (running(&g_rows[i])) continue;
        if (UiHit(SettingsAppsUninstallButton(px, y, pw, i), mx, my)) {
            g_sel = i;
            if (g_ask == i) uninstall(i);
            else g_ask = i;
            return true;
        }
        if (g_ask == i && UiHit(SettingsAppsCancelButton(px, y, pw, i), mx, my)) { g_ask = -1; return true; }
    }
    return false;
}

bool AppsPageKey(const KeyEvent *k)
{
    if (k->scancode == KEY_ESC && g_ask >= 0) { g_ask = -1; return true; }
    if (k->scancode == KEY_ENTER && !k->extended && g_ask >= 0) { uninstall(g_ask); return true; }
    if (!k->extended) return false;
    /* Navigation must work before a newly opened page gets its first frame. */
    if (k->scancode == KEY_DOWN || k->scancode == KEY_UP) refresh_rows();
    if (!g_n) return false;
    if (k->scancode == KEY_DOWN) { g_sel = g_sel + 1 < g_n ? g_sel + 1 : g_n - 1; g_ask = -1; return true; }
    if (k->scancode == KEY_UP && g_sel > 0) { g_sel--; g_ask = -1; return true; }
    if (k->scancode == KEY_DELETE && g_sel >= 0) {
        g_ask = g_sel;
        kprintf("[SETTINGS] Apps: uninstall %s?\n", g_rows[g_sel].full);
        return true;
    }
    return false;
}

/* The uninstall finished, or the packages changed: repaint */
bool AppsPageTick(void)
{
    if (g_job) {
        UINT32 status = 0;
        if (!UmHasExited(g_job, &status, NULL, 0)) return false;
        UmRelease(g_job);
        g_job = NULL;
        if (status) ksnprintf(g_note, sizeof(g_note), "%s could not be uninstalled (appx: %u).", g_job_name, status);
        else ksnprintf(g_note, sizeof(g_note), "%s was uninstalled.", g_job_name);
        kprintf("[SETTINGS] Apps: %s %s (%u)\n", g_job_full, status ? "not uninstalled" : "uninstalled", status);
        return true;
    }
    if (um_registry_generation() == g_gen && um_session_rid() == g_rows_rid) return false;
    /* Consume the observed change before queuing a scene. Repeated damage
     * marks otherwise invalidate that scene while the peer is drawing it. */
    list();
    return true;
}
