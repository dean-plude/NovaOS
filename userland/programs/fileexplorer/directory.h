/* Filesystem view owned by one File Explorer process. */
#pragma once

#include <windows.h>
#include <stdbool.h>

typedef struct {
    WCHAR name[MAX_PATH];
    ULONGLONG bytes;
    ULONGLONG free_bytes;
    DWORD attributes;
    bool capacity_known;
} ExplorerEntry;

typedef struct {
    WCHAR path[MAX_PATH]; /* empty means This PC */
    ExplorerEntry *entries;
    SIZE_T count;
} ExplorerDirectory;

bool ExplorerReadDirectory(ExplorerDirectory *directory, const WCHAR *path);
void ExplorerFreeDirectory(ExplorerDirectory *directory);
bool ExplorerJoinPath(WCHAR path[MAX_PATH], const WCHAR *directory, const WCHAR *name);
void ExplorerParentPath(WCHAR path[MAX_PATH]);
