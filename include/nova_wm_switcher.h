/* Ordinary Alt+Tab paint state for the private Ring 3 compositor protocol. */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "nova_wm_icon.h"

#define NOVA_WM_SWITCHER_MAX_CARDS 64
#define NOVA_WM_SWITCHER_TITLE_CAP 64
#define NOVA_WM_SWITCHER_ICON_SIDE 48
#define NOVA_WM_SWITCHER_MAX_BITMAPS 16
#define NOVA_WM_SWITCHER_BITMAP_PIXELS (4u * NOVA_WM_SWITCHER_ICON_SIDE * NOVA_WM_SWITCHER_ICON_SIDE)

enum { NOVA_WM_SWITCHER_MINIMIZED = 1u << 0 };

typedef struct NovaWmSwitcherCard {
    uint32_t window_id;  /* paint asset key, zero for a window that disappeared */
    uint32_t flags;
    char title[NOVA_WM_SWITCHER_TITLE_CAP];  /* fitted and NUL-terminated */
} NovaWmSwitcherCard;

typedef struct NovaWmSwitcherPaint {
    int32_t screen_width, screen_height;
    uint32_t count, selected;
    NovaWmSwitcherCard cards[NOVA_WM_SWITCHER_MAX_CARDS];
} NovaWmSwitcherPaint;

typedef struct NovaWmSwitcherScenePaint {
    NovaWmSwitcherPaint paint;
    NovaWmIconPaint icons[NOVA_WM_SWITCHER_MAX_CARDS];
} NovaWmSwitcherScenePaint;

_Static_assert(offsetof(NovaWmSwitcherCard, title) == 8, "WM switcher title layout");
_Static_assert(sizeof(NovaWmSwitcherCard) == 72, "WM switcher card ABI");
_Static_assert(offsetof(NovaWmSwitcherPaint, cards) == 16, "WM switcher cards layout");
_Static_assert(sizeof(NovaWmSwitcherPaint) == 4624, "WM switcher paint ABI");

_Static_assert(offsetof(NovaWmSwitcherScenePaint, icons) == 4624, "WM switcher icon layout");
_Static_assert(sizeof(NovaWmSwitcherScenePaint) == 5648, "WM switcher scene paint ABI");
