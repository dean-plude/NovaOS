/* Kernel-side stock Settings System/Home capture and accepted paint state. */
#pragma once

#include <stdbool.h>
#include "../../include/nova_wm_settings.h"

struct WND;

/* The broker checks the same live session/paint lease under the desktop and
 * big kernel locks. Full viewport only: native scrollbar bookkeeping can
 * legitimately change when the page falls outside a partial draw. */
bool SettingsIsWindow(const struct WND *window);
bool SettingsDescribeSystemPaint(const struct WND *window, uint64_t generation, uint32_t scale,
                                 NovaWmSettingsSystemPaint *out);
bool SettingsCommitSystemPaint(struct WND *window);
