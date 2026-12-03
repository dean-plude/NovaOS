/* Platform services used by the desktop renderer. */
#pragma once

#include "../include/types.h"

struct WND;

/* Run a native client painter under the locks its state requires. */
void WmPaintClient(struct WND *window);

/* Animation clock and composition sampling. */
UINT64 WmAnimationTicks(void);
UINT64 WmFrameStart(void);
void WmFrameProfile(UINT64 start, bool full, bool spoiled);

/* Copy a bounded, nonempty file. Release the result with GdiFree. */
void *WmReadAsset(const char *path, UINT32 limit, UINT32 *size);
