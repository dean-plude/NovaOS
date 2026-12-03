#include "directory.h"
#include <stdlib.h>
#include <string.h>
#include <wctype.h>

#define EXPLORER_TYPE_CACHE_LIMIT 128
#define EXPLORER_TYPE_EXTENSION_CAPACITY 64

typedef struct ExplorerTypeCacheEntry {
    WCHAR extension[EXPLORER_TYPE_EXTENSION_CAPACITY];
    WCHAR name[80];
    BOOL directory;
    ULONGLONG used;
} ExplorerTypeCacheEntry;

static SRWLOCK type_cache_lock = SRWLOCK_INIT;
static ExplorerTypeCacheEntry type_cache[EXPLORER_TYPE_CACHE_LIMIT];
static ULONGLONG type_cache_clock;
#include <wchar.h>
#include <shellapi.h>

bool ExplorerJoinPath(WCHAR path[MAX_PATH], const WCHAR *directory, const WCHAR *name)
{
    if (!path || !directory || !name) return false;
    size_t prefix = wcslen(directory), len = wcslen(name);
    bool separator = prefix && directory[prefix - 1] != L'\\';
    if (prefix >= MAX_PATH || len >= MAX_PATH ||
        prefix + (size_t)separator > MAX_PATH - 1 - len) return false;
    memmove(path, directory, prefix * sizeof(*path));
    if (separator) path[prefix++] = L'\\';
    memcpy(path + prefix, name, (len + 1) * sizeof(*path));
    return true;
}

void ExplorerParentPath(WCHAR path[MAX_PATH])
{
    if (!path) return;
    size_t size = wcslen(path);
    while (size > 3 && path[size - 1] == L'\\') --size;

    /* Preserve the trailing slash on an extended DOS drive root.  The
     * generic UNC/drive logic below would otherwise turn its parent into
     * the invalid `\\?\C:` form. */
    if (size >= 7 && path[0] == L'\\' && path[1] == L'\\' &&
        path[2] == L'?' && path[3] == L'\\' &&
        ((path[4] >= L'A' && path[4] <= L'Z') ||
         (path[4] >= L'a' && path[4] <= L'z')) &&
        path[5] == L':' && path[6] == L'\\') {
        if (size == 7) {
            path[0] = 0;
            return;
        }
        size_t separator = size;
        while (separator > 7 && path[separator - 1] != L'\\') --separator;
        if (separator <= 7) size = 7;
        else size = separator - 1;
        path[size] = 0;
        return;
    }

    /* A UNC share has no lexical parent on the filesystem.  Walking one
     * level above it would manufacture an invalid \\server path. */
    size_t server_start = 2;
    bool unc_path = size >= 3 && path[0] == L'\\' && path[1] == L'\\' &&
                    path[2] != L'.';
    if (unc_path && path[2] == L'?') {
        unc_path = size >= 8 && path[3] == L'\\' && path[7] == L'\\' &&
                   CompareStringOrdinal(path + 4, 3, L"UNC", 3, TRUE) == CSTR_EQUAL;
        if (unc_path) server_start = 8;
    }
    if (unc_path) {
        size_t server_end = server_start;
        while (server_end < size && path[server_end] != L'\\') ++server_end;
        if (server_end == size) {
            path[0] = 0;
            return;
        }
        size_t share_start = server_end + 1;
        bool share_root = share_start < size;
        for (size_t i = share_start; share_root && i < size; ++i)
            if (path[i] == L'\\') share_root = false;
        if (share_root) {
            path[0] = 0;
            return;
        }
    }
    if (size <= 3) {
        path[0] = 0;
        return;
    }
    while (size > 3 && path[size - 1] != L'\\') --size;
    path[size > 3 ? size - 1 : size] = 0;
}

void ExplorerFreeDirectory(ExplorerDirectory *directory)
{
    if (!directory) return;
    free(directory->entries);
    memset(directory, 0, sizeof(*directory));
}

static bool append_entry(ExplorerDirectory *directory, const ExplorerEntry *entry, SIZE_T *capacity)
{
    if (directory->count == *capacity) {
        if (*capacity > SIZE_MAX / 2 / sizeof(*entry)) return false;
        SIZE_T next = *capacity ? *capacity * 2 : 64;
        ExplorerEntry *new_entries = realloc(directory->entries, next * sizeof(*entry));
        if (!new_entries) return false;
        directory->entries = new_entries;
        *capacity = next;
    }
    directory->entries[directory->count++] = *entry;
    return true;
}

static bool cancellation_requested(const volatile LONG *cancel)
{
    return cancel && InterlockedCompareExchange((LONG volatile *)cancel, 0, 0) != 0;
}

