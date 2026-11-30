#pragma once

#include <stdbool.h>
#include "../../include/nova_wm_store.h"

struct WND;
bool StoreIsWindow(const struct WND *window);
/* Desktop and filesystem locks held. The snapshot contains only pixels'
 * inputs. Overlong catalog text or viewports stay on the native path. */
bool StoreDescribePaint(const struct WND *window, uint64_t generation, NovaWmStorePaint *snapshot);
