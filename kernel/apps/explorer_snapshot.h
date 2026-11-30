/* Kernel-side Explorer directory client capture and accepted paint state. */
#pragma once

#include <stdbool.h>
#include "../../include/nova_wm_explorer.h"

struct WND;

/* Caller holds desktop, filesystem and big kernel locks. Verify the
 * live window, session and scene lease before capture or accepting paint. */
bool ExplorerIsWindow(const struct WND *window);
bool ExplorerDescribePaint(const struct WND *window, uint64_t generation, uint32_t scale,
                           NovaWmExplorerPaint *out);
bool ExplorerCopyRowIcon(const struct WND *window, uint32_t scale, unsigned viewport_row, uint32_t *pixels);
/* After validating the same scene, apply only native input geometry and log. */
bool ExplorerCommitPaint(struct WND *window);
