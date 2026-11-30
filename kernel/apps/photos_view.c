#include "photos_view.h"
#include "icon_view.h"
#include "ui_button.h"
#include "../gdi/image_view.h"

#define THUMB ((int)NOVA_WM_PHOTOS_THUMB_SIDE)

static GdiRect intersect(GdiRect a, GdiRect b)
{
    int x = a.x > b.x ? a.x : b.x, y = a.y > b.y ? a.y : b.y;
    int right = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    int bottom = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    return RECT(x, y, right > x ? right - x : 0, bottom > y ? bottom - y : 0);
}

bool PhotosDimensionsFit(GdiRect c, bool strip)
{
    return c.w > 32 && c.w <= 32768 && c.h <= 32768 &&
           c.h > PHOTOS_TOOLBAR + (strip ? PHOTOS_STRIP : 0) + 32;
}

bool PhotosGalleryLabelFits(GdiRect tile, GdiRect area)
{
    GdiRect label = PhotosTileLabel(tile);
    return label.x + label.w <= area.x + area.w && label.y + label.h <= area.y + area.h;
}

static void arrow(GdiRect b, bool right)
{
    int cx = b.x + b.w / 2, cy = b.y + b.h / 2, d = right ? 1 : -1;
    GdiLine((GdiPoint){ (cx - 2 * d) * 16, (cy - 5) * 16 }, (GdiPoint){ (cx + 3 * d) * 16, cy * 16 }, 22, UI_TEXT);
    GdiLine((GdiPoint){ (cx + 3 * d) * 16, cy * 16 }, (GdiPoint){ (cx - 2 * d) * 16, (cy + 5) * 16 }, 22, UI_TEXT);
}

static GdiRect at(GdiRect c, GdiRect r)
{
    return RECT(c.x + r.x, c.y + r.y, r.w, r.h);
}

void PhotosPaintToolbar(GdiRect c, const char *title, const char *info)
{
    GdiFillRect(RECT(c.x, c.y, c.w, PHOTOS_TOOLBAR), UI_PANEL);
    GdiFillRect(RECT(c.x, c.y + PHOTOS_TOOLBAR - 1, c.w, 1), UI_LINE);
    if (!info) {
        GdiTextT(c.x + 16, c.y + 14, title, UI_TEXT);
        return;
    }
    UiPaintButton(at(c, PhotosGalleryButton()), "All pictures", false);
    GdiTextT(c.x + 146, c.y + 14, title, UI_TEXT);
    GdiTextT(c.x + c.w - 100 - GdiTextW(info), c.y + 14, info, UI_TEXT2);
    GdiRect p = at(c, PhotosPrevButton(c)), n = at(c, PhotosNextButton(c));
    UiPaintButton(p, "", false);
    UiPaintButton(n, "", false);
    arrow(p, false);
    arrow(n, true);
}

void PhotosPaintGalleryEmpty(GdiRect area)
{
    GdiTextCenter(area.x, area.y + 60, area.w, "No pictures or icons in C:\\Pictures.", UI_TEXT3);
}

void PhotosPaintTile(GdiRect tile)
{
    GdiRoundRect(tile, 6, UI_CARD, GDI_TRANSPARENT);
}

void PhotosPaintTileLabel(GdiRect tile, const char *name)
{
    GdiTextCenter(tile.x, tile.y + THUMB + 22, tile.w, name, UI_TEXT2);
}

void PhotosPaintChecker(GdiRect r)
{
    GdiFillRect(r, GDI_C(0x30, 0x30, 0x30));
    for (int y = 0; y < r.h; y += 8)
        for (int x = (y / 8) % 2 * 8; x < r.w; x += 16)
            GdiFillRect(RECT(r.x + x, r.y + y, x + 8 <= r.w ? 8 : r.w - x, y + 8 <= r.h ? 8 : r.h - y),
                        GDI_C(0x38, 0x38, 0x38));
}

void PhotosPaintImageError(GdiRect view, bool supported)
{
    const char *message = supported ? "This image could not be decoded." : "This file is not a picture NovaOS can show.";
    GdiTextCenter(view.x, view.y + view.h / 2 - 8, view.w, message, UI_TEXT2);
}

