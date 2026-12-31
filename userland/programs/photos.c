/*
 * photos.exe — Photos: a viewer for icons (.ico, .cur) and PNG pictures
 *
 *   photos [FILE]
 *
 * Opened on a file it shows the picture; for an icon it also lists every
 * image in the file (size and colour depth) in a strip, and the selected
 * one is shown enlarged pixel for pixel.  Opened on its own it shows the
 * pictures in the user's Pictures.  Left/Right step through the pictures of
 * the file's folder.  What it shows goes to the debug log ("photos: ..."),
 * which the OS test reads (tests/selftest/core/183-photos.py).
 */
#include <novaui.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TB_H     44
#define STRIP_H  112
#define TILE     132
#define THUMB    72
#define FILE_CAP (64u * 1024u * 1024u)
#define KEEP     48           /* pictures kept decoded */

typedef struct {
    UiDirEntry f;
    GdiIcon   *ic;            /* the picture, once shown; NULL if not, or it is none */
    bool       tried;
    UINT32     used;
} Pic;

typedef struct {
    char   dir[UI_PATH_MAX];
    Pic   *pic;               /* the folder's pictures */
    int    n;
    int    cur;               /* the picture shown, or -1: gallery */
    int    sel;               /* selected image of an icon */
    int    top;               /* first gallery row */
    int    ticks;
    UINT32 clock;
} Photos;

static bool ends_ci(const char *s, const char *ext)
{
    size_t n = strlen(s), e = strlen(ext);
    if (n < e) return false;
    for (size_t i = 0; i < e; i++)
        if ((s[n - e + i] | 0x20) != (ext[i] | 0x20)) return false;
    return true;
}

static bool is_picture(const UiDirEntry *f)
{
    return !f->dir && (ends_ci(f->name, ".ico") || ends_ci(f->name, ".cur") || ends_ci(f->name, ".png"));
}

static bool same_name(const char *a, const char *b) { return strlen(a) == strlen(b) && ends_ci(a, b); }

/* -----------------------------------------------------------------------
 * The folder
 * ----------------------------------------------------------------------- */
static void drop(Pic *p)
{
    IconFree(p->ic);
    p->ic = NULL;
    p->tried = false;
}

/* Read the folder again, keeping what is decoded; true if it changed */
static bool reload(Photos *ph)
{
    UiDirEntry *e;
    int all = UiDirList(ph->dir, &e), n = 0;
    for (int i = 0; i < all; i++) if (is_picture(&e[i])) n++;
    Pic *pic = calloc((size_t)n + 1, sizeof(Pic));         /* (and room for add()'s) */
    if (!pic) { UiFree(e); return false; }
    bool changed = n != ph->n;
    for (int i = 0, k = 0; i < all; i++) {
        if (!is_picture(&e[i])) continue;
        Pic *p = &pic[k++];
        p->f = e[i];
        int j = 0;
        while (j < ph->n && !(same_name(ph->pic[j].f.name, p->f.name) && ph->pic[j].f.size == p->f.size &&
                              ph->pic[j].f.mtime == p->f.mtime)) j++;
        if (j == ph->n) { changed = true; continue; }
        p->ic = ph->pic[j].ic; p->tried = ph->pic[j].tried; p->used = ph->pic[j].used;
        ph->pic[j].ic = NULL;
        if (j != k - 1) changed = true;
    }
    UiFree(e);
    for (int i = 0; i < ph->n; i++) drop(&ph->pic[i]);
    free(ph->pic);
    ph->pic = pic;
    ph->n = n;
    return changed;
}

/* The picture's images; the least recently used are let go past KEEP */
static GdiIcon *image(Photos *ph, Pic *p)
{
    p->used = ++ph->clock;
    if (p->tried) return p->ic;
    int kept = 0, old = -1;
    for (int i = 0; i < ph->n; i++) {
        if (!ph->pic[i].ic) continue;
        kept++;
        if (old < 0 || ph->pic[i].used < ph->pic[old].used) old = i;
    }
    if (kept >= KEEP) drop(&ph->pic[old]);
    char path[UI_PATH_MAX];
    UINT32 len = 0;
    UiPathJoin(path, sizeof(path), ph->dir, p->f.name);
    void *d = UiFileLoad(path, FILE_CAP, &len);
    if (d) p->ic = ends_ci(p->f.name, ".png") ? IconFromPng(d, len) : IconLoad(d, len);
    UiFree(d);
    p->tried = true;
    return p->ic;
}

