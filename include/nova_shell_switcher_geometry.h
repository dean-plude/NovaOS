#pragma once

enum { SWITCHER_CARD_WIDTH = 168, SWITCHER_CARD_HEIGHT = 132, SWITCHER_CARD_GAP = 12 };

typedef struct { int x, y, w, h, columns, rows; } NovaTaskSwitchLayout;

static inline int NovaTaskSwitchColumns(int width)
{
    int columns = (width - 80) / (SWITCHER_CARD_WIDTH + SWITCHER_CARD_GAP);
    return columns > 0 ? columns : 1;
}

static inline NovaTaskSwitchLayout NovaTaskSwitchLayoutFor(int width, int height, int count)
{
    int columns = NovaTaskSwitchColumns(width);
    int cols = count < columns ? count : columns;
    int rows = (count + columns - 1) / columns;
    int panel_w = cols * (SWITCHER_CARD_WIDTH + SWITCHER_CARD_GAP) + SWITCHER_CARD_GAP + 16;
    int panel_h = rows * (SWITCHER_CARD_HEIGHT + SWITCHER_CARD_GAP) + SWITCHER_CARD_GAP + 16;
    return (NovaTaskSwitchLayout){(width - panel_w) / 2, (height - panel_h) / 2 - 40,
                                  panel_w, panel_h, cols, rows};
}
