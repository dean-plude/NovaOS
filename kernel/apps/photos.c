/*
 * photos.c — Photos: a viewer for icons (.ico, .cur) and PNG pictures
 *
 * Opened on a file it shows the picture; for an icon it also lists every
 * image in the file (size and colour depth) in a strip, and the selected
 * one is shown enlarged pixel for pixel.  Opened on its own it shows the
 * pictures in C:\Pictures.  Left/Right step through the pictures of the
 * file's folder.
 */

#include "apps.h"
#include "photos_snapshot.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../ke/printf.h"

typedef struct {
    RamNode *dir;            /* the folder (gallery / stepping), referenced */
    RamNode *file;           /* the picture shown, or NULL: gallery; referenced */
    int      sel;            /* selected image of an icon */
    int      top;            /* first gallery row */
} Photos;

static bool ends_ci(const char *s, const char *ext)
{
    size_t n = strlen(s), e = strlen(ext);
    if (n < e) return false;
    for (size_t i = 0; i < e; i++)
        if ((s[n - e + i] | 0x20) != (ext[i] | 0x20)) return false;
    return true;
}

static bool is_picture(const RamNode *f)
{
    return f && !f->dir && (ends_ci(f->name, ".ico") || ends_ci(f->name, ".cur") || ends_ci(f->name, ".png"));
}

static void set_file(WND *w, Photos *ph, RamNode *f)
{
    if (f) { RamfsRef(f); RamfsLoad(f); }       /* (an image on another drive is read in) */
    RamfsUnref(ph->file);
    ph->file = f;
    ph->sel = -1;                               /* choose the largest on paint */
    char t[WM_TITLE_MAX];
    ksnprintf(t, sizeof(t), "%s - Photos", f ? f->name : "Pictures");
    WmSetTitle(w, t);
}

