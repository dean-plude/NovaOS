#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct { int left, top, right, bottom; } NovaThemeRect;

enum {
    DWM_BOTTOMFRAME = 1, DWM_BUTTON_ACTIVE = 3, DWM_BUTTON_INACTIVE = 4,
    DWM_CLOSE_ACTIVE = 7, DWM_CLOSE_INACTIVE = 8,
    DWM_CLOSE_GLYPH96 = 11, DWM_MAX_GLYPH96 = 19, DWM_MIN_GLYPH96 = 23,
    DWM_RESTORE_GLYPH96 = 27, DWM_LEFTFRAME = 31, DWM_RIGHTFRAME = 33,
    DWM_TOPFRAME = 46, DWM_TOPFRAME_NO_SHADOW = 48,
};

uint64_t NovaWmThemeGeneration(void);
void NovaWmSyncFrameMetrics(uint64_t epoch, unsigned dpi);
void *NovaWmOpenFrameTheme(unsigned dpi);
void *NovaWmOpenDwmFrameTheme(unsigned dpi);
void NovaWmCloseFrameTheme(void *theme);
uint32_t *NovaWmFrameDib(int width, int height, int *stride);
bool NovaWmDrawFrameDib(void *theme, int part, int state, NovaThemeRect bounds,
                        int width, int height, const char *title, NovaThemeRect text);
bool NovaWmDrawDwmFrameDib(void *theme, int part, int state, int glyph,
                           NovaThemeRect bounds, int width, int height,
                           const char *title, NovaThemeRect text);
