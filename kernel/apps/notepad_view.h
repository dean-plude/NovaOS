/* The editable text and its presentation, independent of files and windows. */
#pragma once

#include "../gdi/gdi.h"
#include "../../include/nova_wm_notepad.h"

#include "notepad_model.h"

/* On success, written is the complete packet size. A failed capture
 * leaves dst intact. An invalid packet draws nothing. */
bool NotepadMakePaintSnapshot(const NotepadModel *model, GdiRect client, bool active,
                              const char *status, uint64_t generation,
                              void *dst, size_t capacity, size_t *written);
bool NotepadPaintSnapshot(const void *packet, size_t bytes, uint64_t expected_generation,
                          GdiRect client, NotepadFormat format);
void NotepadDrawIcon(int x, int y, int size);
