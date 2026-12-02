#pragma once

#include <windows.h>
#include "directory.h"

typedef enum {
    EXPLORER_SORT_NAME,
    EXPLORER_SORT_DATE_MODIFIED,
    EXPLORER_SORT_TYPE,
    EXPLORER_SORT_SIZE,
} ExplorerSortMode;

/* Directories stay first. descending reverses the selected key within each
 * directory/file group; name remains the deterministic tie breaker. */
BOOL ExplorerSortDirectory(ExplorerDirectory *directory, ExplorerSortMode mode,
                           BOOL descending);
