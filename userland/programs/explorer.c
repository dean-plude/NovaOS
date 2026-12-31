/*
 * explorer.exe — File Explorer
 *
 *   explorer [FOLDER]
 *
 * A command bar (back, up, a clickable breadcrumb path, + Folder / + File),
 * a sidebar of common folders and the drives, and a details list with each
 * file's icon (.ico files, program icons, PNG thumbnails).  Double-click (or
 * Enter) opens a folder, or has the desktop open a file by its type (Photos,
 * the program itself, else Notepad).
 *
 * This PC (no folder: e->dir is "") lists the drives, C: and every mounted
 * volume, with their free space and size.
 *
 * The list has a vertical scroll bar when its rows don't fit and a
 * horizontal one when the window is narrower than its columns need; the
 * sidebar has one when its places and drives don't fit (UiScroll, the
 * apps' version of user32's scroll bars).  Its view goes to the debug log
 * whenever it changes ("[EXPLORER] ..."), which the OS test reads
 * (tests/selftest/graphics/300-explorer-scroll.py).
 */
#include <novaui.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TB_H     48          /* command bar */
#define SIDE_W   184
#define HDR_H    28          /* column header */
#define ROW_H    28
#define STATUS_H 26
#define HIST_MAX 16

#define CRUMB_MAX 12
#define SIDE_ROW 32
#define COLS_W   250         /* the Size and Type columns, at the right */
#define LIST_MIN_W (48 + 200 + COLS_W)   /* narrower than this, the list scrolls sideways */
#define WHEEL_ROWS 3         /* rows a wheel notch scrolls (Windows' default) */
#define PREVIEW_W 220

#define ICONS_KEPT 96        /* files whose own icon is kept decoded */

typedef struct {
    UiDirEntry f;            /* (a drive: its name and size, f.dir set) */
    GdiIcon *ic;             /* its own icon, once shown; NULL if not, or it has none */
    bool     tried;
    UINT32   used;
    int      items;          /* a folder's, once previewed (-1: not yet) */
} Row;

typedef struct {
    char     dir[UI_PATH_MAX];   /* "": This PC */
    Row     *row;            /* what it holds */
    int      n;
    void    *watch;          /* the folder's changes */
    UiDrive  drv[26];        /* C: first */
    int      ndrv;
    int      ticks;
    UINT32   clock;
    int      sel;            /* selected row, -1 = none */
    UiScroll vbar;           /* the list: rows (pos: the first row shown) */
    UiScroll hbar;           /* the list: pixels across */
    UiScroll sbar;           /* the sidebar: pixels down */
    int      logged[9];      /* the view last written to the log */
    char     back[HIST_MAX][UI_PATH_MAX];
    int      back_n;
    /* breadcrumb segments as last drawn (client-relative), for clicks */
    GdiRect  crumb_r[CRUMB_MAX];
    char     crumb_dir[CRUMB_MAX][UI_PATH_MAX];   /* "": This PC */
    int      ncrumb;
    char     status[UI_NAME_MAX + 16];   /* the last copy/paste, in the status bar */
} Explorer;

static const struct { const char *label; const char *path; Glyph glyph; } g_places[] = {
    { "This PC",   "",              GL_PC },
    { "Documents", "C:\\Documents", GL_DOCUMENTS },
    { "Downloads", "C:\\Downloads", GL_DOWNLOADS },
    { "Pictures",  "C:\\Pictures",  GL_PICTURES },
    { "Personal",  "C:\\Personal",  GL_PERSON },
    { "Projects",  "C:\\Projects",  GL_CODE },
    { "Windows",   "C:\\Windows",   GL_WINDOWS },
};
#define N_PLACES ((int)(sizeof(g_places) / sizeof(g_places[0])))

/* -----------------------------------------------------------------------
 * Layout (client-relative)
 * ----------------------------------------------------------------------- */
static GdiRect r_back(void)       { return RECT(8, 8, 32, 32); }
static GdiRect r_up(void)         { return RECT(42, 8, 32, 32); }
static GdiRect r_newdir(GdiRect c)  { return RECT(c.w - 196, 8, 92, 32); }
static GdiRect r_newfile(GdiRect c) { return RECT(c.w - 98, 8, 88, 32); }
static GdiRect r_copy(GdiRect c)    { return RECT(c.w - 372, 8, 84, 32); }
static GdiRect r_paste(GdiRect c)   { return RECT(c.w - 284, 8, 84, 32); }
static GdiRect r_crumbs(GdiRect c)  { return RECT(84, 8, c.w - 84 - 382, 32); }
static int preview_width(GdiRect c)
{
    return UiAurora() && c.w >= SIDE_W + LIST_MIN_W + PREVIEW_W && c.h >= 400 ? PREVIEW_W : 0;
}
static GdiRect r_list(GdiRect c) { return RECT(SIDE_W, TB_H + HDR_H, c.w - SIDE_W - preview_width(c), c.h - TB_H - HDR_H - STATUS_H); }
static GdiRect r_side(GdiRect c) { return RECT(0, TB_H, SIDE_W - 1, c.h - TB_H); }
static GdiRect r_preview(GdiRect c) { return RECT(c.w - PREVIEW_W, TB_H, PREVIEW_W, c.h - TB_H - STATUS_H); }
static GdiRect r_preview_open(GdiRect c) { return RECT(c.w - PREVIEW_W + 16, c.h - STATUS_H - 48, 76, 32); }
static GdiRect r_preview_copy(GdiRect c) { return RECT(c.w - PREVIEW_W + 100, c.h - STATUS_H - 48, 104, 32); }

/* -----------------------------------------------------------------------
 * The folder and the drives
 * ----------------------------------------------------------------------- */
static bool same(const char *a, const char *b) { return strlen(a) == strlen(b) && FileHasExt(a, b); }   /* case-insensitive */
static bool is_root(const char *dir) { return strlen(dir) <= 3; }          /* "C:\\" */