static GdiRect r_gallery_btn(void) { return RECT(10, 8, 120, 28); }
static GdiRect r_prev(GdiRect c)   { return RECT(c.w - 84, 8, 34, 28); }
static GdiRect r_next(GdiRect c)   { return RECT(c.w - 44, 8, 34, 28); }

/* Show picture @i, or the gallery (-1) */
static void show(WND *w, Photos *ph, int i)
{
    if (i < 0) reload(ph);
    ph->cur = i;
    ph->sel = -1;                               /* choose the largest on paint */
    char t[128];
    snprintf(t, sizeof(t), "%s - Photos", i >= 0 ? ph->pic[i].f.name : "Pictures");
    WmSetTitle(w, t);
    if (i < 0) { UiLog("photos: %d pictures in %s\n", ph->n, ph->dir); return; }
    GdiIcon *ic = image(ph, &ph->pic[i]);
    UiLog("photos: %s, %d images, %s\n", ph->pic[i].f.name, ic ? ic->n : 0,
          ic && IconDecode(ic, 0) ? "decoded" : "not a picture");
}

/* The next/previous picture in the folder, wrapping around */
static void step(WND *w, Photos *ph, int dir)
{
    if (ph->n >= 2) show(w, ph, (ph->cur + dir + ph->n) % ph->n);
}

/* The largest (then deepest) image of an icon */
static int largest(GdiIcon *ic)
{
    int best = 0;
    for (int i = 1; i < ic->n; i++) {
        IconImage *a = &ic->img[i], *b = &ic->img[best];
        if (a->w * a->h > b->w * b->h || (a->w * a->h == b->w * b->h && a->bpp > b->bpp)) best = i;
    }
    return best;
}

static void checker(GdiRect r)
{
    GdiFillRect(r, GDI_C(0x30, 0x30, 0x30));
    for (int y = 0; y < r.h; y += 8)
        for (int x = (y / 8) % 2 * 8; x < r.w; x += 16)
            GdiFillRect(RECT(r.x + x, r.y + y, x + 8 <= r.w ? 8 : r.w - x, y + 8 <= r.h ? 8 : r.h - y),
                        GDI_C(0x38, 0x38, 0x38));
}

static void arrow(GdiRect b, bool right)
{
    int cx = b.x + b.w / 2, cy = b.y + b.h / 2, d = right ? 1 : -1;
    GdiLine((GdiPoint){ (cx - 2 * d) * 16, (cy - 5) * 16 }, (GdiPoint){ (cx + 3 * d) * 16, cy * 16 }, 22, UI_TEXT);
    GdiLine((GdiPoint){ (cx + 3 * d) * 16, cy * 16 }, (GdiPoint){ (cx - 2 * d) * 16, (cy + 5) * 16 }, 22, UI_TEXT);
}

static void paint_gallery(Photos *ph, GdiRect c)
{
    GdiRect area = RECT(c.x, c.y + TB_H, c.w, c.h - TB_H);
    int cols = (area.w - 16) / TILE;
    if (cols < 1) cols = 1;
    GdiSetClip(area);
    for (int i = 0; i < ph->n; i++) {
        int row = i / cols, col = i % cols;
        if (row < ph->top) continue;
        int x = area.x + 16 + col * TILE, y = area.y + 16 + (row - ph->top) * TILE;
        if (y > area.y + area.h) continue;
        GdiRoundRect(RECT(x, y, TILE - 12, TILE - 12), 6, UI_CARD, GDI_TRANSPARENT);
        int px = x + (TILE - 12 - THUMB) / 2;
        if (!IconDraw(image(ph, &ph->pic[i]), px, y + 12, THUMB)) {      /* a blank page */
            GdiRoundRect(RECT(px + 14, y + 16, THUMB - 28, THUMB - 8), 4, GDI_C(0xFA, 0xFB, 0xFD), GDI_TRANSPARENT);
            GdiTextCenter(px, y + 12 + (THUMB - GDI_FONT_H) / 2, THUMB, "?", GDI_C(0x5A, 0x66, 0x78));
        }
        GdiSetClip(RECT(x + 4, y, TILE - 20, TILE));
        GdiTextCenter(x, y + THUMB + 22, TILE - 12, ph->pic[i].f.name, UI_TEXT2);
        GdiSetClip(area);
    }
    if (!ph->n) GdiTextCenter(area.x, area.y + 60, area.w, "No pictures or icons in this folder.", UI_TEXT3);
    GdiSetClip(c);
}

