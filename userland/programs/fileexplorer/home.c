/* Recent items are resolved from the user's actual ShellLink documents. */
#include "home.h"

#include <objbase.h>
#include <string.h>
#include <wchar.h>
#include <shellapi.h>

static const GUID home_clsid_shelllink = {0x00021401, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const GUID home_iid_shelllink = {0x000214f9, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const GUID home_iid_persistfile = {0x0000010b, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};

typedef HRESULT (STDMETHODCALLTYPE *HomeGetPath)(IUnknown *, LPWSTR, int, WIN32_FIND_DATAW *, DWORD);
typedef HRESULT (STDMETHODCALLTYPE *HomeLoad)(IUnknown *, LPCWSTR, DWORD);

static bool has_lnk_extension(LPCWSTR name)
{
    size_t length = wcslen(name);
    return length >= 4 && CompareStringOrdinal(name + length - 4, 4, L".lnk", 4, TRUE) == CSTR_EQUAL;
}

static LPCWSTR leaf_name(LPCWSTR path)
{
    LPCWSTR leaf = path;
    for (LPCWSTR p = path; *p; ++p)
        if (*p == L'\\' || *p == L'/') leaf = p + 1;
    return leaf;
}

static void insert_recent(ExplorerHome *home, const ExplorerRecentEntry *entry)
{
    SIZE_T position = home->count;
    for (SIZE_T i = 0; i < home->count; ++i) {
        if (CompareStringOrdinal(home->entries[i].path, -1, entry->path, -1, TRUE) == CSTR_EQUAL) {
            if (CompareFileTime(&entry->updated, &home->entries[i].updated) <= 0) return;
            position = i;
            memmove(&home->entries[i], &home->entries[i + 1],
                    (home->count - i - 1) * sizeof(home->entries[0]));
            --home->count;
            break;
        }
    }
    while (position && CompareFileTime(&entry->updated, &home->entries[position - 1].updated) > 0)
        --position;
    if (position >= EXPLORER_RECENT_LIMIT) return;
    if (home->count < EXPLORER_RECENT_LIMIT) ++home->count;
    memmove(&home->entries[position + 1], &home->entries[position],
            (home->count - position - 1) * sizeof(home->entries[0]));
    home->entries[position] = *entry;
}

bool ExplorerHomeReadRecent(ExplorerHome *home)
{
    if (!home) return false;
    ExplorerHome next = {0};
    WCHAR folder[MAX_PATH], pattern[MAX_PATH];
    HRESULT hr = SHGetFolderPathW(NULL, CSIDL_RECENT, NULL, 0, folder);
    if (FAILED(hr)) {
        next.error = (DWORD)hr;
        home->error = next.error;
        return false;
    }
    int written = swprintf(pattern, MAX_PATH, L"%ls\\*.lnk", folder);
    if (written <= 0 || written >= MAX_PATH) {
        home->error = ERROR_BUFFER_OVERFLOW;
        return false;
    }
    WIN32_FIND_DATAW entry;
    HANDLE search = FindFirstFileW(pattern, &entry);
    if (search == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            *home = next;
            return true;
        }
        home->error = error;
        return false;
    }

    HRESULT init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    bool uninitialize = SUCCEEDED(init);
    IUnknown *link = NULL, *persist = NULL;
    HRESULT create = CoCreateInstance(&home_clsid_shelllink, NULL, CLSCTX_INPROC_SERVER,
                                      &home_iid_shelllink, (void **)&link);
    if (SUCCEEDED(create) && link)
        create = link->lpVtbl->QueryInterface(link, &home_iid_persistfile, (void **)&persist);
    if (FAILED(create) || !link || !persist) {
        next.error = (DWORD)create;
        if (persist) persist->lpVtbl->Release(persist);
        if (link) link->lpVtbl->Release(link);
        if (uninitialize) CoUninitialize();
        FindClose(search);
        home->error = next.error;
        return false;
    }

    HomeGetPath get_path = (HomeGetPath)(*(void ***)link)[3];
    HomeLoad load = (HomeLoad)(*(void ***)persist)[5];
    do {
        if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !has_lnk_extension(entry.cFileName)) continue;
        WCHAR shortcut[MAX_PATH];
        written = swprintf(shortcut, MAX_PATH, L"%ls\\%ls", folder, entry.cFileName);
        if (written <= 0 || written >= MAX_PATH || FAILED(load(persist, shortcut, 0))) continue;
        ExplorerRecentEntry candidate = {.updated = entry.ftLastWriteTime};
        if (FAILED(get_path(link, candidate.path, MAX_PATH, NULL, 0)) || !candidate.path[0]) continue;
        candidate.attributes = GetFileAttributesW(candidate.path);
        if (candidate.attributes == INVALID_FILE_ATTRIBUTES) continue;
        lstrcpynW(candidate.name, leaf_name(candidate.path), MAX_PATH);
        insert_recent(&next, &candidate);
    } while (FindNextFileW(search, &entry));

    persist->lpVtbl->Release(persist);
    link->lpVtbl->Release(link);
    if (uninitialize) CoUninitialize();
    FindClose(search);
    *home = next;
    return true;
}
