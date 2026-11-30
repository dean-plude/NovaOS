/* Context menu and Start search painting, over the desktop's raster target. */
#pragma once

#include "../gdi/gdi.h"

#define SHELL_MENU_ROW 32

typedef struct {
    const char *label;
    bool separator, hovered;
} MenuRowVisual;

/* Return the positioned panel and its row hit rectangles. */
GdiRect ShellPaintMenu(int x, int y, int screen_w, int screen_h,
                       const MenuRowVisual *items, int count, GdiRect *rows);

typedef void (*StartDrawSearchGlyph)(GdiRect icon, GdiColor color);
typedef void (*StartDrawResultIcon)(int result, GdiRect icon);

void StartPaintSearch(GdiRect rect, const char *query, GdiColor accent, StartDrawSearchGlyph draw);
void StartPaintResultsHeading(int x, int y, bool have_results);
GdiRect StartPaintResultRow(int x, int y, int w, bool selected, bool hovered,
                            int result, StartDrawResultIcon draw);
void StartPaintResultLabel(int x, int y, const char *text, bool title);
void StartPaintResultsHint(int x, int y);
