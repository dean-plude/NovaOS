/* Bounded, cancellable filesystem search for the File Explorer process. */
#pragma once

#include "directory.h"

#define EXPLORER_SEARCH_MAX_RESULTS 512
#define EXPLORER_SEARCH_MAX_VISITED 100000

typedef struct {
    ExplorerEntry entry;
    WCHAR path[MAX_PATH];
} ExplorerSearchResult;

typedef struct {
    ExplorerSearchResult *results;
    SIZE_T count;
    SIZE_T visited;
    DWORD error; /* First traversal error; successful partial searches may still report one. */
    BOOL cancelled;
    BOOL truncated;
} ExplorerSearch;

/* Initialize search to zero before first use. Search recursively by case-insensitive
 * name or full-path substring. When include_hidden is FALSE, entries marked hidden or system are
 * omitted and hidden/system directories are not traversed. Reparse-point directories
 * are not followed. Call ExplorerFreeSearch before reusing or discarding results.
 * cancel may point to a volatile flag updated by another thread. */
BOOL ExplorerSearchRun(ExplorerSearch *search, LPCWSTR root, LPCWSTR query,
                       BOOL include_hidden, const volatile BOOL *cancel);
void ExplorerFreeSearch(ExplorerSearch *search);
