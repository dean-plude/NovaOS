#pragma once

#include <windows.h>

void ExplorerTaskSwitcherRefresh(HWND desktop);
BOOL ExplorerTaskSwitcherMessage(HWND desktop, UINT message, WPARAM parameter);
void ExplorerTaskSwitcherRelease(HWND desktop);