/* "USB DRIVE (E:)" */
static void drive_name(const Explorer *e, char letter, char *buf, int cap)
{
    const char *label = "";
    for (int i = 0; i < e->ndrv; i++) if (e->drv[i].letter == letter) label = e->drv[i].label;
    snprintf(buf, (size_t)cap, "%s (%c:)", *label ? label : "Local Disk", letter);
}

/* The folder @dir is in; "" (This PC) for a drive's root */
static void parent_of(const char *dir, char *out)
{
    snprintf(out, UI_PATH_MAX, "%s", is_root(dir) ? "" : dir);
    char *b = strrchr(out, '\\');
    if (b) b[b - out == 2 ? 1 : 0] = '\0';                /* ("C:\\") */
}

static void row_path(const Explorer *e, const Row *f, char *out)
{
    if (e->dir[0]) UiPathJoin(out, UI_PATH_MAX, e->dir, f->f.name);
    else           snprintf(out, UI_PATH_MAX, "%s", f->f.name);
}

static Row *row_at(const Explorer *e, int idx) { return idx >= 0 && idx < e->n ? &e->row[idx] : NULL; }

static int find(const Explorer *e, const char *name)
{
    for (int i = 0; i < e->n; i++) if (same(e->row[i].f.name, name)) return i;
    return -1;
}

static void drop_rows(Explorer *e)
{
    for (int i = 0; i < e->n; i++) IconFree(e->row[i].ic);
    free(e->row);
    e->row = NULL;
    e->n = 0;
}

/* Read the folder (or the drives) again: the icons of what did not change
 * are kept, and so is the selection, by name.  False: it is not there */
static bool reload(Explorer *e)
{
    UiDirEntry *list = NULL;
    e->ndrv = UiDrives(e->drv, 26);
    int n = e->dir[0] ? UiDirList(e->dir, &list) : e->ndrv;
    Row *rows = n > 0 ? calloc((size_t)n, sizeof(Row)) : NULL;
    if (n < 0 || (n && !rows)) { UiFree(list); return false; }
    char was[UI_NAME_MAX] = "";
    Row *s = row_at(e, e->sel);
    if (s) memcpy(was, s->f.name, sizeof(was));
    for (int i = 0; i < n; i++) {
        Row *f = &rows[i];
        f->items = -1;
        if (e->dir[0]) f->f = list[i];
        else { f->f.dir = true; snprintf(f->f.name, sizeof(f->f.name), "%c:\\", e->drv[i].letter); }
        /* (the order rarely changes: the old row is at the same place or near it) */
        for (int k = 0; k < e->n; k++) {
            Row *o = &e->row[(i + k) % e->n];
            if (strcmp(o->f.name, f->f.name)) continue;
            if (o->f.size == f->f.size && o->f.mtime == f->f.mtime) {
                f->ic = o->ic; f->tried = o->tried; f->used = o->used;
                o->ic = NULL;
            }
            break;
        }
    }
    UiFree(list);
    int sel = e->sel;
    drop_rows(e);
    e->row = rows;
    e->n = n;
    e->sel = was[0] ? find(e, was) : -1;
    if (e->sel < 0 && sel >= 0) e->sel = sel < n ? sel : n - 1;
    return true;
}

/* The file's own icon, read the first time it shows; those not shown for
 * the longest are let go past ICONS_KEPT */
static GdiIcon *own_icon(Explorer *e, Row *f)
{
    f->used = ++e->clock;
    if (f->tried || f->f.dir) return f->ic;
    f->tried = true;
    switch (FileTypeOf(f->f.name)) {
    case FT_ICON: case FT_CURSOR: case FT_PNG: case FT_EXE: case FT_DLL: break;
    default: return NULL;
    }
    int kept = 0;
    Row *old = NULL;
    for (int i = 0; i < e->n; i++) {
        if (!e->row[i].ic) continue;
        kept++;
        if (!old || e->row[i].used < old->used) old = &e->row[i];
    }
    if (kept >= ICONS_KEPT) { IconFree(old->ic); old->ic = NULL; old->tried = false; }
    char path[UI_PATH_MAX];
    row_path(e, f, path);
    f->ic = UiLoadFileIcon(path);
    if (!f->ic && FileTypeOf(f->f.name) == FT_EXE && strlen(path) + 1 < sizeof(path)) {
        strcpy(path + strlen(path) - 4, ".ico");           /* NAME.ico beside it */
        f->ic = UiLoadFileIcon(path);
    }
    return f->ic;
}

/* -----------------------------------------------------------------------
 * Scrolling
 * ----------------------------------------------------------------------- */
typedef struct {
    GdiRect list;            /* the rows' view, less the scroll bars (client-relative) */
    int     vis;             /* whole rows in it */
    int     cw;              /* the columns' width (wider than the view: scrolls sideways) */
    int     n;               /* rows */
} Layout;

/* The view for client @c, with the bars' ranges set: each bar is shown
 * when its content doesn't fit, which takes room from the other way */
static Layout layout(Explorer *e, GdiRect c)
{
    Layout L;
    GdiRect lr = r_list(c);
    L.n = e->n;
    bool vb = false, hb = false;
    for (int pass = 0; pass < 2; pass++) {
        hb = LIST_MIN_W > lr.w - (vb ? UI_SB_W : 0);
        vb = L.n > (lr.h - (hb ? UI_SB_W : 0)) / ROW_H;
    }
    L.list = RECT(lr.x, lr.y, lr.w - (vb ? UI_SB_W : 0), lr.h - (hb ? UI_SB_W : 0));
    L.vis = L.list.h / ROW_H < 1 ? 1 : L.list.h / ROW_H;
    L.cw = L.list.w > LIST_MIN_W ? L.list.w : LIST_MIN_W;
    e->vbar.vert = true;
    e->vbar.line = 1;
    UiScrollSet(&e->vbar, L.n, L.vis);
    e->hbar.line = 20;
    UiScrollSet(&e->hbar, L.cw, L.list.w);

    int nd = e->ndrv > 1 ? e->ndrv - 1 : 0;       /* (C: has the places) */
    e->sbar.vert = true;
    e->sbar.line = SIDE_ROW;
    UiScrollSet(&e->sbar, 8 + N_PLACES * SIDE_ROW + (nd ? 8 + nd * SIDE_ROW : 0) + 8, r_side(c).h);
    return L;
}

