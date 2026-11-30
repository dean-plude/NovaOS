#pragma once

#include <windows.h>
#include "theme_model.h"
#include "theme_draw.h"

typedef struct {
    MsTheme *model;
    MsThemeDrawCache *draw_cache;
    ULONGLONG generation;
    LPCWSTR path;
} ThemeSession;

/* The returned view and all of its resources are valid until release. */
const ThemeSession *ThemeSessionAcquire(void);
void ThemeSessionRelease(void);
