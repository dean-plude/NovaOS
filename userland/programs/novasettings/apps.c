/*
 * apps.c — Settings' Apps page (Windows 11's Apps > Installed apps)
 *
 * The app packages installed for the account on the screen, as the
 * package installer (userland/programs/appx.c) records them in its
 * package repository (HKCU\Software\Classes\Local Settings\Software\
 * Microsoft\Windows\CurrentVersion\AppModel\Repository\Packages): each
 * one's tile logo, display name, publisher and version, with an Uninstall
 * button.  Framework packages are left out, as Windows' list leaves them
 * out (they go when nothing uses them; appx refuses to remove one that a
 * package still needs).  Uninstall asks first ("Uninstall" again, or
 * Cancel), then runs "appx remove <full name>" as an administrator (Windows'
 * deployment service removes a package as the system), so an administrator
 * sees no other question and UAC asks a standard user for one's password.  The keyboard
 * works it too: Up and Down choose an app, Delete asks to uninstall it,
 * Enter confirms and Esc cancels.  Each step is logged as "[SETTINGS]
 * Apps: ...", which the core suite's packaged-apps check
 * (tests/selftest/core/179-appxshell.py) waits for.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pages.h"
#include "sys.h"

#define ROW_H      64
#define APPS_MAX   32
#define APPS_REPO  "Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages"

typedef struct {
    char full[128];                     /* the package's full name */
    char name[64], publisher[64], version[24];
    char logo[UI_PATH_MAX];             /* its tile logo (the first application's) */
} PkgRow;

static PkgRow g_rows[APPS_MAX];
static int  g_n;
static int  g_sel = -1;                 /* the app chosen with the keyboard */
static int  g_ask = -1;                 /* the app whose Uninstall waits for its confirmation */
static UINT64 g_looked;                 /* when they were listed (PageEvery) */
static void *g_job;                /* appx remove, running */
static char g_job_full[128], g_job_name[64];
static char g_note[160];                /* what the last uninstall did */

/* A package's picture, kept: its logo as an icon draws it, or NULL */
static GdiIcon *logo_of(const char *path)
{
    static struct { char path[UI_PATH_MAX]; GdiIcon *ic; } kept[APPS_MAX];
    static int n;
    for (int i = 0; i < n; i++) if (!strcmp(kept[i].path, path)) return kept[i].ic;
    if (n == APPS_MAX) return NULL;
    snprintf(kept[n].path, sizeof(kept[n].path), "%s", path);
    kept[n].ic = UiLoadFileIcon(path);
    return kept[n++].ic;
}

/* The packages: true if they changed since they were listed last */
static bool list(void)
{
    static PkgRow now[APPS_MAX];
    int n = 0;
    memset(now, 0, sizeof(now));
    for (int i = 0; n < APPS_MAX; i++) {
        char key[512], app[640], id[64];
        PkgRow *r = &now[n];
        if (!SysRegKey(true, APPS_REPO, i, r->full, sizeof(r->full))) break;
        snprintf(key, sizeof(key), APPS_REPO "\\%s", r->full);
        unsigned fw = 0;
        if (SysRegNumber(true, key, "Framework", &fw) && fw) { memset(r, 0, sizeof(*r)); continue; }
        if (!SysRegText(true, key, "DisplayName", r->name, sizeof(r->name)) || !r->name[0])
            snprintf(r->name, sizeof(r->name), "%.*s", (int)strcspn(r->full, "_"), r->full);   /* (Name_Version_...) */
        SysRegText(true, key, "PublisherDisplayName", r->publisher, sizeof(r->publisher));
        SysRegText(true, key, "Version", r->version, sizeof(r->version));
        /* the tile logo: its first application's, else the package's */
        snprintf(app, sizeof(app), "%s\\Applications", key);
        if (SysRegKey(true, app, 0, id, sizeof(id))) {
            snprintf(app, sizeof(app), "%s\\Applications\\%s", key, id);
            SysRegText(true, app, "Logo", r->logo, sizeof(r->logo));
        }
        if (!r->logo[0]) SysRegText(true, key, "Logo", r->logo, sizeof(r->logo));
        n++;
    }
    bool changed = n != g_n || memcmp(now, g_rows, sizeof(now));
    memcpy(g_rows, now, sizeof(now));
    g_n = n;
    if (g_sel >= g_n) g_sel = g_n - 1;
    if (g_ask >= g_n) g_ask = -1;
    return changed;
}

static GdiRect r_uninstall(int x, int y, int w, int i) { return RECT(x + w - 16 - 104, y + i * ROW_H + 14, 104, 32); }
static GdiRect r_cancel(int x, int y, int w, int i)    { return RECT(x + w - 16 - 104 - 10 - 88, y + i * ROW_H + 14, 88, 32); }