/* The next/previous picture in the folder, wrapping around */
static RamNode *step(Photos *ph, int dir)
{
    if (!ph->file || !ph->file->parent) return NULL;
    RamNode *list[128];
    int n = 0, cur = -1;
    for (RamNode *c = ph->file->parent->child; c && n < 128; c = c->next)
        if (is_picture(c)) {
            if (c == ph->file) cur = n;
            list[n++] = c;
        }
    if (n < 2 || cur < 0) return NULL;
    return list[(cur + dir + n) % n];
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

typedef struct {
    RamNode *next;
    int index, top, cols;
    GdiRect area;
} Gallery;

static Gallery open_gallery(const Photos *ph, GdiRect c)
{
    return (Gallery){ ph->dir ? ph->dir->child : NULL, 0, ph->top, PhotosColumns(c), PhotosGalleryArea(c) };
}

static RamNode *next_tile(Gallery *g, GdiRect *tile)
{
    while (g->next) {
        RamNode *node = g->next;
        g->next = node->next;
        if (!is_picture(node)) continue;
        int index = g->index++, row = index / g->cols - g->top;
        if (row < 0) continue;
        if (g->area.h < 16 || row > (g->area.h - 16) / PHOTOS_TILE) break;
        *tile = PhotosTile(g->area, row, index % g->cols);
        return node;
    }
    return NULL;
}

static void gallery_title(const Photos *ph, char *path)
{
    if (ph->dir) RamfsPath(ph->dir, path, RAMFS_PATH_MAX);
    else strcpy(path, "C:\\Pictures");
}

static void file_info(const RamNode *file, GdiIcon *ic, char *info, size_t bytes)
{
    if (ic && ends_ci(file->name, ".png") && IconDecode(ic, 0))
        ksnprintf(info, bytes, "PNG image  -  %d x %d", ic->img[0].pw, ic->img[0].ph);
    else if (ic)
        ksnprintf(info, bytes, "%s  -  %d image%s", ends_ci(file->name, ".cur") ? "Cursor" : "Icon",
                  ic->n, ic->n == 1 ? "" : "s");
    else
        info[0] = '\0';
}

static int selection(const Photos *ph, GdiIcon *ic)
{
    return ph->sel < 0 || ph->sel >= ic->n ? largest(ic) : ph->sel;
}

static const UINT32 *describe_image(GdiIcon *ic, int i, NovaWmPhotosImage *out)
{
    bool decoded = IconDecode(ic, i);
    const IconImage *im = &ic->img[i];
    out->width = decoded ? (uint32_t)im->pw : 0;
    out->height = decoded ? (uint32_t)im->ph : 0;
    ksnprintf(out->dimensions, sizeof(out->dimensions), "%d x %d", im->pw ? im->pw : im->w, im->ph ? im->ph : im->h);
    if (im->bad) strcpy(out->depth, "unreadable");
    else ksnprintf(out->depth, sizeof(out->depth), "%d-bit%s", im->bpp, im->png ? " PNG" : "");
    return decoded ? im->px : NULL;
}

static void paint_gallery(Photos *ph, GdiRect c)
{
    char path[RAMFS_PATH_MAX];
    gallery_title(ph, path);
    PhotosPaintToolbar(c, path, NULL);
    Gallery g = open_gallery(ph, c);
    GdiFillRect(g.area, UI_BG);
    GdiSetClip(g.area);
    GdiRect tile;
    RamNode *node;
    int thumb = NOVA_WM_PHOTOS_THUMB_SIDE;
    while ((node = next_tile(&g, &tile))) {
        PhotosPaintTile(tile);
        AppDrawNodeIcon(node, tile.x + (tile.w - thumb) / 2, tile.y + 12, thumb);
        GdiSetClip(PhotosTileLabel(tile));
        PhotosPaintTileLabel(tile, node->name);
        GdiSetClip(g.area);
    }
    if (!g.index) PhotosPaintGalleryEmpty(g.area);
    GdiSetClip(c);
}

static void paint_file(Photos *ph, GdiRect c)
{
    GdiIcon *ic = AppFileIcon(ph->file);
    char info[48];
    file_info(ph->file, ic, info, sizeof(info));
    PhotosPaintToolbar(c, ph->file->name, info);

    bool strip = ic && ic->n > 1;
    GdiRect view = PhotosImageArea(c, strip);
    PhotosPaintChecker(view);
    if (!ic) {
        PhotosPaintImageError(view, false);
        return;
    }
    ph->sel = selection(ph, ic);
    if (IconDecode(ic, ph->sel)) {
        const IconImage *im = &ic->img[ph->sel];
        GdiSetClip(view);
        PhotosPaintImage(view, im->px, im->pw, im->ph);
        GdiSetClip(c);
    } else {
        PhotosPaintImageError(view, true);
    }

    if (!strip) return;
    GdiRect area = PhotosStripArea(c);
    PhotosPaintStrip(area);
    GdiSetClip(area);
    for (int i = 0; i < ic->n; i++) {
        NovaWmPhotosImage image;
        const UINT32 *pixels = describe_image(ic, i, &image);
        PhotosPaintStripCell(area, (unsigned)i, i == ph->sel, pixels, &image);
    }
    GdiSetClip(c);
}

static void ph_paint(WND *w)
{
    Photos *ph = w->user;
    GdiRect c = WmClientRect(w);
    if (ph->file) paint_file(ph, c);
    else paint_gallery(ph, c);
}

_Static_assert(RAMFS_NAME_MAX == NOVA_WM_PHOTOS_TEXT_CAP, "Photos name capacity");
_Static_assert(RAMFS_PATH_MAX == NOVA_WM_PHOTOS_TEXT_CAP, "Photos path capacity");
_Static_assert(ICON_MAX_IMAGES == NOVA_WM_PHOTOS_MAX_IMAGES, "Photos icon image capacity");

bool PhotosIsWindow(const WND *w)
{
    return w && w->app == APP_PHOTOS && w->on_paint == ph_paint && w->user;
}

static bool ordinary_photos(const WND *w)
{
    return PhotosIsWindow(w) && !w->popup && !w->owner && !w->disabled;
}

static bool describe_gallery(const Photos *ph, GdiRect c, NovaWmPhotosPaint *out)
{
    out->mode = NOVA_WM_PHOTOS_GALLERY;
    gallery_title(ph, out->title);
    Gallery g = open_gallery(ph, c);
    GdiRect tile;
    RamNode *node;
    while ((node = next_tile(&g, &tile))) {
        if (out->gallery.tiles == NOVA_WM_PHOTOS_MAX_TILES || !PhotosGalleryLabelFits(tile, g.area))
            return false;
        NovaWmPhotosTile *entry = &out->gallery.tile[out->gallery.tiles++];
        strcpy(entry->name, node->name);
        AppDescribeNodeIcon(node, NOVA_WM_PHOTOS_THUMB_SIDE, out->scale, &entry->icon, NULL);
    }
    out->gallery.empty = !g.index;
    return true;
}

static bool describe_file(const Photos *ph, GdiIcon *ic, NovaWmPhotosPaint *out)
{
    out->mode = NOVA_WM_PHOTOS_FILE;
    strcpy(out->title, ph->file->name);
    file_info(ph->file, ic, out->file.info, sizeof(out->file.info));
    if (!ic) return true;
    if (ic->n <= 0 || ic->n > ICON_MAX_IMAGES) return false;
    out->file.images = (uint32_t)ic->n;
    out->file.selected = (uint32_t)selection(ph, ic);
    IconDecode(ic, out->file.selected);
    size_t total = 0;
    for (unsigned i = 0; i < out->file.images; i++) {
        if (!describe_image(ic, i, &out->file.image[i])) continue;
        size_t bytes = PhotosAssetBytes(out, i);
        if (!bytes || bytes > NOVA_WM_PHOTOS_MAX_SOURCE_BYTES - total) return false;
        total += bytes;
    }
    return true;
}

bool PhotosDescribePaint(const WND *w, uint64_t generation, uint32_t scale, NovaWmPhotosPaint *out)
{
    if (!ordinary_photos(w) || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    const Photos *ph = w->user;
    if ((ph->dir && RamfsDetached(ph->dir)) || (ph->file && RamfsDetached(ph->file))) return false;
    GdiRect c = WmClientRect(w);
    GdiIcon *ic = ph->file ? AppFileIcon(ph->file) : NULL;
    if (!PhotosDimensionsFit(c, ic && ic->n > 1)) return false;
    memset(out, 0, sizeof(*out));
    out->generation = generation;
    out->width = (uint32_t)c.w;
    out->height = (uint32_t)c.h;
    out->scale = scale;
    return ph->file ? describe_file(ph, ic, out) : describe_gallery(ph, c, out);
}

static bool asset_request_valid(const WND *w, const NovaWmPhotosPaint *s, unsigned slot, size_t bytes)
{
    if (!ordinary_photos(w) || !s || !bytes || bytes > NOVA_WM_PHOTOS_MAX_SOURCE_BYTES ||
        bytes != PhotosAssetBytes(s, slot) ||
        s->scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    return (uint32_t)c.w == s->width && (uint32_t)c.h == s->height;
}

static const UINT32 *file_asset(const Photos *ph, const NovaWmPhotosPaint *s, unsigned slot)
{
    if (!ph->file || strncmp(ph->file->name, s->title, sizeof(s->title))) return NULL;
    GdiIcon *ic = AppFileIcon(ph->file);
    if (!ic || slot >= (unsigned)ic->n || !IconDecode(ic, slot)) return NULL;
    const IconImage *im = &ic->img[slot];
    return (uint32_t)im->pw == s->file.image[slot].width && (uint32_t)im->ph == s->file.image[slot].height
         ? im->px : NULL;
}

static bool gallery_asset(const WND *w, const NovaWmPhotosPaint *s, unsigned slot, UINT32 *pixels)
{
    const Photos *ph = w->user;
    if (ph->file) return false;
    Gallery g = open_gallery(ph, WmClientRect(w));
    GdiRect tile;
    RamNode *node = NULL;
    for (unsigned i = 0; i <= slot; i++) {
        node = next_tile(&g, &tile);
        if (!node) return false;
    }
    if (strncmp(node->name, s->gallery.tile[slot].name, sizeof(s->gallery.tile[slot].name))) return false;
    NovaWmIconPaint icon;
    AppDescribeNodeIcon(node, NOVA_WM_PHOTOS_THUMB_SIDE, s->scale, &icon, pixels);
    return icon.kind == NOVA_WM_ICON_ARGB;
}

bool PhotosCopyAsset(const WND *w, const NovaWmPhotosPaint *s, unsigned slot, UINT32 *pixels, size_t bytes)
{
    if (!pixels || !asset_request_valid(w, s, slot, bytes)) return false;
    if (s->mode == NOVA_WM_PHOTOS_GALLERY) return gallery_asset(w, s, slot, pixels);
    const UINT32 *live = file_asset(w->user, s, slot);
    if (!live) return false;
    memcpy(pixels, live, bytes);
    return true;
}

bool PhotosAssetMatches(const WND *w, const NovaWmPhotosPaint *s, unsigned slot, const UINT32 *pixels, size_t bytes)
{
    if (!pixels || !asset_request_valid(w, s, slot, bytes)) return false;
    if (s->mode == NOVA_WM_PHOTOS_FILE) {
        const UINT32 *live = file_asset(w->user, s, slot);
        return live && !memcmp(live, pixels, bytes);
    }

    /* Only rendered gallery thumbnails need a comparison buffer. */
    UINT32 *scratch = kmalloc(bytes);
    if (!scratch) return false;
    bool same = gallery_asset(w, s, slot, scratch) && !memcmp(scratch, pixels, bytes);
    kfree(scratch);
    return same;
}

bool PhotosCommitPaint(WND *w, const NovaWmPhotosPaint *s)
{
    if (!ordinary_photos(w) || !s) return false;
    Photos *ph = w->user;
    if (s->mode == NOVA_WM_PHOTOS_GALLERY) return !ph->file;
    if (s->mode != NOVA_WM_PHOTOS_FILE || !ph->file || strncmp(ph->file->name, s->title, sizeof(s->title))) return false;
    GdiIcon *ic = AppFileIcon(ph->file);
    if (!ic) return !s->file.images;
    if ((uint32_t)ic->n != s->file.images || (uint32_t)selection(ph, ic) != s->file.selected) return false;
    ph->sel = (int)s->file.selected;
    return true;
}

static void ph_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    Photos *ph = w->user;
    GdiRect c = WmClientRect(w);
    if (msg != WM_MOUSE_DOWN && msg != WM_MOUSE_DBLCLK) return;

    if (ph->file) {
        if (UiHit(PhotosGalleryButton(), x, y)) { set_file(w, ph, NULL); return; }
        if (UiHit(PhotosPrevButton(c), x, y)) { RamNode *f = step(ph, -1); if (f) set_file(w, ph, f); return; }
        if (UiHit(PhotosNextButton(c), x, y)) { RamNode *f = step(ph, 1); if (f) set_file(w, ph, f); return; }
        GdiIcon *ic = AppFileIcon(ph->file);
        if (ic && ic->n > 1 && y >= c.h - PHOTOS_STRIP) {
            int i = (x - 12) / PHOTOS_STRIP_STEP;
            if (x >= 12 && i < ic->n && (x - 12) % PHOTOS_STRIP_STEP < PHOTOS_STRIP_CELL) ph->sel = i;
        }
        return;
    }
    /* gallery: a click opens the picture */
    int cols = PhotosColumns(c);
    if (x < 16 || y < PHOTOS_TOOLBAR + 16) return;
    int col = (x - 16) / PHOTOS_TILE, row = (y - PHOTOS_TOOLBAR - 16) / PHOTOS_TILE + ph->top;
    if (col >= cols || (x - 16) % PHOTOS_TILE >= PHOTOS_TILE - 12) return;
    int want = row * cols + col, i = 0;
    for (RamNode *f = ph->dir ? ph->dir->child : NULL; f; f = f->next) {
        if (!is_picture(f)) continue;
        if (i++ == want) { AppNoteRecentFile(f); set_file(w, ph, f); return; }
    }
}

static void ph_key(WND *w, const KeyEvent *k)
{
    Photos *ph = w->user;
    if (!k->extended) {
        if (k->scancode == KEY_ESC && ph->file) set_file(w, ph, NULL);
        return;
    }
    if (ph->file && (k->scancode == KEY_LEFT || k->scancode == KEY_RIGHT)) {
        RamNode *f = step(ph, k->scancode == KEY_RIGHT ? 1 : -1);
        if (f) set_file(w, ph, f);
    } else if (!ph->file && k->scancode == KEY_DOWN) {
        ph->top++;
    } else if (!ph->file && k->scancode == KEY_UP && ph->top > 0) {
        ph->top--;
    }
}

static void ph_close(WND *w)
{
    Photos *ph = w->user;
    RamfsUnref(ph->file);
    RamfsUnref(ph->dir);
    kfree(ph);
    w->user = NULL;
}

void PhotosOpen(RamNode *file)
{
    Photos *ph = kzalloc(sizeof(Photos));
    if (!ph) return;
    WND *w = AppCreateWindow(APP_PHOTOS, "Photos", 760, 540, UI_BG);
    if (!w) { kfree(ph); return; }
    w->user     = ph;
    w->on_paint = ph_paint;
    w->on_mouse = ph_mouse;
    w->on_key   = ph_key;
    w->on_close = ph_close;
    ph->dir = file && file->parent ? file->parent : RamfsResolve(NULL, "\\Pictures");
    if (ph->dir) RamfsRef(ph->dir);
    set_file(w, ph, file);
}