static void ensure_visible(Explorer *e, const Layout *L)
{
    if (e->sel < 0) return;
    if (e->sel < e->vbar.pos) UiScrollTo(&e->vbar, e->sel);
    if (e->sel >= e->vbar.pos + L->vis) UiScrollTo(&e->vbar, e->sel - L->vis + 1);
}

/* One line in the serial log when the view changes (what the self-test
 * reads): the folder, the rows shown, the bars and where they are */
static void log_view(WND *w, Explorer *e, const Layout *L)
{
    if (e->vbar.held != UI_SB_NONE || e->hbar.held != UI_SB_NONE || e->sbar.held != UI_SB_NONE) return;
    GdiRect c = { 0 };
    WmClientOrigin(w, &c.x, &c.y);
    UINT32 h = 0;
    for (const char *p = e->dir; *p; p++) h = h * 31 + (unsigned char)*p;
    int now[9] = { (int)h, e->vbar.pos, L->n, e->hbar.pos, UiScrollNeeded(&e->vbar),
                   UiScrollNeeded(&e->hbar), UiScrollNeeded(&e->sbar), c.x + L->list.x, c.y + L->list.y };
    if (!memcmp(now, e->logged, sizeof(now))) return;
    memcpy(e->logged, now, sizeof(now));
    int last = e->vbar.pos + L->vis < L->n ? e->vbar.pos + L->vis : L->n;
    UiLog("[EXPLORER] %s: rows %d-%d of %d, scrolled %d px; bars:%s%s%s; list %d,%d %dx%d\n", e->dir[0] ? e->dir : "This PC",
            L->n ? e->vbar.pos + 1 : 0, last, L->n, e->hbar.pos,
            UiScrollNeeded(&e->vbar) ? " vertical" : "", UiScrollNeeded(&e->hbar) ? " horizontal" : "",
            UiScrollNeeded(&e->sbar) ? " sidebar" : "",
            c.x + L->list.x, c.y + L->list.y, L->list.w, L->list.h);
}

/* -----------------------------------------------------------------------
 * Navigation
 * ----------------------------------------------------------------------- */
static void set_dir(WND *w, Explorer *e, const char *dir)
{
    snprintf(e->dir, sizeof(e->dir), "%s", dir);
    drop_rows(e);
    e->sel = -1;
    if (!reload(e)) { e->dir[0] = '\0'; reload(e); }       /* (its drive was unplugged, or it was deleted) */
    UiWatchEnd(e->watch);
    e->watch = e->dir[0] ? UiWatch(e->dir) : NULL;
    e->sel = e->n ? 0 : -1;
    e->vbar.pos = e->hbar.pos = 0;
    e->status[0] = 0;
    char dn[80], t[128];
    if (e->dir[0]) drive_name(e, e->dir[0], dn, sizeof(dn));
    snprintf(t, sizeof(t), "%s - File Explorer", !e->dir[0] ? "This PC" : is_root(e->dir) ? dn : UiFileName(e->dir));
    WmSetTitle(w, t);
}

/* To folder @dir, or This PC when it is "" */
static void navigate(WND *w, Explorer *e, const char *dir)
{
    char to[UI_PATH_MAX];                     /* (@dir may be in what set_dir clears) */
    snprintf(to, sizeof(to), "%s", dir);
    if (same(to, e->dir) || (to[0] && !UiFileExists(to))) return;
    if (e->back_n == HIST_MAX) {
        memmove(e->back, e->back + 1, sizeof(e->back[0]) * (HIST_MAX - 1));
        e->back_n--;
    }
    memcpy(e->back[e->back_n++], e->dir, sizeof(e->dir));
    set_dir(w, e, to);
}

static void go_back(WND *w, Explorer *e)
{
    if (e->back_n) set_dir(w, e, e->back[--e->back_n]);
}

static void go_up(WND *w, Explorer *e)
{
    char up[UI_PATH_MAX];
    if (!e->dir[0]) return;
    parent_of(e->dir, up);
    navigate(w, e, up);
}

static void open_sel(WND *w, Explorer *e)
{
    Row *f = row_at(e, e->sel);
    if (!f) return;
    char path[UI_PATH_MAX];
    row_path(e, f, path);
    if (f->f.dir) navigate(w, e, path);
    else if (!UiOpen(path)) snprintf(e->status, sizeof(e->status), "Could not open \"%s\"", f->f.name);
}

/* The folder again after a change of ours, with @name selected and in view */
static void changed(WND *w, Explorer *e, const char *name)
{
    reload(e);
    int i = name ? find(e, name) : -1;
    if (i >= 0) e->sel = i;
    Layout L = layout(e, WmClientRect(w));
    ensure_visible(e, &L);
}

static void make_new(WND *w, Explorer *e, bool dir)
{
    char name[UI_NAME_MAX], path[UI_PATH_MAX];
    const char *base = dir ? "New folder" : "New Text Document", *ext = dir ? "" : ".txt";
    if (!e->dir[0]) return;
    for (int i = 1; i < 100; i++) {
        if (i == 1) snprintf(name, sizeof(name), "%s%s", base, ext);
        else        snprintf(name, sizeof(name), "%s (%d)%s", base, i, ext);
        UiPathJoin(path, sizeof(path), e->dir, name);
        if (!UiFileExists(path)) break;
    }
    if (dir ? UiMakeDir(path) : UiFileWrite(path, "", 0)) changed(w, e, name);
    else snprintf(e->status, sizeof(e->status), "Could not make \"%s\" here", name);
}

