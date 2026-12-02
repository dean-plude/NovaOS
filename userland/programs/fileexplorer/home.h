/* Data model for the Home view's real Recent documents. */
#pragma once

#include <windows.h>
#include <stdbool.h>

enum { EXPLORER_RECENT_LIMIT = 64 };

typedef struct {
    WCHAR path[MAX_PATH];
    WCHAR name[MAX_PATH];
    FILETIME updated;
    DWORD attributes;
} ExplorerRecentEntry;

typedef struct {
    ExplorerRecentEntry entries[EXPLORER_RECENT_LIMIT];
    SIZE_T count;
    DWORD error;
} ExplorerHome;

/* Refresh from CSIDL_RECENT. Missing targets and malformed shortcuts are skipped. */
bool ExplorerHomeReadRecent(ExplorerHome *home);
