/* Context menu and Start search painting, over the desktop's raster target. */
#pragma once

#include "../../../../kernel/gdi/gdi.h"
#include "../../../../include/nova_wm_context_menu.h"

#define SHELL_MENU_ROW 32

typedef struct {
    const char *label;
    bool separator, hovered;
} MenuRowVisual;

/* Return the positioned panel and its row hit rectangles. */
GdiRect ShellPaintMenu(int x, int y, int screen_w, int screen_h,
                       const MenuRowVisual *items, int count, GdiRect *rows);

/* The shell uses geometry-only replay to keep click targets unchanged. */
bool ShellReplayContextMenu(const NovaWmContextMenuPaint *paint, bool draw,
                            GdiRect *panel, GdiRect *rows);

typedef void (*StartDrawSearchGlyph)(GdiRect icon, GdiColor color);
typedef void (*StartDrawResultIcon)(int result, GdiRect icon);

void StartPaintSearch(GdiRect rect, const char *query, GdiColor accent, StartDrawSearchGlyph draw);
void StartPaintResultsHeading(int x, int y, bool have_results);
GdiRect StartResultRowRect(int x, int y, int w);
void StartPaintResultBackground(GdiRect row, bool selected, bool hovered);
GdiRect StartPaintResultRow(int x, int y, int w, bool selected, bool hovered,
                            int result, StartDrawResultIcon draw);
void StartPaintResultLabel(int x, int y, const char *text, bool title);
void StartPaintResultsHint(int x, int y);

typedef enum { START_HOME_PINNED, START_HOME_PROGRAM, START_HOME_RECENT } StartHomeSection;
typedef struct { GdiRect hit, icon; } StartHomeTile;

void StartPaintHomeHeading(int x, int y, int w, StartHomeSection section);
void StartPaintHomeEmptyRecents(int x, int y);
/* Give the shell the icon and hit bounds after drawing the hover highlight. */
StartHomeTile StartHomeTileFor(int x, int y, int w, StartHomeSection section);
StartHomeTile StartPaintHomeTile(int x, int y, int w, StartHomeSection section, bool hovered);
/* Only Recent tiles use a subtitle. */
void StartPaintHomeLabels(GdiRect hit, StartHomeSection section, const char *name, const char *subtitle);
