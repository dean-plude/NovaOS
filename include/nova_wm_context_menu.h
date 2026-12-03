/* Private paint state for ordinary shell context menus. */
#pragma once

#include <stdint.h>

#define NOVA_WM_CONTEXT_MENU_MAX_ROWS 10
#define NOVA_WM_CONTEXT_MENU_LABEL 48

enum {
    NOVA_WM_CONTEXT_MENU_SEPARATOR = 1u << 0,
    NOVA_WM_CONTEXT_MENU_HOVERED = 1u << 1,
};

typedef struct {
    uint32_t flags;
    char label[NOVA_WM_CONTEXT_MENU_LABEL];
} NovaWmContextMenuRow;

typedef struct NovaWmContextMenuPaint {
    int32_t x, y, screen_w, screen_h;
    uint32_t count, reserved;
    NovaWmContextMenuRow rows[NOVA_WM_CONTEXT_MENU_MAX_ROWS];
} NovaWmContextMenuPaint;

_Static_assert(sizeof(NovaWmContextMenuPaint) == 544, "WM context menu ABI");