static void paint_file(Photos *ph, GdiRect c)
{
    GdiIcon *ic = image(ph, &ph->pic[ph->cur]);
    bool strip = ic && ic->n > 1;
    GdiRect view = RECT(c.x, c.y + TB_H, c.w, c.h - TB_H - (strip ? STRIP_H : 0));
    checker(view);
    if (!ic) {
        GdiTextCenter(view.x, view.y + view.h / 2 - 8, view.w, "This file is not a picture NovaOS can show.", UI_TEXT2);
        return;
    }
    if (ph->sel < 0 || ph->sel >= ic->n) ph->sel = largest(ic);

    /* The selected image: enlarged by a whole factor (pixel art stays
     * sharp) if it is small, else 1:1 or shrunk to fit */
    GdiRect box = RECT(view.x + 16, view.y + 16, view.w - 32, view.h - 32);
    if (IconDecode(ic, ph->sel)) {
        IconImage *im = &ic->img[ph->sel];
        int sc = GdiScale();
        int k = 1;
        while ((k + 1) * im->pw <= box.w * sc && (k + 1) * im->ph <= box.h * sc && (k + 1) * im->pw <= 256 * sc) k++;
        GdiSetClip(view);
        if (k > 1) {
            int wl = (k * im->pw + sc - 1) / sc, hl = (k * im->ph + sc - 1) / sc;
            GdiDrawImageZoom(box.x + (box.w - wl) / 2, box.y + (box.h - hl) / 2, im->px, im->pw, im->ph, k);
        } else {
            IconDrawFit(ic, ph->sel, box);
        }
        GdiSetClip(c);
    } else {
        GdiTextCenter(view.x, view.y + view.h / 2 - 8, view.w, "This image could not be decoded.", UI_TEXT2);
    }

    if (!strip) return;
    GdiRect sr = RECT(c.x, c.y + c.h - STRIP_H, c.w, STRIP_H);
    GdiFillRect(sr, UI_PANEL);
    GdiFillRect(RECT(sr.x, sr.y, sr.w, 1), UI_LINE);
    int cw = 104, x = sr.x + 12;
    GdiSetClip(sr);
    for (int i = 0; i < ic->n; i++, x += cw + 8) {
        IconImage *im = &ic->img[i];
        GdiRect cell = RECT(x, sr.y + 10, cw, STRIP_H - 20);
        GdiRoundRect(cell, 6, i == ph->sel ? UI_SELECT : UI_CARD, i == ph->sel ? UI_ACCENT : GDI_TRANSPARENT);
        IconDrawFit(ic, i, RECT(cell.x + 8, cell.y + 6, cell.w - 16, 48));
        char a[24], b[24];
        snprintf(a, sizeof(a), "%d x %d", im->pw ? im->pw : im->w, im->ph ? im->ph : im->h);
        snprintf(b, sizeof(b), "%d-bit%s", im->bpp, im->png ? " PNG" : "");
        GdiTextCenter(cell.x, cell.y + 56, cell.w, a, UI_TEXT);
        GdiTextCenter(cell.x, cell.y + 72, cell.w, im->bad ? "unreadable" : b, UI_TEXT3);
    }
    GdiSetClip(c);
}

static void ph_paint(WND *w)
{
    Photos *ph = w->user;
    GdiRect c = WmClientRect(w);

    GdiFillRect(RECT(c.x, c.y, c.w, TB_H), UI_PANEL);
    GdiFillRect(RECT(c.x, c.y + TB_H - 1, c.w, 1), UI_LINE);
    if (ph->cur >= 0) {
        const char *name = ph->pic[ph->cur].f.name;
        GdiRect g = r_gallery_btn();
        UiButton(RECT(c.x + g.x, c.y + g.y, g.w, g.h), "All pictures", false);
        GdiTextT(c.x + 146, c.y + 14, name, UI_TEXT);
        GdiIcon *ic = image(ph, &ph->pic[ph->cur]);
        char info[48];
        if (ic && ends_ci(name, ".png") && IconDecode(ic, 0))
            snprintf(info, sizeof(info), "PNG image  -  %d x %d", ic->img[0].pw, ic->img[0].ph);
        else if (ic)
            snprintf(info, sizeof(info), "%s  -  %d image%s", ends_ci(name, ".cur") ? "Cursor" : "Icon",
                      ic->n, ic->n == 1 ? "" : "s");
        else
            info[0] = '\0';
        GdiTextT(c.x + c.w - 100 - GdiTextW(info), c.y + 14, info, UI_TEXT2);
        GdiRect p = r_prev(c), n = r_next(c);
        UiButton(RECT(c.x + p.x, c.y + p.y, p.w, p.h), "", false);
        UiButton(RECT(c.x + n.x, c.y + n.y, n.w, n.h), "", false);
        arrow(RECT(c.x + p.x, c.y + p.y, p.w, p.h), false);
        arrow(RECT(c.x + n.x, c.y + n.y, n.w, n.h), true);
        paint_file(ph, c);
    } else {
        GdiTextT(c.x + 16, c.y + 14, ph->dir, UI_TEXT);
        GdiFillRect(RECT(c.x, c.y + TB_H, c.w, c.h - TB_H), UI_BG);
        paint_gallery(ph, c);
    }
}

