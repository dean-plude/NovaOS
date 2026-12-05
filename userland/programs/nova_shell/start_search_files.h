/* File search runs off the Start window's message loop. */
#pragma once

__declspec(dllimport) HRESULT WINAPI SHGetKnownFolderPath(REFGUID, DWORD, HANDLE, LPWSTR *);

enum { START_FILE_RESULTS = 9, START_FILE_SEARCH_TIMER = 4, START_FILE_SEARCH_MS = 120 };

typedef struct {
    WCHAR path[MAX_PATH];
    int score;
    BOOL directory;
} StartFileResult;

typedef struct {
    volatile LONG refs, cancelled, done;
    WCHAR query[START_QUERY_CAPACITY];
    StartFileResult results[START_FILE_RESULTS];
    unsigned count;
} StartFileQuery;

static StartFileQuery *file_query;
static BOOL file_search_pending;
static StartFileResult file_results[START_FILE_RESULTS];
static unsigned file_result_count;

static BOOL file_query_cancelled(StartFileQuery *job)
{
    return InterlockedCompareExchange(&job->cancelled, 0, 0) != 0;
}

static void release_file_query(StartFileQuery *job)
{
    if (InterlockedDecrement(&job->refs) == 0) HeapFree(GetProcessHeap(), 0, job);
}

static BOOL search_join_path(WCHAR path[MAX_PATH], LPCWSTR dir, LPCWSTR name)
{
    int length = lstrlenW(dir), tail = lstrlenW(name);
    BOOL slash = length && dir[length - 1] != L'\\';
    if (length + slash + tail >= MAX_PATH) return FALSE;
    lstrcpyW(path, dir);
    if (slash) path[length++] = L'\\';
    lstrcpyW(path + length, name);
    return TRUE;
}

static LPCWSTR path_name(LPCWSTR path)
{
    LPCWSTR name = wcsrchr(path, L'\\');
    return name && name[1] ? name + 1 : path;
}

static void add_file_match(StartFileQuery *job, LPCWSTR path, BOOL directory)
{
    int quality = search_match(path_name(path), job->query);
    if (quality < 0) return;
    int score = (directory ? 30 : 40) + quality;
    unsigned index = 0;
    while (index < job->count && job->results[index].score <= score) ++index;
    if (index >= START_FILE_RESULTS) return;
    for (unsigned i = 0; i < job->count; ++i)
        if (!lstrcmpiW(path, job->results[i].path)) return;
    if (job->count < START_FILE_RESULTS) ++job->count;
    memmove(&job->results[index + 1], &job->results[index], (job->count - index - 1) * sizeof(*job->results));
    StartFileResult *result = &job->results[index];
    lstrcpyW(result->path, path);
    result->score = score;
    result->directory = directory;
}

static void scan_search_directory(StartFileQuery *job, LPCWSTR dir, int depth, BOOL root_files_only)
{
    WCHAR pattern[MAX_PATH];
    if (file_query_cancelled(job) || !search_join_path(pattern, dir, L"*")) return;
    WIN32_FIND_DATAW entry;
    HANDLE find = FindFirstFileW(pattern, &entry);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        if (file_query_cancelled(job)) break;
        DWORD excluded = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | 0x400 /* FILE_ATTRIBUTE_REPARSE_POINT */;
        if (entry.cFileName[0] == L'.' || (entry.dwFileAttributes & excluded)) continue;
        BOOL directory = (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (root_files_only && directory) continue;
        WCHAR path[MAX_PATH];
        if (!search_join_path(path, dir, entry.cFileName)) continue;
        add_file_match(job, path, directory);
        if (directory && depth < 6) scan_search_directory(job, path, depth + 1, FALSE);
    } while (FindNextFileW(find, &entry));
    FindClose(find);
}

static BOOL profile_contains(LPCWSTR profile, LPCWSTR path)
{
    int length = lstrlenW(profile);
    return lstrlenW(path) > length && CompareStringOrdinal(profile, length, path, length, TRUE) == CSTR_EQUAL &&
           (profile[length - 1] == L'\\' || path[length] == L'\\');
}

