#pragma once

#include <windows.h>

void ExplorerDockRefresh(HWND desktop, void (*toggle_start)(HWND));
void ExplorerDockRelease(void);
