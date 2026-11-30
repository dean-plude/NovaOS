/* Draw-only scrollbar state shared by native app and compositor painters. */
#pragma once

#include <stdint.h>

#define UI_SB_W 17
enum { UI_SB_NONE, UI_SB_UP, UI_SB_PAGEUP, UI_SB_THUMB, UI_SB_PAGEDOWN, UI_SB_DOWN };
enum { NOVA_WM_SCROLL_VERTICAL = 1u << 0 };

typedef struct NovaWmScrollPaint {
    int32_t x, y, width, height;
    int32_t max, page, pos;
    uint32_t held, flags;
} NovaWmScrollPaint;

_Static_assert(sizeof(NovaWmScrollPaint) == 36, "WM scrollbar paint ABI");
