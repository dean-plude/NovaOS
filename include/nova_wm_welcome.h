/* Private ordinary Welcome client snapshot followed by optional icon pixels. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "nova_wm_icon.h"

#define NOVA_WM_WELCOME_NAME_MAX 20u
#define NOVA_WM_WELCOME_ICON_SIDE 48u
#define NOVA_WM_WELCOME_ICON_MAX_PIXELS (4u * NOVA_WM_WELCOME_ICON_SIDE * NOVA_WM_WELCOME_ICON_SIDE)
#define NOVA_WM_WELCOME_MAX_BYTES (sizeof(NovaWmWelcomePaint) + NOVA_WM_WELCOME_ICON_MAX_PIXELS * sizeof(uint32_t))

enum {
    NOVA_WM_WELCOME_INTRO,
    NOVA_WM_WELCOME_NAME,
};

typedef struct {
    uint64_t generation;
    uint32_t width, height, scale, page, name_bytes, reserved;
    NovaWmIconPaint icon;       /* ARGB tail is (48 * scale) square */
    char name[NOVA_WM_WELCOME_NAME_MAX + 1];
    uint8_t reserved_tail[3];
} NovaWmWelcomePaint;

_Static_assert(offsetof(NovaWmWelcomePaint, icon) == 32, "Welcome icon layout");
_Static_assert(offsetof(NovaWmWelcomePaint, name) == 48, "Welcome name layout");
_Static_assert(sizeof(NovaWmWelcomePaint) == 72, "Welcome paint ABI");
