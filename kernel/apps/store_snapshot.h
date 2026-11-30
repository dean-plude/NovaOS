#pragma once

#include <stdbool.h>
#include "../../include/nova_wm_store.h"
#include "../fs/update.h"

struct WND;
bool StoreIsWindow(const struct WND *window);
/* Desktop and filesystem locks held. The snapshot contains only pixels'
 * inputs. Overlong catalog text or viewports stay on the native path. */
bool StoreDescribeScenePaint(const struct WND *window, uint64_t generation, uint32_t scale,
                             NovaWmStoreScenePaint *snapshot, UpdateStatus *update);
void StoreCommitPaint(struct WND *window, const NovaWmStorePaint *snapshot, const UpdateStatus *update);
