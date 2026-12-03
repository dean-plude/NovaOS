#pragma once

#include "nova_wm_tray.h"

/* Logical pixels shared by the current desktop and Explorer's dock HWND. */
#define NOVA_DOCK_ITEM 40
#define NOVA_DOCK_GAP 6
#define NOVA_DOCK_PAD 10
#define NOVA_DOCK_HEIGHT 56
#define NOVA_DOCK_TRAY_WIDTH 176
#define NOVA_DOCK_SCREEN_MARGIN 12
#define NOVA_DOCK_WORK_GAP 8
#define NOVA_DOCK_SEPARATOR 13

static inline NovaWmTrayRect NovaDockPanel(int screen_width, int screen_height, int count, int tasks)
{
    int sep = tasks ? NOVA_DOCK_SEPARATOR : 0;
    int width = 2 * NOVA_DOCK_PAD + count * NOVA_DOCK_ITEM + (count - 1) * NOVA_DOCK_GAP + sep;
    int x = (screen_width - width) / 2;
    int right = screen_width - NOVA_DOCK_TRAY_WIDTH - 2 * NOVA_DOCK_SCREEN_MARGIN;
    if (x + width > right) x = right - width;
    if (x < NOVA_DOCK_SCREEN_MARGIN) x = NOVA_DOCK_SCREEN_MARGIN;
    return (NovaWmTrayRect){x, screen_height - NOVA_DOCK_HEIGHT - NOVA_DOCK_SCREEN_MARGIN,
                           width, NOVA_DOCK_HEIGHT};
}

static inline NovaWmTrayRect NovaDockItem(NovaWmTrayRect panel, int index, int fixed_count)
{
    int x = panel.x + NOVA_DOCK_PAD + index * (NOVA_DOCK_ITEM + NOVA_DOCK_GAP);
    if (index >= fixed_count) x += NOVA_DOCK_SEPARATOR;
    return (NovaWmTrayRect){x, panel.y + (NOVA_DOCK_HEIGHT - NOVA_DOCK_ITEM) / 2 - 2,
                           NOVA_DOCK_ITEM, NOVA_DOCK_ITEM};
}
