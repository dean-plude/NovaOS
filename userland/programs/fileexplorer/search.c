#include "search.h"
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define EXPLORER_SEARCH_MAX_DEPTH 64

typedef struct {
    WCHAR path[MAX_PATH];
    unsigned depth;
} SearchFolder;

typedef struct {
    SearchFolder *items;
    SIZE_T count;
    SIZE_T capacity;
} FolderStack;

static DWORD error_or(DWORD fallback)
{
    DWORD error = GetLastError();
    return error == ERROR_SUCCESS ? fallback : error;
}

static BOOL cancelled(const ExplorerSearch *search, const volatile BOOL *flag)
{
    return search->cancelled || (flag && *flag);
}

static BOOL name_matches(LPCWSTR name, LPCWSTR query)
{
    SIZE_T name_length = wcslen(name), query_length = wcslen(query);
    if (!query_length || query_length > name_length) return FALSE;
    for (SIZE_T offset = 0; offset + query_length <= name_length; ++offset) {
        if (CompareStringOrdinal(name + offset, (int)query_length,
                                 query, (int)query_length, TRUE) == CSTR_EQUAL)
            return TRUE;
    }
    return FALSE;
}

static BOOL push_folder(FolderStack *stack, LPCWSTR path, unsigned depth)
{
    if (stack->count == stack->capacity) {
        SIZE_T next = stack->capacity ? stack->capacity * 2 : 32;
        if (next < stack->capacity || next > SIZE_MAX / sizeof(*stack->items)) return FALSE;
        SearchFolder *items = realloc(stack->items, next * sizeof(*items));
        if (!items) return FALSE;
        stack->items = items;
        stack->capacity = next;
    }
    SearchFolder *folder = &stack->items[stack->count++];
    if (wcslen(path) >= MAX_PATH) {
        --stack->count;
        return FALSE;
    }
    wcscpy(folder->path, path);
    folder->depth = depth;
    return TRUE;
}

static void remember_error(ExplorerSearch *search, DWORD error);

static BOOL append_result(ExplorerSearch *search, LPCWSTR folder,
                          const WIN32_FIND_DATAW *data)
{
    if (search->count >= EXPLORER_SEARCH_MAX_RESULTS) {
        search->truncated = TRUE;
        return FALSE;
    }
    if (search->count >= SIZE_MAX / sizeof(*search->results)) return FALSE;
    ExplorerSearchResult *results = realloc(search->results,
        (search->count + 1) * sizeof(*search->results));
    if (!results) return FALSE;
    search->results = results;
    ExplorerSearchResult *result = &search->results[search->count];
    memset(result, 0, sizeof(*result));
    if (!ExplorerJoinPath(result->path, folder, data->cFileName)) {
        remember_error(search, ERROR_FILENAME_EXCED_RANGE);
        return FALSE;
    }
    wcscpy(result->entry.name, data->cFileName);
    result->entry.attributes = data->dwFileAttributes;
    result->entry.bytes = ((ULONGLONG)data->nFileSizeHigh << 32) | data->nFileSizeLow;
    result->entry.last_write = data->ftLastWriteTime;
    ++search->count;
    return TRUE;
}

static void remember_error(ExplorerSearch *search, DWORD error)
{
    if (search->error == ERROR_SUCCESS)
        search->error = error == ERROR_SUCCESS ? ERROR_GEN_FAILURE : error;
}

void ExplorerFreeSearch(ExplorerSearch *search)
{
    if (!search) return;
    free(search->results);
    memset(search, 0, sizeof(*search));
}

BOOL ExplorerSearchRun(ExplorerSearch *search, LPCWSTR root, LPCWSTR query,
                       BOOL include_hidden, const volatile BOOL *cancel)
{
    if (!search) return FALSE;
    ExplorerFreeSearch(search);
    if (!root || !*root || !query || !*query) {
        search->error = ERROR_INVALID_PARAMETER;
        return FALSE;
    }

    WCHAR full_root[MAX_PATH];
    DWORD length = GetFullPathNameW(root, MAX_PATH, full_root, NULL);
    if (!length || length >= MAX_PATH) {
        search->error = length >= MAX_PATH ? ERROR_FILENAME_EXCED_RANGE : error_or(ERROR_PATH_NOT_FOUND);
        return FALSE;
    }
    DWORD attributes = GetFileAttributesW(full_root);
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        search->error = attributes == INVALID_FILE_ATTRIBUTES ? error_or(ERROR_PATH_NOT_FOUND) : ERROR_DIRECTORY;
        return FALSE;
    }

    FolderStack folders = {0};
    if (!push_folder(&folders, full_root, 0)) {
        search->error = ERROR_NOT_ENOUGH_MEMORY;
        return FALSE;
    }
    BOOL root_read = TRUE;
    while (folders.count && !cancelled(search, cancel)) {
        SearchFolder folder = folders.items[--folders.count];
        WCHAR pattern[MAX_PATH];
        if (!ExplorerJoinPath(pattern, folder.path, L"*")) {
            remember_error(search, ERROR_FILENAME_EXCED_RANGE);
            if (folder.depth == 0) root_read = FALSE;
            continue;
        }
        WIN32_FIND_DATAW data;
        HANDLE iterator = FindFirstFileW(pattern, &data);
        if (iterator == INVALID_HANDLE_VALUE) {
            DWORD code = GetLastError();
            if (code != ERROR_FILE_NOT_FOUND && code != ERROR_NO_MORE_FILES) {
                remember_error(search, code);
                if (folder.depth == 0) root_read = FALSE;
            }
            continue;
        }

        do {
            if (cancelled(search, cancel)) break;
            if (!wcscmp(data.cFileName, L".") || !wcscmp(data.cFileName, L"..")) continue;
            if (!include_hidden &&
                (data.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)))
                continue;
            if (++search->visited > EXPLORER_SEARCH_MAX_VISITED) {
                search->truncated = TRUE;
                break;
            }
            BOOL is_directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            WCHAR result_path[MAX_PATH];
            BOOL has_result_path = ExplorerJoinPath(result_path, folder.path,
                                                    data.cFileName);
            if (!has_result_path) {
                remember_error(search, ERROR_FILENAME_EXCED_RANGE);
            } else if ((name_matches(data.cFileName, query) ||
                        name_matches(result_path, query)) &&
                !append_result(search, folder.path, &data)) {
                if (!search->truncated) remember_error(search, ERROR_NOT_ENOUGH_MEMORY);
                break;
            }
            if (is_directory && !(data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                if (folder.depth >= EXPLORER_SEARCH_MAX_DEPTH) {
                    search->truncated = TRUE;
                    continue;
                }
                WCHAR child[MAX_PATH];
                if (!ExplorerJoinPath(child, folder.path, data.cFileName) ||
                    !push_folder(&folders, child, folder.depth + 1))
                    remember_error(search, ERROR_NOT_ENOUGH_MEMORY);
            }
        } while (FindNextFileW(iterator, &data));

        DWORD scan_error = GetLastError();
        FindClose(iterator);
        if (!cancelled(search, cancel) && !search->truncated && scan_error != ERROR_NO_MORE_FILES)
            remember_error(search, scan_error);
        if (search->truncated) break;
    }
    free(folders.items);
    if (cancel && *cancel) search->cancelled = TRUE;
    if (search->cancelled && search->error == ERROR_SUCCESS) search->error = ERROR_CANCELLED;
    return root_read;
}
