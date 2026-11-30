/* Recent documents are ordinary shortcuts in the user's Recent folder. */
#pragma once

#include <objbase.h>

enum { START_RECENT_LIMIT = 6 };

typedef struct {
    WCHAR target[MAX_PATH];
    FILETIME updated;
    HICON icon;
} StartRecent;

static StartRecent recent[START_RECENT_LIMIT];
static unsigned recent_count;

/* IShellLinkW and IPersistFile are returned by the registered COM class. */
static const GUID recent_shelllink = {0x00021401, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const GUID recent_iid_link = {0x000214f9, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const GUID recent_iid_file = {0x0000010b, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};

typedef HRESULT (STDMETHODCALLTYPE *RecentPath)(IUnknown *, LPWSTR, int, WIN32_FIND_DATAW *, DWORD);
typedef HRESULT (STDMETHODCALLTYPE *RecentLoad)(IUnknown *, LPCWSTR, DWORD);

static void free_recent(void)
{
    for (unsigned i = 0; i < recent_count; ++i)
        if (recent[i].icon) DestroyIcon(recent[i].icon);
    recent_count = 0;
}

static void insert_recent(const StartRecent *entry)
{
    unsigned duplicate = recent_count;
    for (unsigned i = 0; i < recent_count; ++i) {
        if (lstrcmpiW(recent[i].target, entry->target)) continue;
        if (CompareFileTime(&entry->updated, &recent[i].updated) <= 0) return;
        duplicate = i;
        break;
    }
    if (duplicate < recent_count) {
        memmove(&recent[duplicate], &recent[duplicate + 1], (recent_count - duplicate - 1) * sizeof(*recent));
        --recent_count;
    }
    unsigned i = 0;
    while (i < recent_count && CompareFileTime(&entry->updated, &recent[i].updated) <= 0) ++i;
    if (i >= START_RECENT_LIMIT) return;
    if (recent_count < START_RECENT_LIMIT) ++recent_count;
    memmove(&recent[i + 1], &recent[i], (recent_count - i - 1) * sizeof(*recent));
    recent[i] = *entry;
}

static void scan_recent(void)
{
    free_recent();
    WCHAR path[MAX_PATH], pattern[MAX_PATH];
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_RECENT, NULL, 0, path))) return;
    int written = swprintf(pattern, MAX_PATH, L"%ls\\*.lnk", path);
    if (written <= 0 || written >= MAX_PATH) return;
    WIN32_FIND_DATAW entry;
    HANDLE search = FindFirstFileW(pattern, &entry);
    if (search == INVALID_HANDLE_VALUE) return;
    HRESULT init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IUnknown *link = NULL, *file = NULL;
    if (SUCCEEDED(CoCreateInstance(&recent_shelllink, NULL, CLSCTX_INPROC_SERVER, &recent_iid_link, (void **)&link)) &&
        SUCCEEDED(link->lpVtbl->QueryInterface(link, &recent_iid_file, (void **)&file))) {
        RecentPath get_path = (RecentPath)(*(void ***)link)[3];   /* IShellLinkW::GetPath */
        RecentLoad load = (RecentLoad)(*(void ***)file)[5];      /* IPersistFile::Load */
        do {
            if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !ends_with(entry.cFileName, L".lnk")) continue;
            if (recent_count == START_RECENT_LIMIT &&
                CompareFileTime(&entry.ftLastWriteTime, &recent[recent_count - 1].updated) < 0) continue;
            WCHAR shortcut[MAX_PATH];
            written = swprintf(shortcut, MAX_PATH, L"%ls\\%ls", path, entry.cFileName);
            if (written <= 0 || written >= MAX_PATH || FAILED(load(file, shortcut, 0))) continue;
            StartRecent candidate = {.updated = entry.ftLastWriteTime};
            if (FAILED(get_path(link, candidate.target, MAX_PATH, NULL, 0)) || !candidate.target[0] ||
                GetFileAttributesW(candidate.target) == INVALID_FILE_ATTRIBUTES) continue;
            insert_recent(&candidate);
        } while (FindNextFileW(search, &entry));
    }
    if (file) file->lpVtbl->Release(file);
    if (link) link->lpVtbl->Release(link);
    if (SUCCEEDED(init)) CoUninitialize();
    FindClose(search);
    for (unsigned i = 0; i < recent_count; ++i) recent[i].icon = path_icon(recent[i].target);
}

static void launch_recent(HWND window, unsigned index)
{
    LPCWSTR path = recent[index].target;
    DWORD attributes = GetFileAttributesW(path);
    if (attributes == INVALID_FILE_ATTRIBUTES) return;
    SHELLEXECUTEINFOW open = {.cbSize = sizeof(open), .hwnd = window, .lpVerb = L"open",
                             .lpFile = path, .nShow = SW_SHOWNORMAL};
    if (ShellExecuteExW(&open)) {
        ShowWindow(window, SW_HIDE);
        return;
    }
    LPCWSTR handler;
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) handler = apps[1].executable;
    else if (ends_with(path, L".png") || ends_with(path, L".ico") || ends_with(path, L".cur"))
        handler = SYSTEM_DIR L"photos.exe";
    else if (ends_with(path, L".txt") || ends_with(path, L".md") || ends_with(path, L".log") ||
             ends_with(path, L".ini") || ends_with(path, L".c") || ends_with(path, L".h"))
        handler = apps[2].executable;
    else return;

    /* Quote one argument, including any backslashes immediately before its closing quote. */
    WCHAR argument[2 * MAX_PATH + 2];
    LPCWSTR first = path;
    WCHAR *end = argument;
    *end++ = L'"';
    for (; *path; ++path) {
        if (*path == L'"') return;
        *end++ = *path;
    }
    for (; path > first && path[-1] == L'\\'; --path) *end++ = L'\\';
    *end++ = L'"';
    *end = 0;
    open.lpFile = handler;
    open.lpParameters = argument;
    if (ShellExecuteExW(&open)) ShowWindow(window, SW_HIDE);
}
