/* pictures.c — wallpaper pictures and icon sets for Settings (pictures.h) */
#include <novaui.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pictures.h"
#include "sys.h"

#define WALL_DIR "C:\\Windows\\Web\\Wallpaper"
#define SET_DIR  "C:\\Windows\\Web\\Icons"

/* -----------------------------------------------------------------------
 * The lists
 * ----------------------------------------------------------------------- */
enum { L_WALL, L_WALL_ADD, L_SETS, L_SETS_ADD, L_COUNT };
static const int g_max[L_COUNT] = { PICS_MAX, CANDS_MAX, SETS_MAX, CANDS_MAX };
static PicList   g_list[L_COUNT];
static UINT64    g_read;                 /* when they were read (UiTicks), 0 never */

static bool add(PicList *l, int max, const char *dir, const char *name)
{
    if (l->n >= max) return false;
    if (!l->path && !(l->path = calloc((size_t)max, sizeof(PicPath)))) return false;
    UiPathJoin(l->path[l->n++], UI_PATH_MAX, dir, name);
    return true;
}

static bool is_png(const UiDirEntry *e) { return !e->dir && FileHasExt(e->name, ".png"); }

/* The icon a file of a set is for (its name without .ico or .png), or -1 */
static int key_of(const UiDirEntry *e)
{
    if (e->dir || !(FileHasExt(e->name, ".ico") || FileHasExt(e->name, ".png"))) return -1;
    size_t n = strlen(e->name) - 4;
    for (int k = 0; k < K_COUNT; k++) {
        const char *key = IconKeyName((IconKey)k);
        size_t i = 0;
        while (i < n && key[i] && (key[i] | 0x20) == (e->name[i] | 0x20)) i++;
        if (i == n && !key[i]) return k;
    }
    return -1;
}

static bool is_set(const char *dir)
{
    UiDirEntry *e = NULL;
    int n = UiDirList(dir, &e);
    bool set = false;
    for (int i = 0; i < n && !set; i++) set = key_of(&e[i]) >= 0;
    UiFree(e);
    return set;
}

static bool in_dir(const char *dir, const char *name)
{
    PicPath p;
    UiPathJoin(p, sizeof(p), dir, name);
    return UiFileExists(p);
}

static int by_path(const void *a, const void *b) { return strcmp(a, b); }

/* What could be added from the user's folders and one folder down */
static void candidates(PicList *walls, PicList *sets)
{
    static const char *const places[] = { "C:\\Downloads", "C:\\Pictures", "C:\\Documents", "C:\\Desktop" };
    for (int p = 0; p < 4; p++) {
        UiDirEntry *e = NULL, *s = NULL;
        int n = UiDirList(places[p], &e);
        for (int i = 0; i < n; i++) {
            if (is_png(&e[i]) && !in_dir(WALL_DIR, e[i].name)) add(walls, CANDS_MAX, places[p], e[i].name);
            if (!e[i].dir) continue;
            PicPath sub;
            UiPathJoin(sub, sizeof(sub), places[p], e[i].name);
            int m = UiDirList(sub, &s);
            bool set = false;
            for (int k = 0; k < m && !set; k++) set = key_of(&s[k]) >= 0;
            if (set && !in_dir(SET_DIR, e[i].name)) add(sets, CANDS_MAX, places[p], e[i].name);
            for (int k = 0; k < m; k++) {
                if (!set && is_png(&s[k]) && !in_dir(WALL_DIR, s[k].name)) add(walls, CANDS_MAX, sub, s[k].name);   /* (a set's pictures are icons) */
                PicPath deep;
                UiPathJoin(deep, sizeof(deep), sub, s[k].name);
                if (s[k].dir && is_set(deep) && !in_dir(SET_DIR, s[k].name)) add(sets, CANDS_MAX, sub, s[k].name);
            }
            UiFree(s);
            s = NULL;
        }
        UiFree(e);
    }
}