static void ph_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    Photos *ph = w->user;
    GdiRect c = WmClientRect(w);
    if (msg != WM_MOUSE_DOWN && msg != WM_MOUSE_DBLCLK) return;

    if (ph->cur >= 0) {
        if (UiHit(r_gallery_btn(), x, y)) { show(w, ph, -1); return; }
        if (UiHit(r_prev(c), x, y)) { step(w, ph, -1); return; }
        if (UiHit(r_next(c), x, y)) { step(w, ph, 1); return; }
        GdiIcon *ic = image(ph, &ph->pic[ph->cur]);
        if (ic && ic->n > 1 && y >= c.h - STRIP_H) {
            int i = (x - 12) / (104 + 8);
            if (x >= 12 && i < ic->n && (x - 12) % (104 + 8) < 104) ph->sel = i;
        }
        return;
    }
    /* gallery: a click opens the picture */
    int cols = (c.w - 16) / TILE;
    if (cols < 1) cols = 1;
    if (x < 16 || y < TB_H + 16) return;
    int col = (x - 16) / TILE, row = (y - TB_H - 16) / TILE + ph->top;
    if (col >= cols || (x - 16) % TILE >= TILE - 12) return;
    int want = row * cols + col;
    if (want < ph->n) show(w, ph, want);
}

static void ph_key(WND *w, const KeyEvent *k)
{
    Photos *ph = w->user;
    if (!k->extended) {
        if (k->scancode == KEY_ESC && ph->cur >= 0) show(w, ph, -1);
        return;
    }
    if (ph->cur >= 0 && (k->scancode == KEY_LEFT || k->scancode == KEY_RIGHT)) {
        step(w, ph, k->scancode == KEY_RIGHT ? 1 : -1);
    } else if (ph->cur < 0 && k->scancode == KEY_DOWN) {
        int cols = (WmClientRect(w).w - 16) / TILE;
        if ((ph->top + 1) * (cols < 1 ? 1 : cols) < ph->n) ph->top++;
    } else if (ph->cur < 0 && k->scancode == KEY_UP && ph->top > 0) {
        ph->top--;
    }
}

/* The gallery follows its folder, looked at every two seconds */
static bool ph_tick(WND *w)
{
    Photos *ph = w->user;
    if (ph->cur >= 0 || ++ph->ticks < 20) return false;
    ph->ticks = 0;
    return reload(ph);
}

static void ph_close(WND *w)
{
    Photos *ph = w->user;
    for (int i = 0; i < ph->n; i++) drop(&ph->pic[i]);
    free(ph->pic);
    free(ph);
    w->user = NULL;
    UiLog("photos: closed\n");
}

/* The picture's place in its folder; a file by another kind of name is
 * tried as an icon, after them */
static int find(Photos *ph, const char *name)
{
    for (int i = 0; i < ph->n; i++) if (same_name(ph->pic[i].f.name, name)) return i;
    snprintf(ph->pic[ph->n].f.name, UI_NAME_MAX, "%s", name);
    return ph->n++;
}

int main(void)
{
    char file[UI_PATH_MAX];
    Photos *ph = calloc(1, sizeof(Photos));
    if (!ph) return 1;
    bool named = UiFileArg(file, sizeof(file));
    if (named) {                                /* its folder: "C:\dir", or "C:\" itself */
        const char *b = strrchr(file, '\\');
        int k = b ? (int)(b - file) : 0;
        snprintf(ph->dir, sizeof(ph->dir), "%.*s", k <= 2 ? k + 1 : k, file);
    } else if (!UiPictures(ph->dir, sizeof(ph->dir))) {
        snprintf(ph->dir, sizeof(ph->dir), "C:\\");
    }
    WND *w = WmOpen("Photos", 760, 540, UI_BG);
    if (!w) return 1;
    reload(ph);
    w->user     = ph;
    w->on_paint = ph_paint;
    w->on_mouse = ph_mouse;
    w->on_key   = ph_key;
    w->on_tick  = ph_tick;
    w->on_close = ph_close;
    show(w, ph, named && ph->pic ? find(ph, UiFileName(file)) : -1);
    WmShow(w);
    return WmRun();
}
