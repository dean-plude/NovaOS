#include "status.h"
#include <wchar.h>

BOOL ExplorerStatusCreate(ExplorerStatusBar *status, HWND parent, int control_id, HFONT font)
{
    if (!status || !parent || !IsWindow(parent)) return FALSE;
    *status = (ExplorerStatusBar){0};
    InitCommonControls();
    HWND window = CreateWindowExW(0, STATUSCLASSNAMEW, NULL,
                                  WS_CHILD | WS_VISIBLE | CCS_NOPARENTALIGN | CCS_NORESIZE,
                                  0, 0, 0, 0, parent, (HMENU)(INT_PTR)control_id,
                                  GetModuleHandleW(NULL), NULL);
    if (!window) return FALSE;
    SendMessageW(window, SB_SETBKCOLOR, 0, GetSysColor(COLOR_3DFACE));
    if (font) SendMessageW(window, WM_SETFONT, (WPARAM)font, FALSE);
    status->parent = parent;
    status->window = window;
    status->dpi = GetDpiForWindow(parent);
    if (!status->dpi) status->dpi = 96;
    status->item_part_width = MulDiv(150, status->dpi, 96);
    status->actions_part_width = MulDiv(100, status->dpi, 96);
    return TRUE;
}

void ExplorerStatusRefreshSystemColors(ExplorerStatusBar *status)
{
    if (!status || !status->window || !IsWindow(status->window)) return;
    SendMessageW(status->window, SB_SETBKCOLOR, 0, GetSysColor(COLOR_3DFACE));
    InvalidateRect(status->window, NULL, TRUE);
}

void ExplorerStatusLayout(ExplorerStatusBar *status, int client_width, int client_height, UINT dpi)
{
    if (!status || !status->window || !IsWindow(status->window)) return;
    status->dpi = dpi ? dpi : 96;
    status->item_part_width = MulDiv(150, status->dpi, 96);
    status->actions_part_width = MulDiv(100, status->dpi, 96);
    if (client_width >= 0 && status->item_part_width > client_width)
        status->item_part_width = client_width;
    RECT bounds;
    GetWindowRect(status->window, &bounds);
    int height = bounds.bottom - bounds.top;
    if (height <= 0) height = MulDiv(28, status->dpi, 96);
    if (height > client_height) height = client_height;
    if (height < 0) height = 0;
    SetWindowPos(status->window, NULL, 0, client_height - height,
                 client_width > 0 ? client_width : 0, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    int actions_left = client_width - status->actions_part_width;
    if (actions_left < status->item_part_width) actions_left = status->item_part_width;
    int parts[] = {status->item_part_width, actions_left, -1};
    SendMessageW(status->window, SB_SETPARTS, ARRAYSIZE(parts), (LPARAM)parts);
}

void ExplorerStatusSetItemCount(ExplorerStatusBar *status, SIZE_T count)
{
    if (!status || !status->window || !IsWindow(status->window)) return;
    WCHAR text[48];
    /* StatusBar's built-in 6px left text inset is tighter than Explorer's
     * footer. Two leading spaces add roughly 8 logical px without moving the
     * pane divider or changing the native control's layout. */
    if (count == 1) wcscpy(text, L"  1 item");
    else swprintf(text, ARRAYSIZE(text), L"  %llu items", (unsigned long long)count);
    text[ARRAYSIZE(text) - 1] = 0;
    SendMessageW(status->window, SB_SETTEXTW, 0, (LPARAM)text);
}

void ExplorerStatusSetText(ExplorerStatusBar *status, LPCWSTR text)
{
    if (!status || !status->window || !IsWindow(status->window)) return;
    SendMessageW(status->window, SB_SETTEXTW, 1, (LPARAM)(text ? text : L""));
}

void ExplorerStatusDestroy(ExplorerStatusBar *status)
{
    if (!status) return;
    if (status->window && IsWindow(status->window)) DestroyWindow(status->window);
    *status = (ExplorerStatusBar){0};
}