static void set_type_name(ExplorerEntry *entry, const WCHAR *path)
{
    WCHAR extension[EXPLORER_TYPE_EXTENSION_CAPACITY] = L"";
    BOOL is_directory = (entry->attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    const WCHAR *separator = path ? wcsrchr(path, L'\\') : NULL;
    const WCHAR *slash = path ? wcsrchr(path, L'/') : NULL;
    if (!separator || (slash && slash > separator)) separator = slash;
    const WCHAR *suffix = path ? wcsrchr(path, L'.') : NULL;
    if (!is_directory && suffix && (!separator || suffix > separator)) {
        SIZE_T length = wcslen(suffix);
        if (length >= ARRAYSIZE(extension)) {
            suffix = NULL;
        } else {
            for (SIZE_T i = 0; i <= length; ++i)
                extension[i] = (WCHAR)towlower(suffix[i]);
        }
    }

    if (path && (is_directory || !suffix || wcslen(suffix) < ARRAYSIZE(extension))) {
        AcquireSRWLockExclusive(&type_cache_lock);
        for (SIZE_T i = 0; i < ARRAYSIZE(type_cache); ++i) {
            ExplorerTypeCacheEntry *cached = &type_cache[i];
            if (cached->used && cached->directory == is_directory &&
                !lstrcmpiW(cached->extension, extension)) {
                cached->used = ++type_cache_clock;
                lstrcpynW(entry->type_name, cached->name, ARRAYSIZE(entry->type_name));
                ReleaseSRWLockExclusive(&type_cache_lock);
                return;
            }
        }
        ReleaseSRWLockExclusive(&type_cache_lock);
    }

    SHFILEINFOW info = {0};
    WCHAR type_name[80] = L"";
    if (path && SHGetFileInfoW(path, entry->attributes, &info, sizeof(info),
            SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES) && info.szTypeName[0])
        lstrcpynW(type_name, info.szTypeName, ARRAYSIZE(type_name));
    if (!type_name[0])
        lstrcpynW(type_name, is_directory ? L"File folder" : L"File", ARRAYSIZE(type_name));
    lstrcpynW(entry->type_name, type_name, ARRAYSIZE(entry->type_name));

    if (path && (is_directory || !suffix || wcslen(suffix) < ARRAYSIZE(extension))) {
        AcquireSRWLockExclusive(&type_cache_lock);
        SIZE_T victim = 0;
        ULONGLONG oldest = ~(ULONGLONG)0;
        for (SIZE_T i = 0; i < ARRAYSIZE(type_cache); ++i) {
            ExplorerTypeCacheEntry *cached = &type_cache[i];
            if (cached->used && cached->directory == is_directory &&
                !lstrcmpiW(cached->extension, extension)) {
                victim = i;
                oldest = 0;
                break;
            }
            if (!cached->used) { victim = i; oldest = 0; }
            else if (oldest && cached->used < oldest) {
                oldest = cached->used;
                victim = i;
            }
        }
        ExplorerTypeCacheEntry *cached = &type_cache[victim];
        lstrcpynW(cached->extension, extension, ARRAYSIZE(cached->extension));
        lstrcpynW(cached->name, type_name, ARRAYSIZE(cached->name));
        cached->directory = is_directory;
        cached->used = ++type_cache_clock;
        ReleaseSRWLockExclusive(&type_cache_lock);
    }
}

static int compare_entries(const void *a, const void *b)
{
    const ExplorerEntry *left = a, *right = b;
    bool left_dir = (left->attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    bool right_dir = (right->attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (left_dir != right_dir) return left_dir ? -1 : 1;
    return CompareStringOrdinal(left->name, -1, right->name, -1, TRUE) - CSTR_EQUAL;
}

static DWORD last_error_or(DWORD fallback)
{
    DWORD error = GetLastError();
    return error == ERROR_SUCCESS ? fallback : error;
}

static bool read_drives(ExplorerDirectory *directory, DWORD *error,
                        const volatile LONG *cancel)
{
    DWORD length = GetLogicalDriveStringsW(0, NULL);
    if (!length) {
        *error = last_error_or(ERROR_GEN_FAILURE);
        return false;
    }
    if (length > MAX_PATH) {
        *error = ERROR_INSUFFICIENT_BUFFER;
        return false;
    }
    WCHAR drives[MAX_PATH];
    DWORD copied = GetLogicalDriveStringsW(MAX_PATH, drives);
    if (!copied || copied >= MAX_PATH) {
        *error = last_error_or(ERROR_INSUFFICIENT_BUFFER);
        return false;
    }
    SIZE_T capacity = 0;
    for (const WCHAR *drive = drives; *drive; drive += wcslen(drive) + 1) {
        if (cancellation_requested(cancel)) { *error = ERROR_CANCELLED; return false; }
        ExplorerEntry entry = { .attributes = FILE_ATTRIBUTE_DIRECTORY };
        wcscpy(entry.name, drive);
        set_type_name(&entry, drive);
        ULARGE_INTEGER free_bytes, total;
        if (GetDiskFreeSpaceExW(drive, &free_bytes, &total, NULL)) {
            entry.capacity_known = true;
            entry.free_bytes = free_bytes.QuadPart;
            entry.bytes = total.QuadPart;
        }
        if (!append_entry(directory, &entry, &capacity)) {
            *error = ERROR_NOT_ENOUGH_MEMORY;
            return false;
        }
    }
    *error = ERROR_SUCCESS;
    return true;
}

static bool read_folder(ExplorerDirectory *directory, const WCHAR *path, DWORD *error,
                        const volatile LONG *cancel)
{
    DWORD length = GetFullPathNameW(path, MAX_PATH, directory->path, NULL);
    if (!length) {
        *error = last_error_or(ERROR_GEN_FAILURE);
        return false;
    }
    if (length >= MAX_PATH) {
        *error = ERROR_FILENAME_EXCED_RANGE;
        return false;
    }
    DWORD attributes = GetFileAttributesW(directory->path);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        *error = last_error_or(ERROR_PATH_NOT_FOUND);
        return false;
    }
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        *error = ERROR_DIRECTORY;
        return false;
    }
    WCHAR pattern[MAX_PATH];
    if (!ExplorerJoinPath(pattern, directory->path, L"*")) {
        *error = ERROR_FILENAME_EXCED_RANGE;
        return false;
    }
    WIN32_FIND_DATAW data;
    HANDLE iterator = FindFirstFileW(pattern, &data);
    if (iterator == INVALID_HANDLE_VALUE) {
        DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND) {
            *error = ERROR_SUCCESS;
            return true;
        }
        *error = code == ERROR_SUCCESS ? ERROR_GEN_FAILURE : code;
        return false;
    }
    SIZE_T capacity = 0;
    DWORD scan_error = ERROR_SUCCESS;
    do {
        if (cancellation_requested(cancel)) { scan_error = ERROR_CANCELLED; break; }
        if (!wcscmp(data.cFileName, L".") || !wcscmp(data.cFileName, L"..")) continue;
        ExplorerEntry entry = {
            .attributes = data.dwFileAttributes,
            .bytes = ((ULONGLONG)data.nFileSizeHigh << 32) | data.nFileSizeLow,
            .last_write = data.ftLastWriteTime,
        };
        wcscpy(entry.name, data.cFileName);
        WCHAR full_path[MAX_PATH];
        if (ExplorerJoinPath(full_path, directory->path, data.cFileName))
            set_type_name(&entry, full_path);
        else
            set_type_name(&entry, data.cFileName);
        if (!append_entry(directory, &entry, &capacity)) {
            scan_error = ERROR_NOT_ENOUGH_MEMORY;
            break;
        }
    } while (FindNextFileW(iterator, &data));
    if (!scan_error && GetLastError() != ERROR_NO_MORE_FILES)
        scan_error = last_error_or(ERROR_GEN_FAILURE);
    FindClose(iterator);
    if (scan_error) {
        *error = scan_error;
        return false;
    }
    if (directory->count > 1) qsort(directory->entries, directory->count, sizeof(*directory->entries), compare_entries);
    *error = ERROR_SUCCESS;
    return true;
}

bool ExplorerReadDirectoryCancelable(ExplorerDirectory *directory, const WCHAR *path,
                                     const volatile LONG *cancel)
{
    if (!directory) return false;
    ExplorerDirectory next = {0};
    DWORD error = ERROR_SUCCESS;
    bool read = path && *path ? read_folder(&next, path, &error, cancel)
                              : read_drives(&next, &error, cancel);
    if (read) {
        ExplorerFreeDirectory(directory);
        next.error = ERROR_SUCCESS;
        *directory = next;
    } else {
        ExplorerFreeDirectory(&next);
        directory->error = error == ERROR_SUCCESS ? ERROR_GEN_FAILURE : error;
    }
    return read;
}

bool ExplorerReadDirectory(ExplorerDirectory *directory, const WCHAR *path)
{
    return ExplorerReadDirectoryCancelable(directory, path, NULL);
}

bool ExplorerRefreshDirectory(ExplorerDirectory *directory)
{
    if (!directory) return false;
    WCHAR current_path[MAX_PATH];
    wcscpy(current_path, directory->path);
    return ExplorerReadDirectory(directory, current_path);
}
