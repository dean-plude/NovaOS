#pragma once

#define NOVA_DESKTOP_ICON_CELL_WIDTH 88

typedef struct {
    int x, y, height;
    int icon_x, icon_y, icon_side;
    int label_y;
} NovaDesktopIconCell;

static inline NovaDesktopIconCell NovaDesktopIconLayout(int compact, int height, unsigned builtins,
                                                        unsigned index, int small_app)
{
    int x, y, side = compact ? 32 : 48;
    if (compact) {
        int rows = (height - 180 - 84) / 72;
        if (rows < 1) rows = 1;
        if (index < builtins) {
            x = 28;
            y = 180 + (int)index * 48;
        } else {
            int file = (int)(index - builtins);
            x = 184 + (file / rows) * 88;
            y = 180 + (file % rows) * 72;
        }
    } else {
        int rows = (height - 24 - 120) / 96;
        if (rows < 1) rows = 1;
        x = 20 + ((int)index / rows) * 100;
        y = 24 + ((int)index % rows) * 96;
    }
    int icon = small_app ? side - 6 : side;
    return (NovaDesktopIconCell){
        .x = x, .y = y - 6, .height = compact ? 68 : 84,
        .icon_x = x + (NOVA_DESKTOP_ICON_CELL_WIDTH - icon) / 2,
        .icon_y = y + (small_app ? 3 : 0), .icon_side = icon,
        .label_y = y + side + 6,
    };
}
