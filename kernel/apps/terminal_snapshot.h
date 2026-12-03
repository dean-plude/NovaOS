/* Kernel-side Terminal client capture. */
#pragma once

#include <stdbool.h>
#include "../../include/nova_wm_terminal.h"

struct WND;

/* The broker validates the live window, lease and session and holds the
 * desktop lock and the big kernel lock, as for the native painter. The
 * active GDI raster scale must match scale. */
bool TerminalIsWindow(const struct WND *window);
/* On failure the buffer may contain staged bytes. It may only be read when
 * capture succeeds, with exactly the reported length. */
bool TerminalDescribePaint(const struct WND *window, uint64_t generation, uint32_t scale,
                           void *buffer, size_t capacity, size_t *written);
