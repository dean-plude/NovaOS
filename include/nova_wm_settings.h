/* Private stock Settings System/Home paint state for one compositor scene. */
#pragma once

#include <stddef.h>
#include "nova_wm_icon.h"
#include "nova_wm_scroll.h"

#define NOVA_WM_SETTINGS_MAX_NAV 16

typedef struct NovaWmSettingsNavRow {
    uint32_t glyph, current;
    char label[32];
} NovaWmSettingsNavRow;

typedef struct NovaWmSettingsNavigation {
    uint32_t count, find;
    char query[32];
    NovaWmScrollPaint bar;
    NovaWmSettingsNavRow rows[NOVA_WM_SETTINGS_MAX_NAV];
} NovaWmSettingsNavigation;

typedef struct NovaWmSettingsSystemInfo {
    char cpu[64], memory[48], uptime[32], version[64];
} NovaWmSettingsSystemInfo;

typedef struct NovaWmSettingsSystemPaint {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;      /* position that painted the content before end-of-paint clamping */
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    NovaWmSettingsSystemInfo system;
} NovaWmSettingsSystemPaint;

_Static_assert(sizeof(NovaWmSettingsNavRow) == 40, "WM Settings nav row ABI");
_Static_assert(sizeof(NovaWmSettingsNavigation) == 716, "WM Settings navigation ABI");
_Static_assert(offsetof(NovaWmSettingsSystemPaint, navigation) == 60, "WM Settings navigation layout");
_Static_assert(sizeof(NovaWmSettingsSystemPaint) == 984, "WM Settings System ABI");