/* -----------------------------------------------------------------------
 * Copy and paste (the system clipboard: CF_HDROP, which programs read too)
 * ----------------------------------------------------------------------- */
static void clip_copy(Explorer *e, bool cut)
{
    Row *f = e->dir[0] ? row_at(e, e->sel) : NULL;
    if (!f) return;
    char path[UI_PATH_MAX];
    row_path(e, f, path);
    UiClipSetFile(path, cut);
    snprintf(e->status, sizeof(e->status), "%s \"%s\"", cut ? "Cut" : "Copied", f->f.name);
}

/* @out: the path of "name", "name - Copy.ext", "name - Copy (2).ext"...,
 * the first that is free in @dir; false if none is */
static bool free_path(const char *dir, const char *name, char *out)
{
    UiPathJoin(out, UI_PATH_MAX, dir, name);
    if (!UiFileExists(out)) return true;
    const char *dot = strrchr(name, '.');
    int stem = dot && dot != name ? (int)(dot - name) : (int)strlen(name);
    for (int i = 1; i < 100; i++) {
        char n[UI_NAME_MAX];
        if (i == 1) snprintf(n, sizeof(n), "%.*s - Copy%s", stem, name, name + stem);
        else snprintf(n, sizeof(n), "%.*s - Copy (%d)%s", stem, name, i, name + stem);
        UiPathJoin(out, UI_PATH_MAX, dir, n);
        if (!UiFileExists(out)) return true;
    }
    return false;
}

/* @dir is @path or in it */
static bool inside(const char *dir, const char *path)
{
    size_t n = strlen(path);
    char head[UI_PATH_MAX];
    snprintf(head, sizeof(head), "%.*s", (int)n, dir);
    return strlen(dir) >= n && same(head, path) && (!dir[n] || dir[n] == '\\');
}

static void clip_paste(WND *w, Explorer *e)
{
    if (!e->dir[0]) return;
    int n, done = 0, failed = 0;
    bool move;
    char (*from)[UI_PATH_MAX] = UiClipGetFiles(&n, &move), to[UI_PATH_MAX], last[UI_PATH_MAX] = "";
    for (int i = 0; from && i < n; i++) {
        char in[UI_PATH_MAX];
        parent_of(from[i], in);
        if (move && same(in, e->dir)) { done++; continue; }    /* (there already) */
        bool ok = UiFileExists(from[i]) && !inside(e->dir, from[i]) && free_path(e->dir, UiFileName(from[i]), to) &&
                  (move ? UiMove(from[i], to) : UiCopy(from[i], to));
        if (ok) { done++; memcpy(last, to, sizeof(last)); } else failed++;
    }
    UiFree(from);
    if (move && done) UiClipClear();                /* moved files are not there to paste again */
    changed(w, e, last[0] ? UiFileName(last) : NULL);
    if (!done && !failed) snprintf(e->status, sizeof(e->status), "Nothing to paste");
    else snprintf(e->status, sizeof(e->status), "%s %d item%s%s", move ? "Moved" : "Pasted", done,
                  done == 1 ? "" : "s", failed ? " (some failed)" : "");
}

/* -----------------------------------------------------------------------
 * Drawing
 * ----------------------------------------------------------------------- */
/* A command-bar button: a glyph, and a label if there is one */
static void cmd_button(GdiRect r, Glyph g, const char *label, bool enabled)
{
    GdiColor fg = enabled ? UI_TEXT : UI_TEXT3;
    if (label) {
        GdiRoundRect(r, 6, UI_CARD, GDI_TRANSPARENT);
        GdiRoundBorderAlpha(r, 6, GDI_WHITE, 18);
        AppDrawGlyph(g, r.x + 10, r.y + (r.h - 14) / 2, 14, fg);
        GdiTextT(r.x + 30, r.y + (r.h - GDI_FONT_H) / 2, label, fg);
    } else {
        AppDrawGlyph(g, r.x + (r.w - 16) / 2, r.y + (r.h - 16) / 2, 16, fg);
    }
}

/* This PC > Local Disk (C:) > Documents > ...: each part navigates; when
 * the path is too long the leading parts collapse to "..." */
