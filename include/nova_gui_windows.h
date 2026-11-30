#ifndef NOVA_GUI_WINDOWS_H
#define NOVA_GUI_WINDOWS_H

#include <stdint.h>

#define NOVA_GUI_CTL_ENUM_WINDOWS 66
#define NOVA_GUI_CTL_FOREGROUND_WINDOW 67
#define NOVA_GUI_CTL_SET_FOREGROUND_WINDOW 68
#define NOVA_GUI_CTL_WINDOW_OWNER 69
#define NOVA_GUI_CTL_TASK_SWITCH 70
#define NOVA_GUI_WINDOW_LIMIT 64
#define NOVA_GUI_TASK_TITLE 64

enum { NOVA_GUI_TASK_PRESENT = 1, NOVA_GUI_TASK_MINIMIZED = 2 };

/* USER's desktop HWND snapshot, with identical layout in x64 and WoW64. */
typedef struct {
    uint32_t count;
    uint32_t hwnd[NOVA_GUI_WINDOW_LIMIT];
} NovaGuiWindows;

typedef struct {
    uint32_t hwnd, flags;
    char title[NOVA_GUI_TASK_TITLE];
} NovaGuiTaskItem;

/* Read-only USER state of the system's current Alt+Tab cycle. */
typedef struct NovaGuiTaskSwitch {
    uint32_t count, selected;
    NovaGuiTaskItem items[NOVA_GUI_WINDOW_LIMIT];
} NovaGuiTaskSwitch;

#endif
