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

/* A result callback receives a temporary result that is valid only for the
 * duration of the call. Return TRUE when it accepted the result and continue
 * traversal. Return FALSE with *callback_error == ERROR_SUCCESS to cancel;
 * return FALSE with a Win32 error to stop with that callback error. */
typedef BOOL (*ExplorerSearchResultCallback)(void *context,
                                             const ExplorerSearchResult *result,
                                             DWORD *callback_error);

/* Initialize search to zero before first use. Search recursively by case-insensitive
 * name or full-path substring, or use type:, path:, and name: prefixes to scope
 * the query. When include_hidden is FALSE, hidden/system entries and directories are omitted.
 * Reparse-point directories
 * are not followed. Call ExplorerFreeSearch before reusing or discarding results.
 * cancel may point to a volatile flag updated by another thread. */
BOOL ExplorerSearchRun(ExplorerSearch *search, LPCWSTR root, LPCWSTR query,
                       BOOL include_hidden, const volatile BOOL *cancel);
/* Stream each match as traversal finds it. The callback runs synchronously on
 * the caller's thread and receives a temporary result; callers on a worker
 * thread should post/copy results instead of touching UI controls directly.
 * `results` remains NULL; `count` counts matches accepted by the callback. A
 * FALSE callback return stops traversal; see callback_error semantics above.
 * The external cancellation flag is checked between filesystem entries. */
BOOL ExplorerSearchRunStreaming(ExplorerSearch *search, LPCWSTR root, LPCWSTR query,
                                BOOL include_hidden, const volatile BOOL *cancel,
                                ExplorerSearchResultCallback callback, void *context);
void ExplorerFreeSearch(ExplorerSearch *search);
