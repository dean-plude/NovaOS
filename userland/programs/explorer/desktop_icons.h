#pragma once

#include <windows.h>

#define EXPLORER_DESKTOP_ICONS_TIMER 13

void ExplorerDesktopIconsRefresh(HWND desktop);
void ExplorerDesktopIconsTick(HWND desktop);
void ExplorerDesktopIconsPaint(HWND desktop, HDC dc);
BOOL ExplorerDesktopIconsClick(HWND desktop, UINT message, LPARAM position);
BOOL ExplorerDesktopContextMenu(HWND desktop, LPARAM position);
BOOL ExplorerDesktopMenuMessage(HWND desktop, UINT message, LPARAM argument);
void ExplorerDesktopIconsRelease(HWND desktop);
