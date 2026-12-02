#pragma once

#include <windows.h>

typedef struct ExplorerTitleBar ExplorerTitleBar;

ExplorerTitleBar *ExplorerTitleBarCreate(HWND owner, HINSTANCE instance, LPCWSTR title);
void ExplorerTitleBarDestroy(ExplorerTitleBar *bar);
void ExplorerTitleBarLayout(ExplorerTitleBar *bar, int width, UINT dpi);
void ExplorerTitleBarSetFont(ExplorerTitleBar *bar, HFONT font);
void ExplorerTitleBarSetTitle(ExplorerTitleBar *bar, LPCWSTR title);
BOOL ExplorerTitleBarHandleCommand(ExplorerTitleBar *bar, UINT command);
HBRUSH ExplorerTitleBarControlColor(ExplorerTitleBar *bar, HDC dc, HWND control);
int ExplorerTitleBarHeight(const ExplorerTitleBar *bar, UINT dpi);