static void draw_crumbs(Explorer *e, GdiRect bar, GdiRect c)
{
    GdiRoundRect(bar, 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundBorderAlpha(bar, 6, GDI_WHITE, 18);
    static char dir[CRUMB_MAX][UI_PATH_MAX], drive_label[80];
    const char *label[CRUMB_MAX];
    int n = 0;
    label[n] = "This PC";
    dir[n++][0] = '\0';
    if (e->dir[0]) {
        drive_name(e, e->dir[0], drive_label, sizeof(drive_label));
        label[n] = drive_label;
        snprintf(dir[n++], UI_PATH_MAX, "%.3s", e->dir);
        /* each folder on the way, the last ones if there are too many */
        int deep = 0;
        for (const char *p = e->dir + 3; *p; p++) if (p[1] == '\\' || !p[1]) deep++;
        int skip = deep > CRUMB_MAX - 2 ? deep - (CRUMB_MAX - 2) : 0;
        for (const char *p = e->dir + 3; *p; p++) {
            if (p[1] != '\\' && p[1]) continue;
            if (skip) { skip--; continue; }
            snprintf(dir[n], UI_PATH_MAX, "%.*s", (int)(p + 1 - e->dir), e->dir);
            label[n] = UiFileName(dir[n]);
            n++;
        }
    }

    int chev = 18, avail = bar.w - 20;
    int first = 0;
    for (;;) {                                  /* drop leading parts until it fits */
        int wsum = first ? GdiTextW("...") + chev : 0;
        for (int i = first; i < n; i++) wsum += GdiTextW(label[i]) + (i + 1 < n ? chev : 0);
        if (wsum <= avail || first >= n - 1) break;
        first++;
    }
    GdiSetClip(RECT(bar.x + 4, bar.y, bar.w - 8, bar.h));
    int x = bar.x + 10, ty = bar.y + (bar.h - GDI_FONT_H) / 2;
    e->ncrumb = 0;
    if (first) {
        GdiTextT(x, ty, "...", UI_TEXT2);
        x += GdiTextW("...");
        AppDrawGlyph(GL_CHEVRON, x + 4, bar.y + (bar.h - 10) / 2, 10, UI_TEXT3);
        x += chev;
    }
    for (int i = first; i < n; i++) {
        int tw = GdiTextW(label[i]);
        GdiTextT(x, ty, label[i], i == n - 1 ? UI_TEXT : UI_TEXT2);
        if (e->ncrumb < CRUMB_MAX) {
            e->crumb_r[e->ncrumb] = RECT(x - 4 - c.x, bar.y - c.y, tw + 8, bar.h);
            memcpy(e->crumb_dir[e->ncrumb++], dir[i], UI_PATH_MAX);
        }
        x += tw;
        if (i + 1 < n) {
            AppDrawGlyph(GL_CHEVRON, x + 4, bar.y + (bar.h - 10) / 2, 10, UI_TEXT3);
            x += chev;
        }
    }
    GdiSetClip(c);
}

/* The icon of a row: the folder (special ones show their purpose), the
 * file's own icon, a program tile, or a document */
static FolderKind folder_kind(const Explorer *e, const char *name)
{
    static const struct { const char *name; FolderKind k; } known[] = {
        { "Documents", FOLDER_DOCUMENTS }, { "Downloads", FOLDER_DOWNLOADS },
        { "Pictures", FOLDER_PICTURES }, { "Projects", FOLDER_PROJECTS },
    };
    for (size_t i = 0; same(e->dir, "C:\\") && i < sizeof(known) / sizeof(known[0]); i++)
        if (same(name, known[i].name)) return known[i].k;
    return FOLDER_PLAIN;
}

static void row_icon(Explorer *e, Row *f, int x, int y)
{
    if (f->f.dir)                               AppDrawFolderKindIcon(folder_kind(e, f->f.name), x, y, 20);
    else if (IconDraw(own_icon(e, f), x, y, 20)) { /* its own icon */ }
    else if (FileTypeOf(f->f.name) == FT_EXE)   AppDrawProgramTile(f->f.name, x, y, 20);
    else                                        AppDrawFileIcon(x, y, 20);
}

static GdiRect off(GdiRect r, GdiRect c) { return RECT(r.x + c.x, r.y + c.y, r.w, r.h); }

/* -----------------------------------------------------------------------
 * The preview of the selection
 * ----------------------------------------------------------------------- */
static void preview_text(int x, int y, int width, const char *text, bool bold)
{
    char label[UI_NAME_MAX + 4];
    snprintf(label, UI_NAME_MAX, "%s", text);
    int (*measure)(const char *) = bold ? GdiTextBoldW : GdiTextW;
    if (measure(label) > width) {
        int n = (int)strlen(label);
        while (n && measure(label) + GdiTextW("...") > width) label[--n] = '\0';
        strcat(label, "...");
    }
    if (bold) GdiTextBold(x, y, label, UI_TEXT);
    else GdiTextT(x, y, label, UI_TEXT2);
}

static void draw_preview(Explorer *e, GdiRect c)
{
    GdiRect pane = off(r_preview(c), c);
    GdiSetClip(pane);
    GdiAlphaFill(pane, GDI_C(23, 28, 44), 135);
    GdiAlphaFill(RECT(pane.x, pane.y, 1, pane.h), GDI_WHITE, 30);
    int x = pane.x + 16, y = pane.y + 18, width = pane.w - 32;
    GdiTextBold(x, y, "Preview", UI_TEXT);
    Row *file = row_at(e, e->sel);
    if (!file) {
        AppDrawGlyph(GL_FILE, x + (width - 48) / 2, y + 56, 48, UI_TEXT3);
        GdiTextCenter(x, y + 134, width, "Select an item", UI_TEXT2);
        GdiTextCenter(x, y + 154, width, "to see its details.", UI_TEXT3);
        GdiSetClip(c);
        return;
    }
    GdiRect image = RECT(x, y + 34, width, 126);
    GdiRoundAlpha(image, 10, GDI_WHITE, 12);
    GdiIcon *icon = own_icon(e, file);
    if (!IconDrawFit(icon, 0, image)) {
        if (file->f.dir) AppDrawFolderKindIcon(folder_kind(e, file->f.name), x + (width - 72) / 2, image.y + 26, 72);
        else AppDrawFileIcon(x + (width - 64) / 2, image.y + 30, 64);
    }
    char drive[80];
    if (!e->dir[0]) drive_name(e, file->f.name[0], drive, sizeof(drive));
    preview_text(x, y + 174, width, e->dir[0] ? file->f.name : drive, true);
    preview_text(x, y + 198, width, file->f.dir ? "Folder" : FileTypeText(file->f.name, false), false);
    char size[32];
    if (file->f.dir && file->items < 0) {
        char path[UI_PATH_MAX];
        UiDirEntry *in;
        row_path(e, file, path);
        file->items = UiDirList(path, &in);
        if (file->items < 0) file->items = 0;
        UiFree(in);
    }
    if (file->f.dir) snprintf(size, sizeof(size), "%d items", file->items);
    else AppFormatSize(file->f.size, size, sizeof(size));
    GdiTextT(x, y + 220, size, UI_TEXT2);
    if (icon && icon->n && icon->img[0].png && icon->img[0].px) {
        char dimensions[40];
        snprintf(dimensions, sizeof(dimensions), "%d x %d pixels", icon->img[0].pw, icon->img[0].ph);
        GdiTextT(x, y + 242, dimensions, UI_TEXT2);
    }
    /* Native operations, not the prototype's simulated share toast. */
    UiButton(off(r_preview_open(c), c), "Open", true);
    UiButton(off(r_preview_copy(c), c), "Copy path", false);
    GdiSetClip(c);
}

/* Return true only for a preview command; list and toolbar clicks keep
 * their existing routes. Called on release, like the command bar. */
static bool preview_action(WND *w, Explorer *e, GdiRect c, int x, int y)
{
    if (!preview_width(c)) return false;
    if (UiHit(r_preview_open(c), x, y)) { open_sel(w, e); return true; }
    if (!UiHit(r_preview_copy(c), x, y)) return false;
    Row *f = row_at(e, e->sel);
    if (f) {
        char path[UI_PATH_MAX];
        row_path(e, f, path);
        UiClipSetText(path, (UINT32)strlen(path));
        snprintf(e->status, sizeof(e->status), "Path copied");
    }
    return true;
}

static void exp_paint(WND *w)
{
    Explorer *e = w->user;
    GdiRect c = WmClientRect(w);

    /* Command bar */
    if (UiAurora()) {
        GdiAlphaFill(c, GDI_C(12, 15, 24), 90);
        GdiAlphaFill(RECT(c.x, c.y, c.w, TB_H), GDI_C(23, 28, 44), 160);
    } else GdiFillRect(RECT(c.x, c.y, c.w, TB_H), UI_PANEL);
    GdiFillRect(RECT(c.x, c.y + TB_H - 1, c.w, 1), UI_LINE);
    cmd_button(off(r_back(), c), GL_BACK, NULL, e->back_n > 0);
    cmd_button(off(r_up(), c), GL_UP, NULL, e->dir[0] != 0);
    draw_crumbs(e, off(r_crumbs(c), c), c);
    cmd_button(off(r_copy(c), c), GL_FILE, "Copy", e->dir[0] && e->sel >= 0);
    cmd_button(off(r_paste(c), c), GL_FILE, "Paste", e->dir[0] && UiClipHolds());
    cmd_button(off(r_newdir(c), c), GL_PLUS, "Folder", e->dir[0] != 0);
    cmd_button(off(r_newfile(c), c), GL_PLUS, "File", e->dir[0] != 0);

    Layout L = layout(e, c);

    /* Sidebar: places with line glyphs, divided from the list; it scrolls
     * when they and the drives don't fit */
    GdiRect sv = off(r_side(c), c);
    int sw = SIDE_W - (UiScrollNeeded(&e->sbar) ? UI_SB_W : 0);   /* its items' room */
    if (UiAurora()) GdiAlphaFill(RECT(c.x, c.y + TB_H, SIDE_W, c.h - TB_H), GDI_C(13, 17, 30), 150);
    else GdiFillRect(RECT(c.x, c.y + TB_H, SIDE_W, c.h - TB_H), UI_PANEL);
    GdiFillRect(RECT(c.x + SIDE_W - 1, c.y + TB_H, 1, c.h - TB_H), UI_LINE);
    GdiSetClip(sv);
    int sy = c.y + TB_H - e->sbar.pos;
    for (int i = 0; i < N_PLACES; i++) {
        int y = sy + 8 + i * SIDE_ROW;
        bool here = same(e->dir, g_places[i].path);
        if (here) {
            GdiRoundRect(RECT(c.x + 6, y, sw - 13, 30), 4, UI_HOVER, GDI_TRANSPARENT);
            GdiRoundRect(RECT(c.x + 6, y + 8, 3, 14), 1, UI_ACCENT, GDI_TRANSPARENT);
        }
        AppDrawGlyph(g_places[i].glyph, c.x + 18, y + 7, 16, here ? UI_TEXT : UI_TEXT2);
        GdiTextT(c.x + 44, y + 7, g_places[i].label, here ? UI_TEXT : UI_TEXT2);
    }
    /* Then the other drives (NTFS volumes, USB sticks) */
    int nd = e->ndrv > 1 ? e->ndrv - 1 : 0;
    if (nd) GdiFillRect(RECT(c.x + 14, sy + 8 + N_PLACES * SIDE_ROW + 3, sw - 28, 1), UI_LINE);
    for (int i = 0; i < nd; i++) {
        int y = sy + 16 + (N_PLACES + i) * SIDE_ROW;
        char letter = e->drv[i + 1].letter;
        bool here = is_root(e->dir) && e->dir[0] == letter;
        if (here) {
            GdiRoundRect(RECT(c.x + 6, y, sw - 13, 30), 4, UI_HOVER, GDI_TRANSPARENT);
            GdiRoundRect(RECT(c.x + 6, y + 8, 3, 14), 1, UI_ACCENT, GDI_TRANSPARENT);
        }
        char dn[80];
        drive_name(e, letter, dn, sizeof(dn));
        AppDrawGlyph(GL_PC, c.x + 18, y + 7, 16, here ? UI_TEXT : UI_TEXT2);
        GdiSetClip(RECT(c.x + 44, y > sv.y ? y : sv.y, sw - 52, 30 - (y > sv.y ? 0 : sv.y - y)));
        GdiTextT(c.x + 44, y + 7, dn, here ? UI_TEXT : UI_TEXT2);
        GdiSetClip(sv);
    }
    GdiSetClip(c);
    UiScrollDraw(&e->sbar, RECT(SIDE_W - 1 - UI_SB_W, TB_H, UI_SB_W, r_side(c).h), c);

    /* Column header: it scrolls sideways with the rows */
    GdiRect lr = off(L.list, c);
    int lx = lr.x - e->hbar.pos;                    /* the columns' left edge */
    int size_x = lx + L.cw - COLS_W, type_x = lx + L.cw - COLS_W + 100;
    int name_w = size_x - 12 - lr.x;                /* the Name column's room, from the view's edge */
    if (name_w < 0) name_w = 0;
    GdiSetClip(RECT(lr.x, c.y + TB_H, lr.w, HDR_H));
    GdiTextT(lx + 48, c.y + TB_H + 6, "Name", UI_TEXT2);
    GdiTextT(size_x, c.y + TB_H + 6, e->dir[0] ? "Size" : "Free space", UI_TEXT2);
    GdiTextT(type_x, c.y + TB_H + 6, e->dir[0] ? "Type" : "Total size", UI_TEXT2);
    GdiSetClip(c);
    GdiFillRect(RECT(c.x + SIDE_W, c.y + TB_H + HDR_H - 1, c.w - SIDE_W, 1), UI_LINE);

    /* Rows: the whole ones in view and the part of the next */
    GdiSetClip(lr);
    int top = e->vbar.pos;
    for (int idx = top; idx < e->n && idx <= top + L.vis; idx++) {
        Row *f = &e->row[idx];
        int y = lr.y + (idx - top) * ROW_H;
        if (idx == e->sel)
            GdiRoundRect(RECT(lx + 6, y + 1, L.cw - 12, ROW_H - 2), 4,
                         w->active ? UI_SELECT : UI_HOVER, GDI_TRANSPARENT);
        char dn[80], a[24] = "", b[24];
        if (!e->dir[0]) {                           /* This PC: the drives */
            AppDrawGlyph(GL_PC, lx + 20, y + 6, 16, UI_TEXT);
            drive_name(e, e->drv[idx].letter, dn, sizeof(dn));
            AppFormatSize(e->drv[idx].free, a, sizeof(a));
            AppFormatSize(e->drv[idx].total, b, sizeof(b));
        } else {
            row_icon(e, f, lx + 18, y + 4);
            if (!f->f.dir) AppFormatSize(f->f.size, a, sizeof(a));
        }
        GdiSetClip(RECT(lr.x, lr.y, name_w, lr.h));
        GdiTextT(lx + 48, y + 6, e->dir[0] ? f->f.name : dn, UI_TEXT);
        GdiSetClip(lr);
        GdiTextT(size_x, y + 6, a, UI_TEXT2);
        GdiTextT(type_x, y + 6, e->dir[0] ? FileTypeText(f->f.name, f->f.dir) : b, UI_TEXT2);
    }
    int n = e->n;
    if (!n) GdiTextCenter(lr.x, lr.y + 40, lr.w, "This folder is empty.", UI_TEXT3);
    GdiSetClip(c);

    /* The list's scroll bars, and the corner between them */
    GdiRect full = r_list(c);
    UiScrollDraw(&e->vbar, RECT(full.x + full.w - UI_SB_W, full.y, UI_SB_W, L.list.h), c);
    UiScrollDraw(&e->hbar, RECT(full.x, full.y + full.h - UI_SB_W, L.list.w, UI_SB_W), c);
    if (UiScrollNeeded(&e->vbar) && UiScrollNeeded(&e->hbar))
        GdiFillRect(RECT(c.x + full.x + L.list.w, c.y + full.y + L.list.h, UI_SB_W, UI_SB_W), UI_PANEL);

    if (preview_width(c)) draw_preview(e, c);

    /* Status bar */
    GdiFillRect(RECT(c.x + SIDE_W, c.y + c.h - STATUS_H, c.w - SIDE_W, STATUS_H), UI_PANEL);
    GdiFillRect(RECT(c.x + SIDE_W, c.y + c.h - STATUS_H, c.w - SIDE_W, 1), UI_LINE);
    char st[48];
    snprintf(st, sizeof(st), "%d item%s", n, n == 1 ? "" : "s");
    GdiTextT(c.x + SIDE_W + 12, c.y + c.h - STATUS_H + 5, st, UI_TEXT2);
    if (e->status[0]) GdiTextT(c.x + SIDE_W + 110, c.y + c.h - STATUS_H + 5, e->status, UI_TEXT3);
    log_view(w, e, &L);
}

/* -----------------------------------------------------------------------
 * Input
 * ----------------------------------------------------------------------- */
static void exp_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    Explorer *e = w->user;
    GdiRect c = WmClientRect(w);
    Layout L = layout(e, c);

    /* the scroll bars first: a press on one, and its drag until release */
    UiScroll *bars[3] = { &e->vbar, &e->hbar, &e->sbar };
    for (int i = 0; i < 3; i++)
        if (UiScrollMouse(bars[i], msg, x, y)) return;

    if (msg == WM_MOUSE_WHEEL || msg == WM_MOUSE_HWHEEL) {
        int d = WmWheelDelta();                    /* + = away from the user (up), or right */
        if (msg == WM_MOUSE_HWHEEL)    UiScrollTo(&e->hbar, e->hbar.pos + d * e->hbar.line * 2);
        else if (x < SIDE_W)           UiScrollTo(&e->sbar, e->sbar.pos - d * WHEEL_ROWS * SIDE_ROW);
        else if (UiScrollNeeded(&e->vbar) || !UiScrollNeeded(&e->hbar))
                                       UiScrollTo(&e->vbar, e->vbar.pos - d * WHEEL_ROWS);
        else                           UiScrollTo(&e->hbar, e->hbar.pos - d * e->hbar.line * 2);
        return;
    }

    if (msg == WM_MOUSE_UP) {
        if (preview_action(w, e, c, x, y)) return;
        if (UiHit(r_back(), x, y))        go_back(w, e);
        else if (UiHit(r_up(), x, y))     go_up(w, e);
        else if (UiHit(r_copy(c), x, y))    clip_copy(e, false);
        else if (UiHit(r_paste(c), x, y))   clip_paste(w, e);
        else if (UiHit(r_newdir(c), x, y))  make_new(w, e, true);
        else if (UiHit(r_newfile(c), x, y)) make_new(w, e, false);
        else
            for (int i = 0; i < e->ncrumb; i++)
                if (UiHit(e->crumb_r[i], x, y)) { navigate(w, e, e->crumb_dir[i]); break; }
        return;
    }
    if (msg != WM_MOUSE_DOWN && msg != WM_MOUSE_DBLCLK) return;

    if (x < SIDE_W && y >= TB_H) {                 /* sidebar */
        int sy = y + e->sbar.pos;                   /* in its content */
        int i = (sy - TB_H - 8) / SIDE_ROW;
        if (sy - TB_H - 8 >= 0 && i < N_PLACES) {
            navigate(w, e, g_places[i].path);
            return;
        }
        int nd = e->ndrv > 1 ? e->ndrv - 1 : 0;
        int k = (sy - TB_H - 16) / SIDE_ROW - N_PLACES;
        if (sy - TB_H - 16 >= 0 && k >= 0 && k < nd) navigate(w, e, (char[]){ e->drv[k + 1].letter, ':', '\\', 0 });
        return;
    }
    if (UiHit(L.list, x, y)) {
        int idx = e->vbar.pos + (y - L.list.y) / ROW_H;
        if (idx < L.n) {
            e->sel = idx;
            ensure_visible(e, &L);                  /* (the part-shown row at the bottom) */
            if (msg == WM_MOUSE_DBLCLK) open_sel(w, e);
        } else {
            e->sel = -1;
        }
    }
}

