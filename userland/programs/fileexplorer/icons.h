/* Resolve the real file artwork or the current desktop icon pack's fallback. */
#pragma once

#include <windows.h>

HICON ExplorerFileIcon(LPCWSTR path, DWORD attributes, int size);

/* Discard cached shell icons. The cache is initialized lazily on the next
 * ExplorerFileIcon call; icons already returned to callers remain valid. */
void ExplorerFileIconCacheReset(void);
