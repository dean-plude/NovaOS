/* Private Notepad viewport data for one compositor scene generation. */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define NOVA_WM_NOTEPAD_MAX_BYTES (64u * 1024u)
#define NOVA_WM_NOTEPAD_STATUS_MAX 64

enum {
    NOVA_WM_NOTEPAD_ACTIVE   = 1u << 0,
    NOVA_WM_NOTEPAD_SELECTED = 1u << 1,
};

/* The header is followed by exactly text_bytes bytes from the visible
 * rows, with LF separators and without a terminator. A last row may
 * be empty. Selection endpoints are relative to the start of the
 * viewport text and may extend on either side of it. */
typedef struct NovaWmNotepadPaint {
    uint64_t generation;
    uint32_t text_bytes, row_count, top, caret_line, caret_col, flags;
    int32_t selection_first, selection_end;
    char status[NOVA_WM_NOTEPAD_STATUS_MAX];
} NovaWmNotepadPaint;

_Static_assert(sizeof(NovaWmNotepadPaint) == 104, "WM Notepad paint ABI");
_Static_assert(offsetof(NovaWmNotepadPaint, status) == 40, "WM Notepad status ABI");
