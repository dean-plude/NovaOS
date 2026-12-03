#pragma once
#include <windows.h>

void ExplorerStartRefresh(HWND desktop);
BOOL ExplorerStartHotkey(HWND desktop, WPARAM id);
void ExplorerStartOpen(HWND desktop);
void ExplorerStartDismiss(void);
void ExplorerStartToggle(HWND desktop);
void ExplorerStartRelease(HWND desktop);
