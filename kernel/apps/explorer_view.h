/* Exact ordinary Explorer directory renderer. */
#pragma once

#include "explorer_layout.h"

typedef const UINT32 *(*ExplorerGetRowPixels)(void *context, unsigned viewport_row);

/* The fixed metadata and the bitmap callback are private to the caller.
 * Each ARGB row uses (20 * scale)^2 device pixels sealed by the broker. */
bool ExplorerPaintSnapshot(const NovaWmExplorerPaint *snapshot, uint64_t generation, GdiRect client,
                           ExplorerGetRowPixels pixels, void *context);
