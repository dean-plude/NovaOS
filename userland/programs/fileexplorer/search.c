#include "search.h"
#include <shellapi.h>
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

typedef enum {
    SEARCH_MATCH_NAME_PATH,
    SEARCH_MATCH_NAME,
    SEARCH_MATCH_PATH,
    SEARCH_MATCH_TYPE
} SearchMatchMode;

static BOOL query_matches(SearchMatchMode mode, LPCWSTR term, LPCWSTR name,
                          LPCWSTR path, const WIN32_FIND_DATAW *data)
{
    if (mode == SEARCH_MATCH_NAME) return name_matches(name, term);
    if (mode == SEARCH_MATCH_PATH) return name_matches(path, term);
    if (mode == SEARCH_MATCH_TYPE) {
        if (data->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            return name_matches(L"File folder", term);
        const WCHAR *extension = wcsrchr(name, L'.');
        if (extension && name_matches(extension, term)) return TRUE;
        SHFILEINFOW info = {0};
        return SHGetFileInfoW(path, data->dwFileAttributes, &info, sizeof(info),
                              SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES) &&
               info.szTypeName[0] && name_matches(info.szTypeName, term);
    }
    return name_matches(name, term) || name_matches(path, term);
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

static BOOL make_result(ExplorerSearchResult *result, LPCWSTR folder,
                        const WIN32_FIND_DATAW *data)
{
    memset(result, 0, sizeof(*result));
    if (!ExplorerJoinPath(result->path, folder, data->cFileName)) return FALSE;
    wcscpy(result->entry.name, data->cFileName);
    result->entry.attributes = data->dwFileAttributes;
    result->entry.bytes = ((ULONGLONG)data->nFileSizeHigh << 32) | data->nFileSizeLow;
    result->entry.last_write = data->ftLastWriteTime;
    return TRUE;
}

static BOOL accumulate_result(void *context, const ExplorerSearchResult *result,
                              DWORD *callback_error)
{
    ExplorerSearch *search = context;
    if (!search || !result || !callback_error) return FALSE;
    if (search->count >= SIZE_MAX / sizeof(*search->results)) {
        *callback_error = ERROR_NOT_ENOUGH_MEMORY;
        return FALSE;
    }
    ExplorerSearchResult *results = realloc(search->results,
        (search->count + 1) * sizeof(*search->results));
    if (!results) {
        *callback_error = ERROR_NOT_ENOUGH_MEMORY;
        return FALSE;
    }
    search->results = results;
    search->results[search->count] = *result;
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

static BOOL search_run(ExplorerSearch *search, LPCWSTR root, LPCWSTR query,
                       BOOL include_hidden, const volatile BOOL *cancel,
                       ExplorerSearchResultCallback callback, void *context)
{
    if (!search) return FALSE;
    ExplorerFreeSearch(search);
    if (!root || !*root || !query || !*query || !callback) {
        search->error = ERROR_INVALID_PARAMETER;
        return FALSE;
    }

    SearchMatchMode match_mode = SEARCH_MATCH_NAME_PATH;
    LPCWSTR term = query;
    if (wcslen(query) >= 5 && CompareStringOrdinal(query, 5, L"type:", 5, TRUE) == CSTR_EQUAL) {
        match_mode = SEARCH_MATCH_TYPE;
        term += 5;
    } else if (wcslen(query) >= 5 && CompareStringOrdinal(query, 5, L"path:", 5, TRUE) == CSTR_EQUAL) {
        match_mode = SEARCH_MATCH_PATH;
        term += 5;
    } else if (wcslen(query) >= 5 && CompareStringOrdinal(query, 5, L"name:", 5, TRUE) == CSTR_EQUAL) {
        match_mode = SEARCH_MATCH_NAME;
        term += 5;
    }
    if (!*term) {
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
    BOOL stop_traversal = FALSE;
    while (folders.count && !cancelled(search, cancel) && !stop_traversal) {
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
            } else if (query_matches(match_mode, term, data.cFileName,
                                     result_path, &data)) {
                if (search->count >= EXPLORER_SEARCH_MAX_RESULTS) {
                    search->truncated = TRUE;
                    break;
                }
                ExplorerSearchResult result;
                if (!make_result(&result, folder.path, &data)) {
                    remember_error(search, ERROR_FILENAME_EXCED_RANGE);
                    continue;
                }
                DWORD callback_error = ERROR_SUCCESS;
                if (!callback(context, &result, &callback_error)) {
                    if (callback_error != ERROR_SUCCESS) {
                        remember_error(search, callback_error);
                    } else {
                        search->cancelled = TRUE;
                        if (search->error == ERROR_SUCCESS)
                            search->error = ERROR_CANCELLED;
                    }
                    stop_traversal = TRUE;
                    break;
                }
                ++search->count;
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
        if (!cancelled(search, cancel) && !stop_traversal && !search->truncated &&
            scan_error != ERROR_NO_MORE_FILES)
            remember_error(search, scan_error);
        if (search->truncated || stop_traversal) break;
    }
    free(folders.items);
    if (cancel && *cancel) search->cancelled = TRUE;
    if (search->cancelled && search->error == ERROR_SUCCESS) search->error = ERROR_CANCELLED;
    return root_read;
}

BOOL ExplorerSearchRunStreaming(ExplorerSearch *search, LPCWSTR root, LPCWSTR query,
                                BOOL include_hidden, const volatile BOOL *cancel,
                                ExplorerSearchResultCallback callback, void *context)
{
    return search_run(search, root, query, include_hidden, cancel, callback, context);
}

BOOL ExplorerSearchRun(ExplorerSearch *search, LPCWSTR root, LPCWSTR query,
                       BOOL include_hidden, const volatile BOOL *cancel)
{
    return search_run(search, root, query, include_hidden, cancel,
                      accumulate_result, search);
}
