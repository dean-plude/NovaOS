/* Kernel source adapter for the ordinary Welcome painter. */
#pragma once
#include <stdbool.h>
#include "../../include/nova_wm_welcome.h"

struct WND;

/* True only for a live manually opened wizard on one of its first two
 * pages. The broker checks session, visibility and the scene generation
 * with the desktop lock held. */
bool WelcomeIsWindow(const struct WND *window);
bool WelcomeDescribePaint(const struct WND *window, uint64_t generation, unsigned scale,
                           void *dst, size_t capacity, size_t *written);
