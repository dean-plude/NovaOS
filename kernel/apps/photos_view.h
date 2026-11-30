/* GDI-only Photos geometry and painter. */
#pragma once

#ifndef PHOTOS_RECT
#include "../gdi/gdi.h"
#define PHOTOS_RECT RECT
#endif
#include "../../include/nova_wm_photos.h"

#define PHOTOS_TOOLBAR 44
#define PHOTOS_STRIP 112
#define PHOTOS_TILE 132
#define PHOTOS_STRIP_CELL 104
#define PHOTOS_STRIP_STEP (PHOTOS_STRIP_CELL + 8)

static inline GdiRect PhotosGalleryButton(void) { return PHOTOS_RECT(10, 8, 120, 28); }
static inline GdiRect PhotosPrevButton(GdiRect c) { return PHOTOS_RECT(c.w - 84, 8, 34, 28); }
static inline GdiRect PhotosNextButton(GdiRect c) { return PHOTOS_RECT(c.w - 44, 8, 34, 28); }
static inline GdiRect PhotosGalleryArea(GdiRect c) { return PHOTOS_RECT(c.x, c.y + PHOTOS_TOOLBAR, c.w, c.h - PHOTOS_TOOLBAR); }
static inline int PhotosColumns(GdiRect c)
{
    int cols = (c.w - 16) / PHOTOS_TILE;
    return cols > 0 ? cols : 1;
}
static inline int PhotosGalleryRows(GdiRect area)
{
    int remaining = area.h - 16;
    return remaining > 0 ? 1 + (remaining - 1) / PHOTOS_TILE : 0;
}
static inline GdiRect PhotosTile(GdiRect area, int row, int col)
{
    return PHOTOS_RECT(area.x + 16 + col * PHOTOS_TILE, area.y + 16 + row * PHOTOS_TILE,
                PHOTOS_TILE - 12, PHOTOS_TILE - 12);
}
static inline GdiRect PhotosTileLabel(GdiRect tile)
{
    return PHOTOS_RECT(tile.x + 4, tile.y, PHOTOS_TILE - 20, PHOTOS_TILE);
}
static inline GdiRect PhotosImageArea(GdiRect c, bool strip)
{
    return PHOTOS_RECT(c.x, c.y + PHOTOS_TOOLBAR, c.w, c.h - PHOTOS_TOOLBAR - (strip ? PHOTOS_STRIP : 0));
}
static inline GdiRect PhotosStripArea(GdiRect c)
{
    return PHOTOS_RECT(c.x, c.y + c.h - PHOTOS_STRIP, c.w, PHOTOS_STRIP);
}

bool PhotosDimensionsFit(GdiRect client, bool strip);
size_t PhotosAssetBytes(const NovaWmPhotosPaint *snapshot, unsigned slot);

typedef const UINT32 *(*PhotosGetPixels)(void *context, unsigned slot);

/* All needed assets are resolved before the first draw. The callback must
 * return the private, immutable buffer for this snapshot and asset slot. */
bool PhotosPaintSnapshot(const NovaWmPhotosPaint *snapshot, uint64_t generation, GdiRect client,
                         PhotosGetPixels pixels, void *context);

void PhotosPaintToolbar(GdiRect client, const char *title, const char *info);
void PhotosPaintGalleryEmpty(GdiRect area);
void PhotosPaintTile(GdiRect tile);
void PhotosPaintTileLabel(GdiRect tile, const char *name);
void PhotosPaintChecker(GdiRect view);
void PhotosPaintImageError(GdiRect view, bool supported);
void PhotosPaintImage(GdiRect view, const UINT32 *pixels, int width, int height);
void PhotosPaintStrip(GdiRect strip);
void PhotosPaintStripCell(GdiRect strip, unsigned index, bool selected, const UINT32 *pixels,
                          const NovaWmPhotosImage *image);
