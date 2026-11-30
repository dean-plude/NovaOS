/* Kernel-side adapter for the Notepad client painter. */
#pragma once

#include <stdbool.h>

#include "../../include/nova_wm_notepad.h"

struct WND;

/* The broker checks the live window, session and scene generation under the
 * desktop lock. Failed exports leave the destination untouched. */
bool NotepadIsWindow(const struct WND *window);
bool NotepadDescribePaint(const struct WND *window, uint64_t generation,
                          void *dst, size_t capacity, size_t *written);
