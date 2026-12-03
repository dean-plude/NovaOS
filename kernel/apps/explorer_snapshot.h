/* Kernel-side Explorer client capture and accepted paint state. */
#pragma once

#include <stdbool.h>
#include "../../include/nova_wm_explorer.h"

struct WND;

/* Caller holds desktop, filesystem and big kernel locks. Verify the
 * live window, session and scene lease before capture or accepting paint. */
bool ExplorerIsWindow(const struct WND *window);
bool ExplorerDescribePaint(const struct WND *window, uint64_t generation, uint32_t scale,
                           NovaWmExplorerPaint *out);
/* Directory packets compare byte for byte. This PC latches the system
 * drive's formatted free-memory reading at capture since frame staging
 * allocates RAM. All other metadata and drive readings compare exactly. */
bool ExplorerPaintMatches(const NovaWmExplorerPaint *sealed, const NovaWmExplorerPaint *live);
bool ExplorerCopyRowIcon(const struct WND *window, uint32_t scale, unsigned viewport_row, uint32_t *pixels);
/* Capture only for NOVA_WM_EXPLORER_PREVIEW_DRIVE. The complete bitmap
 * copy revalidates every metadata field. The broker can seal it once
 * and serve bounded slices under the current Explorer scene lease. */
bool ExplorerDescribeDrivePreview(const struct WND *window, uint64_t generation, uint32_t scale,
                                  NovaWmExplorerDrivePreview *out);
bool ExplorerCopyDrivePreviewIcon(const struct WND *window, const NovaWmExplorerDrivePreview *preview,
                                  UINT32 *pixels, size_t bytes);
bool ExplorerDescribeItemPreview(const struct WND *window, uint64_t generation, uint32_t scale,
                                 NovaWmExplorerItemPreview *out);
bool ExplorerCopyItemPreviewAsset(const struct WND *window, const NovaWmExplorerItemPreview *preview,
                                  uint32_t *pixels, size_t bytes);
/* Compare a live PNG directly in the decoder cache. Only folder icons
 * need bounded scratch space. */
bool ExplorerItemPreviewAssetMatches(const struct WND *window, const NovaWmExplorerItemPreview *preview,
                                     const uint32_t *pixels, size_t bytes);
/* After validating the same scene, apply only native input geometry and log. */
bool ExplorerCommitPaint(struct WND *window);
