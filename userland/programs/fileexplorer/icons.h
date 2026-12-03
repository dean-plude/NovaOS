/* Resolve the real file artwork or the current desktop icon pack's fallback. */
#pragma once

#include <windows.h>

HICON ExplorerFileIcon(LPCWSTR path, DWORD attributes, LPCWSTR pack, int size);
