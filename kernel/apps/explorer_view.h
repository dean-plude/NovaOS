/* Exact ordinary Explorer renderer. */
#pragma once

#include "explorer_layout.h"

typedef const UINT32 *(*ExplorerGetRowPixels)(void *context, unsigned viewport_row);

/* The fixed metadata and the bitmap callback are private to the caller.
 * Each ARGB row uses (20 * scale)^2 device pixels sealed by the broker. */
bool ExplorerPaintSnapshot(const NovaWmExplorerPaint *snapshot, uint64_t generation, GdiRect client,
                           ExplorerGetRowPixels pixels, void *context);

size_t ExplorerDrivePreviewAssetBytes(const NovaWmExplorerDrivePreview *preview);

/* Drive-preview metadata and bitmap, when required, belong to the same lease
 * as the list packet and must be sealed before replay. */
bool ExplorerPaintSnapshotWithDrivePreview(const NovaWmExplorerPaint *snapshot, uint64_t generation, GdiRect client,
                                           ExplorerGetRowPixels pixels, void *context,
                                           const NovaWmExplorerDrivePreview *preview, const UINT32 *preview_pixels);

size_t ExplorerItemPreviewAssetBytes(const NovaWmExplorerItemPreview *preview);

bool ExplorerPaintSnapshotWithPreviews(const NovaWmExplorerPaint *snapshot, uint64_t generation, GdiRect client,
                                       ExplorerGetRowPixels pixels, void *context,
                                       const NovaWmExplorerDrivePreview *drive, const UINT32 *drive_pixels,
                                       const NovaWmExplorerItemPreview *item, const UINT32 *item_pixels);