static DWORD WINAPI scan_start_files(void *parameter)
{
    StartFileQuery *job = parameter;
    WCHAR profile[MAX_PATH];
    DWORD length = GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
    if (length >= 3 && length < MAX_PATH && profile[1] == L':' && profile[2] == L'\\') {
        static const GUID downloads = {0x374de290, 0x123f, 0x4565, {0x91, 0x64, 0x39, 0xc4, 0x92, 0x5e, 0x46, 0x7b}};
        static const struct { LPCWSTR folder; int csidl; } scopes[] = {
            {L"Desktop", 0x10}, {L"Documents", 0x05}, {L"Downloads", -1}, {L"Pictures", 0x27},
            {L"Music", 0x0d}, {L"Videos", 0x0e}, {L"Personal", 0}, {L"Projects", 0},
        };
        scan_search_directory(job, profile, 0, TRUE);
        for (unsigned i = 0; i < sizeof(scopes) / sizeof(*scopes) && !file_query_cancelled(job); ++i) {
            WCHAR path[MAX_PATH];
            BOOL known = FALSE;
            if (scopes[i].csidl == -1) {
                LPWSTR folder = NULL;
                if (SUCCEEDED(SHGetKnownFolderPath(&downloads, 0, NULL, &folder)) && folder &&
                    lstrlenW(folder) < MAX_PATH) {
                    lstrcpyW(path, folder);
                    known = TRUE;
                }
                if (folder) CoTaskMemFree(folder);
            } else if (scopes[i].csidl) {
                known = SUCCEEDED(SHGetFolderPathW(NULL, scopes[i].csidl, NULL, 0, path));
            }
            /* Some known folders still report the legacy first account's C: path. */
            if ((!known || !profile_contains(profile, path)) && !search_join_path(path, profile, scopes[i].folder))
                continue;
            DWORD attributes = GetFileAttributesW(path);
            if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & 0x400))
                continue;
            add_file_match(job, path, TRUE);
            scan_search_directory(job, path, 1, FALSE);
        }
    }
    InterlockedExchange(&job->done, 1);
    release_file_query(job);
    return 0;
}

static void reset_file_search(HWND hwnd, BOOL request)
{
    file_result_count = 0;
    file_search_pending = request;
    if (file_query) InterlockedExchange(&file_query->cancelled, 1);
    if (file_query || request) SetTimer(hwnd, START_FILE_SEARCH_TIMER, START_FILE_SEARCH_MS, NULL);
    else KillTimer(hwnd, START_FILE_SEARCH_TIMER);
}

static void destroy_file_search(HWND hwnd)
{
    KillTimer(hwnd, START_FILE_SEARCH_TIMER);
    file_search_pending = FALSE;
    file_result_count = 0;
    if (!file_query) return;
    InterlockedExchange(&file_query->cancelled, 1);
    release_file_query(file_query);
    file_query = NULL;
}

static void poll_file_search(HWND hwnd)
{
    if (file_query && InterlockedCompareExchange(&file_query->done, 0, 0)) {
        if (!file_query_cancelled(file_query)) {
            file_result_count = file_query->count;
            memcpy(file_results, file_query->results, file_result_count * sizeof(*file_results));
            InvalidateRect(hwnd, NULL, FALSE);
        }
        release_file_query(file_query);
        file_query = NULL;
    }
    if (!file_query && file_search_pending) {
        file_search_pending = FALSE;
        file_query = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*file_query));
        if (file_query) {
            file_query->refs = 2;
            lstrcpyW(file_query->query, query);
            HANDLE thread = CreateThread(NULL, 0, scan_start_files, file_query, 0, NULL);
            if (thread) CloseHandle(thread);
            else {
                HeapFree(GetProcessHeap(), 0, file_query);
                file_query = NULL;
            }
        }
    }
    if (!file_query) KillTimer(hwnd, START_FILE_SEARCH_TIMER);
}
