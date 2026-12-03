/* Shared wallpaper-only painting, with no filesystem or cache dependency. */
#pragma once

#include "../gdi/gdi.h"
#include "../../include/nova_wm_wallpaper.h"

const char *WallpaperThemeName(unsigned theme);
/* The existing native cover operation is also used by image thumbnails. */
void WallpaperPaintCover(GdiRect r, const UINT32 *pixels, int width, int height);
void WallpaperPaintTheme(unsigned theme, GdiRect r, const UINT32 *pixels, int width, int height);

/* Replay a single monitor or preview from a complete private source image. */
bool WallpaperPaintSnapshot(const NovaWmWallpaperPaint *paint, GdiRect r,
                            const UINT32 *pixels, size_t bytes);

/* Paint the tiny dock over the wallpaper of a theme card. */
void WallpaperPaintPreviewDock(GdiRect rect);
