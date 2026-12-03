#pragma once

#include <windows.h>
#include <commctrl.h>

typedef struct {
    HWND parent;
    HWND window;
    UINT dpi;
    int item_part_width;
    int actions_part_width;
} ExplorerStatusBar;

BOOL ExplorerStatusCreate(ExplorerStatusBar *status, HWND parent, int control_id, HFONT font);
void ExplorerStatusLayout(ExplorerStatusBar *status, int client_width, int client_height, UINT dpi);
void ExplorerStatusRefreshSystemColors(ExplorerStatusBar *status);
void ExplorerStatusSetItemCount(ExplorerStatusBar *status, SIZE_T count);
void ExplorerStatusSetText(ExplorerStatusBar *status, LPCWSTR text);
void ExplorerStatusDestroy(ExplorerStatusBar *status);
