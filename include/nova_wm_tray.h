/* Ordinary desktop tray paint state for the private Ring 3 compositor protocol. */
#pragma once

#include <stddef.h>
#include <stdint.h>

enum {
    NOVA_WM_TRAY_AURORA        = 1u << 0,
    NOVA_WM_TRAY_NETWORK_UP    = 1u << 1,
    NOVA_WM_TRAY_NETWORK_HOVER = 1u << 2,
    NOVA_WM_TRAY_CLOCK_HOVER   = 1u << 3,
    NOVA_WM_TRAY_TOOLTIP       = 1u << 4,
};

typedef struct NovaWmTrayRect {
    int32_t x, y, w, h;
} NovaWmTrayRect;

typedef struct NovaWmTrayPaint {
    NovaWmTrayRect panel, network, clock;
    uint32_t flags;
    int32_t tooltip_center, tooltip_bottom, screen_width;
    char time[12], date[12], tooltip[64];  /* NUL-terminated, with zeroed tails */
} NovaWmTrayPaint;

_Static_assert(sizeof(NovaWmTrayRect) == 16, "WM tray rect ABI");
_Static_assert(offsetof(NovaWmTrayPaint, flags) == 48, "WM tray flags layout");
_Static_assert(offsetof(NovaWmTrayPaint, time) == 64, "WM tray text layout");
_Static_assert(offsetof(NovaWmTrayPaint, tooltip) == 88, "WM tray tooltip layout");
_Static_assert(sizeof(NovaWmTrayPaint) == 152, "WM tray paint ABI");
