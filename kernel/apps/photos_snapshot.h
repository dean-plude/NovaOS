/* Native Photos adapter. Hold desktop and filesystem locks for capture, asset
 * reads, and selection commit. The broker owns window identity, generation,
 * private copies and client replay leases. */
#pragma once

#include <stdbool.h>
#include "photos_view.h"

struct WND;
bool PhotosIsWindow(const struct WND *window);
bool PhotosDescribePaint(const struct WND *window, uint64_t generation, uint32_t scale,
                         NovaWmPhotosPaint *out);
bool PhotosCopyAsset(const struct WND *window, const NovaWmPhotosPaint *snapshot,
                     unsigned slot, UINT32 *pixels, size_t bytes);
/* File images are compared in place. Only gallery thumbnails need scratch. */
bool PhotosAssetMatches(const struct WND *window, const NovaWmPhotosPaint *snapshot,
                        unsigned slot, const UINT32 *pixels, size_t bytes);
bool PhotosCommitPaint(struct WND *window, const NovaWmPhotosPaint *snapshot);