void PhotosPaintImage(GdiRect view, const UINT32 *pixels, int width, int height)
{
    GdiRect box = RECT(view.x + 16, view.y + 16, view.w - 32, view.h - 32);
    int scale = GdiScale();
    int zoom = 1;
    while ((zoom + 1) * width <= box.w * scale && (zoom + 1) * height <= box.h * scale &&
           (zoom + 1) * width <= 256 * scale) zoom++;
    if (zoom > 1) {
        int w = (zoom * width + scale - 1) / scale, h = (zoom * height + scale - 1) / scale;
        GdiDrawImageZoom(box.x + (box.w - w) / 2, box.y + (box.h - h) / 2, pixels, width, height, zoom);
    } else {
        GdiPaintImageFit(box, pixels, width, height);
    }
}

void PhotosPaintStrip(GdiRect strip)
{
    GdiFillRect(strip, UI_PANEL);
    GdiFillRect(RECT(strip.x, strip.y, strip.w, 1), UI_LINE);
}

void PhotosPaintStripCell(GdiRect strip, unsigned index, bool selected, const UINT32 *pixels,
                          const NovaWmPhotosImage *image)
{
    GdiRect cell = RECT(strip.x + 12 + (int)index * PHOTOS_STRIP_STEP, strip.y + 10,
                        PHOTOS_STRIP_CELL, PHOTOS_STRIP - 20);
    GdiRoundRect(cell, 6, selected ? UI_SELECT : UI_CARD, selected ? UI_ACCENT : GDI_TRANSPARENT);
    if (pixels)
        GdiPaintImageFit(RECT(cell.x + 8, cell.y + 6, cell.w - 16, 48), pixels, image->width, image->height);
    GdiTextCenter(cell.x, cell.y + 56, cell.w, image->dimensions, UI_TEXT);
    GdiTextCenter(cell.x, cell.y + 72, cell.w, image->depth, UI_TEXT3);
}

static bool terminated(const char *s, size_t bytes)
{
    for (size_t i = 0; i < bytes; i++) if (!s[i]) return true;
    return false;
}

static bool icon_valid(const NovaWmIconPaint *icon)
{
    if (!terminated(icon->label, sizeof(icon->label))) return false;
    switch (icon->kind) {
    case NOVA_WM_ICON_ARGB:
    case NOVA_WM_ICON_PROGRAM:
    case NOVA_WM_ICON_FILE:
        return true;
    case NOVA_WM_ICON_APP:
        return icon->app_id < APP_COUNT;
    case NOVA_WM_ICON_FOLDER:
        return icon->app_id <= FOLDER_PROJECTS;
    default:
        return false;
    }
}

size_t PhotosAssetBytes(const NovaWmPhotosPaint *s, unsigned slot)
{
    if (!s || (s->scale != 1 && s->scale != 2)) return 0;
    if (s->mode == NOVA_WM_PHOTOS_GALLERY && slot < NOVA_WM_PHOTOS_MAX_TILES && slot < s->gallery.tiles &&
        s->gallery.tile[slot].icon.kind == NOVA_WM_ICON_ARGB) {
        size_t side = THUMB * s->scale;
        return side * side * sizeof(UINT32);
    }
    if (s->mode == NOVA_WM_PHOTOS_FILE && slot < NOVA_WM_PHOTOS_MAX_IMAGES && slot < s->file.images) {
        const NovaWmPhotosImage *im = &s->file.image[slot];
        if (im->width <= NOVA_WM_PHOTOS_MAX_SOURCE_SIDE && im->height <= NOVA_WM_PHOTOS_MAX_SOURCE_SIDE)
            return (size_t)im->width * im->height * sizeof(UINT32);
    }
    return 0;
}

static void paint_gallery(const NovaWmPhotosPaint *s, GdiRect c, GdiRect clip, const UINT32 *const *assets)
{
    GdiRect area = PhotosGalleryArea(c);
    int cols = PhotosColumns(c);
    PhotosPaintToolbar(c, s->title, NULL);
    GdiFillRect(area, UI_BG);
    GdiSetClip(intersect(area, clip));
    for (unsigned i = 0; i < s->gallery.tiles; i++) {
        GdiRect tile = PhotosTile(area, (int)i / cols, (int)i % cols);
        const NovaWmPhotosTile *entry = &s->gallery.tile[i];
        PhotosPaintTile(tile);
        AppPaintIcon(&entry->icon, assets[i], tile.x + (tile.w - THUMB) / 2, tile.y + 12, THUMB);
        GdiSetClip(intersect(PhotosTileLabel(tile), clip));
        PhotosPaintTileLabel(tile, entry->name);
        GdiSetClip(intersect(area, clip));
    }
    if (s->gallery.empty) PhotosPaintGalleryEmpty(area);
}

