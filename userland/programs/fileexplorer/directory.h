/* Filesystem view owned by one File Explorer process. */
#pragma once

#include <windows.h>
#include <stdbool.h>

typedef struct {
    WCHAR name[MAX_PATH];
    ULONGLONG bytes;
    ULONGLONG free_bytes;
    DWORD attributes;
    FILETIME last_write;
    WCHAR type_name[80];
    bool capacity_known;
} ExplorerEntry;

typedef struct {
    WCHAR path[MAX_PATH]; /* empty means This PC */
    ExplorerEntry *entries;
    SIZE_T count;
    DWORD error; /* ERROR_SUCCESS on success; failed refresh preserves prior entries and reports here */
} ExplorerDirectory;

/* Initialize the model to zero before first use. A failed refresh leaves its
 * current path/entries intact and stores the Win32 failure code in error. */
bool ExplorerReadDirectory(ExplorerDirectory *directory, const WCHAR *path);
/* As above, but stop scanning promptly when cancel becomes nonzero. */
bool ExplorerReadDirectoryCancelable(ExplorerDirectory *directory, const WCHAR *path,
                                     const volatile LONG *cancel);
/* Re-enumerate the current location. On failure, the prior listing remains intact. */
bool ExplorerRefreshDirectory(ExplorerDirectory *directory);
void ExplorerFreeDirectory(ExplorerDirectory *directory);
bool ExplorerJoinPath(WCHAR path[MAX_PATH], const WCHAR *directory, const WCHAR *name);
void ExplorerParentPath(WCHAR path[MAX_PATH]);
