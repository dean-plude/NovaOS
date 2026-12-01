#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct { int left, top, right, bottom; } NovaThemeRect;

uint64_t NovaWmThemeGeneration(void);
void NovaWmSyncFrameMetrics(uint64_t epoch, unsigned dpi);
void *NovaWmOpenFrameTheme(unsigned dpi);
void NovaWmCloseFrameTheme(void *theme);
uint32_t *NovaWmFrameDib(int width, int height, int *stride);
bool NovaWmDrawFrameDib(void *theme, int part, int state, NovaThemeRect bounds,
                        int width, int height, const char *title, NovaThemeRect text);