/* Read them all: true if one changed */
static bool read_lists(void)
{
    PicList now[L_COUNT];
    memset(now, 0, sizeof(now));
    UiDirEntry *e = NULL;
    int n = UiDirList(WALL_DIR, &e);
    for (int i = 0; i < n; i++) if (is_png(&e[i])) add(&now[L_WALL], PICS_MAX, WALL_DIR, e[i].name);
    UiFree(e);
    e = NULL;
    n = UiDirList(SET_DIR, &e);
    for (int i = 0; i < n; i++) {
        PicPath p;
        UiPathJoin(p, sizeof(p), SET_DIR, e[i].name);
        if (e[i].dir && is_set(p)) add(&now[L_SETS], SETS_MAX, SET_DIR, e[i].name);
    }
    UiFree(e);
    candidates(&now[L_WALL_ADD], &now[L_SETS_ADD]);
    bool changed = false;
    for (int i = 0; i < L_COUNT; i++) {
        PicList *l = &g_list[i];
        if (now[i].n) qsort(now[i].path, (size_t)now[i].n, sizeof(PicPath), by_path);
        bool same = now[i].n == l->n;
        for (int k = 0; same && k < l->n; k++) same = !strcmp(now[i].path[k], l->path[k]);
        changed |= !same;
        free(l->path);
        *l = now[i];
    }
    g_read = UiTicks() | 1;
    return changed;
}

static const PicList *list(int i)
{
    if (!g_read) read_lists();
    return &g_list[i];
}

const PicList *Wallpapers(void)          { return list(L_WALL); }
const PicList *WallpaperCandidates(void) { return list(L_WALL_ADD); }
const PicList *IconSets(void)            { return list(L_SETS); }
const PicList *IconSetCandidates(void)   { return list(L_SETS_ADD); }
void PicturesOpened(void)                { g_read = 0; }

bool WallpaperInstall(const char *from, char *path, int cap)
{
    UiMakeDir("C:\\Windows\\Web");
    UiMakeDir(WALL_DIR);
    UiPathJoin(path, cap, WALL_DIR, UiFileName(from));
    if (UiFileExists(path) || !UiCopy(from, path)) return false;
    UiLog("[SETTINGS] Added the picture %s\n", path);
    g_read = 0;
    return true;
}

bool IconSetInstall(const char *from, char *path, int cap)
{
    UiMakeDir("C:\\Windows\\Web");
    UiMakeDir(SET_DIR);
    UiPathJoin(path, cap, SET_DIR, UiFileName(from));
    if (UiFileExists(path) || !UiMakeDir(path)) return false;
    UiDirEntry *e = NULL;
    int n = UiDirList(from, &e), copied = 0;
    for (int i = 0; i < n; i++) {
        PicPath a, b;
        if (key_of(&e[i]) < 0) continue;
        UiPathJoin(a, sizeof(a), from, e[i].name);
        UiPathJoin(b, sizeof(b), path, e[i].name);
        copied += UiCopy(a, b);
    }
    UiFree(e);
    UiLog("[SETTINGS] Added the icon set %s (%d icons)\n", path, copied);
    g_read = 0;
    return copied > 0;
}

bool PicturesTick(void)
{
    return (!g_read || UiTicks() - g_read > 300) && read_lists();
}

/* -----------------------------------------------------------------------
 * An icon set's icons
 * ----------------------------------------------------------------------- */
void DrawSetIcon(const char *dir, AppId id, int x, int y, int size)
{
    typedef struct { PicPath dir; int key; GdiIcon *ic; } Kept;
    static Kept kept[SETS_MAX * 6];                        /* (six icons are shown of each set) */
    static int n;
    int key = AppIconKey(id), i;
    GdiIcon *ic = NULL;
    if (dir && key >= 0) {
        for (i = 0; i < n; i++) if (kept[i].key == key && !strcmp(kept[i].dir, dir)) break;
        if (i == n && n < (int)(sizeof(kept) / sizeof(kept[0]))) {
            Kept *k = &kept[n++];
            snprintf(k->dir, sizeof(k->dir), "%s", dir);
            k->key = key;
            for (int png = 0; png < 2 && !k->ic; png++) {
                char name[64];
                PicPath p;
                snprintf(name, sizeof(name), "%s.%s", IconKeyName((IconKey)key), png ? "png" : "ico");
                UiPathJoin(p, sizeof(p), dir, name);
                k->ic = UiLoadFileIcon(p);
            }
        }
        if (i < n) ic = kept[i].ic;
    }
    if (!ic || !IconDraw(ic, x, y, size)) AppDrawBuiltinIcon(id, x, y, size);
}