/* A held scroll bar arrow or trough repeats; and the view follows what
 * changes in the folder, and the drives, looked at once a second */
static bool exp_tick(WND *w)
{
    Explorer *e = w->user;
    bool moved = UiScrollTick(&e->vbar);
    moved = UiScrollTick(&e->hbar) || moved;
    moved = UiScrollTick(&e->sbar) || moved;
    if (UiWatchChanged(e->watch)) {
        if (!reload(e)) set_dir(w, e, "");          /* (its drive was unplugged) */
        return true;
    }
    if (++e->ticks < 10) return moved;
    e->ticks = 0;
    if (e->dir[0] && !UiFileExists(e->dir)) { e->back_n = 0; set_dir(w, e, ""); return true; }
    UiDrive now[26];
    int n = UiDrives(now, 26);
    bool same_drives = n == e->ndrv;
    for (int i = 0; i < n && same_drives; i++)
        same_drives = now[i].letter == e->drv[i].letter && !strcmp(now[i].label, e->drv[i].label) &&
                      (e->dir[0] || (now[i].free >> 20 == e->drv[i].free >> 20 && now[i].total == e->drv[i].total));
    if (same_drives) return moved;
    reload(e);
    return true;
}

static void exp_key(WND *w, const KeyEvent *k)
{
    Explorer *e = w->user;
    Layout L = layout(e, WmClientRect(w));
    int n = L.n;
    if (k->ctrl && (k->ch == 'c' || k->ch == 'C')) { clip_copy(e, false); return; }
    if (k->ctrl && (k->ch == 'x' || k->ch == 'X')) { clip_copy(e, true); return; }
    if (k->ctrl && (k->ch == 'v' || k->ch == 'V')) { clip_paste(w, e); return; }
    if (k->ctrl && (k->ch == 'a' || k->ch == 'A')) return;
    if (k->extended) {
        int top = e->vbar.pos, bottom = top + L.vis - 1;
        if (k->scancode == KEY_UP   && e->sel > 0)     e->sel--;
        if (k->scancode == KEY_DOWN && e->sel < n - 1) e->sel++;
        if (k->scancode == KEY_HOME && n) e->sel = 0;
        if (k->scancode == KEY_END  && n) e->sel = n - 1;
        /* Page Down: to the last row in view, then a page on (and Page Up
         * the same way up), as a Windows list view does */
        if (k->scancode == KEY_PGDN && n)
            e->sel = e->sel < bottom ? bottom : e->sel + L.vis - 1;
        if (k->scancode == KEY_PGUP && n)
            e->sel = e->sel > top ? top : e->sel - (L.vis - 1);
        if (e->sel >= n) e->sel = n - 1;
        if (e->sel < 0 && n && (k->scancode == KEY_PGUP || k->scancode == KEY_PGDN)) e->sel = 0;
        if (k->scancode == KEY_LEFT)  UiScrollTo(&e->hbar, e->hbar.pos - e->hbar.line);
        if (k->scancode == KEY_RIGHT) UiScrollTo(&e->hbar, e->hbar.pos + e->hbar.line);
        if (k->scancode == KEY_DELETE && e->dir[0] && row_at(e, e->sel)) {
            Row *f = row_at(e, e->sel);
            char path[UI_PATH_MAX], name[UI_NAME_MAX];
            row_path(e, f, path);
            memcpy(name, f->f.name, sizeof(name));
            if (UiDelete(path)) changed(w, e, NULL);
            else snprintf(e->status, sizeof(e->status), "Could not delete \"%s\"", name);
            L = layout(e, WmClientRect(w));
        }
        if (k->scancode != KEY_LEFT && k->scancode != KEY_RIGHT) ensure_visible(e, &L);
        return;
    }
    if (k->ch == '\n')      open_sel(w, e);
    else if (k->ch == '\b') go_up(w, e);
}

static void exp_close(WND *w)
{
    Explorer *e = w->user;
    UiWatchEnd(e->watch);
    drop_rows(e);
    free(e);
    w->user = NULL;
}

int main(void)
{
    char dir[UI_PATH_MAX];
    Explorer *e = calloc(1, sizeof(Explorer));
    if (!e) return 1;
    WND *w = WmOpen("File Explorer", UiAurora() ? 1080 : 820, UiAurora() ? 560 : 500, UI_BG);
    if (!w) return 1;
    w->user     = e;
    w->glass    = true;
    w->on_paint = exp_paint;
    w->on_mouse = exp_mouse;
    w->on_key   = exp_key;
    w->on_close = exp_close;
    w->on_tick  = exp_tick;
    set_dir(w, e, UiFileArg(dir, sizeof(dir)) && !same(dir, "C:\\") ? dir : "");   /* (C: itself opens This PC) */
    WmShow(w);
    return WmRun();
}