static void paint_file(const NovaWmPhotosPaint *s, GdiRect c, GdiRect clip, const UINT32 *const *assets)
{
    bool strip = s->file.images > 1;
    GdiRect view = PhotosImageArea(c, strip);
    PhotosPaintToolbar(c, s->title, s->file.info);
    PhotosPaintChecker(view);
    const NovaWmPhotosImage *selected = &s->file.image[s->file.selected];
    if (assets[s->file.selected]) {
        GdiSetClip(intersect(view, clip));
        PhotosPaintImage(view, assets[s->file.selected], selected->width, selected->height);
        GdiSetClip(clip);
    } else {
        PhotosPaintImageError(view, s->file.images != 0);
    }
    if (strip) {
        GdiRect area = PhotosStripArea(c);
        PhotosPaintStrip(area);
        GdiSetClip(intersect(area, clip));
        for (unsigned i = 0; i < s->file.images; i++)
            PhotosPaintStripCell(area, i, i == s->file.selected, assets[i], &s->file.image[i]);
    }
}

bool PhotosPaintSnapshot(const NovaWmPhotosPaint *s, uint64_t generation, GdiRect c,
                         PhotosGetPixels pixels, void *context)
{
    if (!s || !generation || s->generation != generation || s->scale != (uint32_t)GdiScale() ||
        (s->scale != 1 && s->scale != 2) || s->width != (uint32_t)c.w || s->height != (uint32_t)c.h ||
        !PhotosDimensionsFit(c, s->mode == NOVA_WM_PHOTOS_FILE && s->file.images > 1) ||
        !terminated(s->title, sizeof(s->title)))
        return false;
    unsigned count;
    if (s->mode == NOVA_WM_PHOTOS_GALLERY) {
        count = s->gallery.tiles;
        if (count > NOVA_WM_PHOTOS_MAX_TILES || s->gallery.empty > 1 || (count && s->gallery.empty))
            return false;
        int cols = PhotosColumns(c);
        GdiRect area = PhotosGalleryArea(c);
        for (unsigned i = 0; i < count; i++) {
            const NovaWmPhotosTile *tile = &s->gallery.tile[i];
            if (!PhotosGalleryLabelFits(PhotosTile(area, (int)i / cols, (int)i % cols), area) ||
                !terminated(tile->name, sizeof(tile->name)) || !icon_valid(&tile->icon))
                return false;
        }
    } else if (s->mode == NOVA_WM_PHOTOS_FILE) {
        count = s->file.images;
        if (count > NOVA_WM_PHOTOS_MAX_IMAGES || s->file.selected >= (count ? count : 1) ||
            !terminated(s->file.info, sizeof(s->file.info)))
            return false;
        for (unsigned i = 0; i < count; i++) {
            const NovaWmPhotosImage *im = &s->file.image[i];
            if (((im->width || im->height) && !PhotosAssetBytes(s, i)) ||
                !terminated(im->dimensions, sizeof(im->dimensions)) || !terminated(im->depth, sizeof(im->depth)))
                return false;
        }
    } else {
        return false;
    }

    const UINT32 *assets[NOVA_WM_PHOTOS_MAX_TILES] = {0};
    size_t total = 0;
    for (unsigned i = 0; i < count; i++) {
        size_t bytes = PhotosAssetBytes(s, i);
        if (!bytes) continue;
        if (bytes > NOVA_WM_PHOTOS_MAX_SOURCE_BYTES - total || !pixels || !(assets[i] = pixels(context, i)))
            return false;
        total += bytes;
    }
    GdiRect saved = GdiClipRect(), clip = intersect(saved, c);
    GdiSetClip(clip);
    if (s->mode == NOVA_WM_PHOTOS_GALLERY) paint_gallery(s, c, clip, assets);
    else paint_file(s, c, clip, assets);
    GdiSetClip(saved);
    return true;
}
