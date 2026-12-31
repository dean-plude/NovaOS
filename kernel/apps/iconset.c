/*
 * iconset.c — icon sets (see iconset.h)
 */

#include "iconset.h"
#include "../wm/wallpaper.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../ke/printf.h"
#include "../um/um.h"
#include "../gdi/png.h"

static char     g_set[RAMFS_NAME_MAX];      /* "" built in */
static GdiIcon *g_icons[K_COUNT];

/* @dir's file for key @k (.ico before .png) */
static RamNode *set_file(RamNode *dir, int k)
{
    char name[RAMFS_NAME_MAX];
    ksnprintf(name, sizeof(name), "%s.ico", IconKeyName((IconKey)k));
    RamNode *f = RamfsFind(dir, name);
    if (!f) {
        ksnprintf(name, sizeof(name), "%s.png", IconKeyName((IconKey)k));
        f = RamfsFind(dir, name);
    }
    return f && !f->dir ? f : NULL;
}

static GdiIcon *load_icon(RamNode *f)
{
    if (!f || !RamfsLoad(f) || !f->data || !f->size) return NULL;
    return PngIsPng(f->data, f->size) ? IconFromPng(f->data, f->size) : IconLoad(f->data, f->size);
}

static void load(const char *name)
{
    for (int k = 0; k < K_COUNT; k++) { IconFree(g_icons[k]); g_icons[k] = NULL; }
    strncpy(g_set, name, sizeof(g_set) - 1);
    g_set[sizeof(g_set) - 1] = '\0';
    if (!g_set[0]) return;
    char path[RAMFS_PATH_MAX];
    ksnprintf(path, sizeof(path), "%s\\%s", ICONSET_DIR, g_set);
    RamNode *dir = RamfsResolve(NULL, path);
    int n = 0;
    if (dir && dir->dir)
        for (int k = 0; k < K_COUNT; k++)
            if ((g_icons[k] = load_icon(set_file(dir, k)))) n++;
    kprintf("[ICONS] Icon set %s: %d of %d icons\n", g_set, n, K_COUNT);
}

void IconSetInit(void)
{
    char name[RAMFS_NAME_MAX];
    if (!um_registry_get_sz(PERSONALIZE_KEY, "IconSet", name, sizeof(name))) return;
    FsLock();
    load(name);
    FsUnlock();
}

bool IconSetChoose(const char *name)
{
    if (strlen(name) >= sizeof(g_set)) return false;
    load(name);
    um_registry_set_sz(PERSONALIZE_KEY, "IconSet", g_set);
    WmInvalidateBackground();                   /* (the desktop's icons) */
    return true;
}

GdiIcon *IconSetApp(AppId id)       { int k = AppIconKey(id); return k >= 0 ? g_icons[k] : NULL; }
GdiIcon *IconSetFile(void)          { return g_icons[K_FILE]; }
GdiIcon *IconSetPc(void)            { return g_icons[K_PC]; }
GdiIcon *IconSetFolder(FolderKind k)
{
    static const int keys[] = { K_FOLDER, K_DOCUMENTS, K_DOWNLOADS, K_PICTURES, K_PROJECTS };
    return (int)k >= 0 && (int)k < 5 ? g_icons[keys[k]] : NULL;
}