/* Run "appx remove" for row @i */
static void uninstall(int i)
{
    g_ask = -1;
    if (i < 0 || i >= g_n || g_job) return;
    char args[200];
    snprintf(args, sizeof(args), "remove %s", g_rows[i].full);
    g_job = SysRunAdmin("C:\\Windows\\System32\\appx.exe", args);
    if (!g_job) {
        snprintf(g_note, sizeof(g_note), "%s was not uninstalled: it needs an administrator's permission.", g_rows[i].name);
        UiLog("[SETTINGS] Apps: %s could not be uninstalled\n", g_rows[i].full);
        return;
    }
    strcpy(g_job_full, g_rows[i].full);
    strcpy(g_job_name, g_rows[i].name);
    snprintf(g_note, sizeof(g_note), "Uninstalling %s...", g_rows[i].name);
    UiLog("[SETTINGS] Apps: uninstalling %s\n", g_job_full);
}

int AppsPagePaint(int x, int y, int w)
{
    if (PageEvery(&g_looked, 100)) list();
    GdiTextT(x, y, "Apps installed from app packages (.msix, .appx) for this account.", UI_TEXT2);
    y += 32;
    for (int i = 0; i < g_n; i++) {
        PkgRow *r = &g_rows[i];
        int ry = y + i * ROW_H;
        GdiRoundRect(RECT(x, ry, w, ROW_H - 8), 8, i == g_sel ? UI_HOVER : UI_CARD, GDI_TRANSPARENT);
        GdiIcon *logo = r->logo[0] ? logo_of(r->logo) : NULL;
        if (!logo || !IconDraw(logo, x + 14, ry + 12, 32)) AppDrawGlyph(GL_WINDOWS, x + 18, ry + 16, 24, UI_TEXT2);
        GdiTextBold(x + 58, ry + 10, r->name, UI_TEXT);
        char sub[120];
        if (i == g_ask) snprintf(sub, sizeof(sub), "This app and its info will be uninstalled.");
        else snprintf(sub, sizeof(sub), "%s%s%s", r->publisher, r->publisher[0] && r->version[0] ? "  -  " : "",
                       r->version);
        GdiTextT(x + 58, ry + 32, sub, UI_TEXT2);
        if (g_job && !strcmp(g_job_full, r->full)) continue;    /* (being uninstalled: no buttons) */
        if (i == g_ask) UiButton(r_cancel(x, y, w, i), "Cancel", false);
        UiButton(r_uninstall(x, y, w, i), "Uninstall", i == g_ask);
    }
    int by = y + (g_n ? g_n * ROW_H : 0);
    if (!g_n) { GdiTextT(x, by + 8, "No apps are installed from packages.", UI_TEXT2); by += 40; }
    if (g_note[0]) { GdiTextT(x, by + 8, g_note, UI_TEXT2); by += 40; }
    return by;
}

void AppsPageMouse(int px, int py, int pw, int mx, int my)
{
    int y = py + 32;
    for (int i = 0; i < g_n; i++) {
        if (g_job && !strcmp(g_job_full, g_rows[i].full)) continue;
        if (UiHit(r_uninstall(px, y, pw, i), mx, my)) {
            g_sel = i;
            if (g_ask == i) uninstall(i);
            else g_ask = i;
            return;
        }
        if (g_ask == i && UiHit(r_cancel(px, y, pw, i), mx, my)) { g_ask = -1; return; }
    }
}

bool AppsPageKey(const KeyEvent *k)
{
    if (k->scancode == KEY_ESC && g_ask >= 0) { g_ask = -1; return true; }
    if (k->scancode == KEY_ENTER && !k->extended && g_ask >= 0) { uninstall(g_ask); return true; }
    if (!k->extended || !g_n) return false;
    if (k->scancode == KEY_DOWN) { g_sel = g_sel + 1 < g_n ? g_sel + 1 : g_n - 1; g_ask = -1; return true; }
    if (k->scancode == KEY_UP && g_sel > 0) { g_sel--; g_ask = -1; return true; }
    if (k->scancode == KEY_DELETE && g_sel >= 0) {
        g_ask = g_sel;
        UiLog("[SETTINGS] Apps: uninstall %s?\n", g_rows[g_sel].full);
        return true;
    }
    return false;
}

/* The uninstall finished, or the packages changed: repaint */
bool AppsPageTick(void)
{
    if (g_job) {
        unsigned status = 0;
        if (!SysRunDone(g_job, &status)) return false;
        g_job = NULL;
        if (status) snprintf(g_note, sizeof(g_note), "%s could not be uninstalled (appx: %u).", g_job_name, status);
        else snprintf(g_note, sizeof(g_note), "%s was uninstalled.", g_job_name);
        UiLog("[SETTINGS] Apps: %s %s (%u)\n", g_job_full, status ? "not uninstalled" : "uninstalled", status);
        list();
        return true;
    }
    return PageEvery(&g_looked, 100) && list();
}
