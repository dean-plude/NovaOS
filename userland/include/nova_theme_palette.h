#pragma once

#include <winuser.h>

#define NOVA_THEME_SYSTEM_COLOR_COUNT 31

/* The mask selects which system colors the active style supplies. */
USERAPI void NovaSetThemeSystemColors(DWORD mask, const COLORREF *colors);
