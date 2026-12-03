#include "icon_set.h"

typedef struct GpBitmap GpBitmap;
typedef struct {
    UINT32 version;
    void *debug_callback;
    BOOL suppress_threads, suppress_codecs;
} IconGdiplusStartupInput;

__declspec(dllimport) INT WINAPI GdiplusStartup(ULONG_PTR *, const IconGdiplusStartupInput *, void *);
__declspec(dllimport) void WINAPI GdiplusShutdown(ULONG_PTR);
__declspec(dllimport) INT WINAPI GdipCreateBitmapFromFile(const WCHAR *, GpBitmap **);
__declspec(dllimport) INT WINAPI GdipCreateHICONFromBitmap(GpBitmap *, HICON *);
__declspec(dllimport) INT WINAPI GdipDisposeImage(GpBitmap *);

static const WCHAR key[] = L"Software\\NovaOS\\Personalization";

static const LPCWSTR names[] = {
    L"terminal", L"file-explorer", L"notepad", L"settings", L"calendar", L"web", L"app-store", L"photos",
    L"install-novaos", L"welcome", L"folder", L"folder-documents", L"folder-downloads",
    L"folder-pictures", L"folder-projects", L"file", L"this-pc",
};

BOOL ShellIconSetPath(WCHAR path[MAX_PATH], LPCWSTR directory, LPCWSTR name)
{
    if (lstrlenW(directory) + lstrlenW(name) + 1 >= MAX_PATH) return FALSE;
    lstrcpyW(path, directory);
    lstrcatW(path, L"\\");
    lstrcatW(path, name);
    return TRUE;
}

BOOL ShellIconSetKnownFile(LPCWSTR name)
{
    int length = lstrlenW(name);
    if (length < 5 || length >= 32 ||
        (lstrcmpiW(name + length - 4, L".ico") && lstrcmpiW(name + length - 4, L".png"))) return FALSE;
    WCHAR stem[32];
    lstrcpynW(stem, name, length - 3);
    for (unsigned i = 0; i < ARRAYSIZE(names); ++i)
        if (!lstrcmpiW(stem, names[i])) return TRUE;
    return FALSE;
}

BOOL ShellIconSetIsPack(LPCWSTR directory)
{
    WCHAR pattern[MAX_PATH];
    if (!ShellIconSetPath(pattern, directory, L"*")) return FALSE;
    WIN32_FIND_DATAW entry;
    HANDLE search = FindFirstFileW(pattern, &entry);
    if (search == INVALID_HANDLE_VALUE) return FALSE;
    BOOL valid = FALSE;
    do {
        if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && ShellIconSetKnownFile(entry.cFileName)) {
            valid = TRUE;
            break;
        }
    } while (FindNextFileW(search, &entry));
    FindClose(search);
    return valid;
}

static BOOL valid_name(LPCWSTR set)
{
    if (!lstrcmpW(set, L".") || !lstrcmpW(set, L"..")) return FALSE;
    for (; *set; ++set)
        if (*set == L'\\' || *set == L'/' || *set == L':' || *set == L'*' || *set == L'?') return FALSE;
    return TRUE;
}

BOOL ShellIconSetRead(WCHAR set[MAX_PATH])
{
    DWORD bytes = MAX_PATH * sizeof(WCHAR);
    set[MAX_PATH - 1] = 0;
    LSTATUS status = RegGetValueW(HKEY_CURRENT_USER, key, L"IconSet", RRF_RT_REG_SZ, NULL, set, &bytes);
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
        lstrcpyW(set, L"Beam");
        return TRUE;
    }
    if (status == ERROR_SUCCESS && bytes >= sizeof(WCHAR) && valid_name(set)) return TRUE;
    return FALSE;
}

BOOL ShellIconSetWrite(LPCWSTR set)
{
    return valid_name(set) && RegSetKeyValueW(HKEY_CURRENT_USER, key, L"IconSet", REG_SZ,
                                              set, (lstrlenW(set) + 1) * sizeof(WCHAR)) == ERROR_SUCCESS;
}

BOOL ShellIconSetTrack(WCHAR current[MAX_PATH])
{
    WCHAR set[MAX_PATH];
    if (!ShellIconSetRead(set) || !lstrcmpiW(set, current)) return FALSE;
    lstrcpyW(current, set);
    return TRUE;
}

static HICON load_png(LPCWSTR path)
{
    HICON icon = NULL;
    ULONG_PTR token;
    const IconGdiplusStartupInput startup = {.version = 1};
    if (GdiplusStartup(&token, &startup, NULL) != 0) return NULL;
    GpBitmap *bitmap;
    if (GdipCreateBitmapFromFile(path, &bitmap) == 0) {
        GdipCreateHICONFromBitmap(bitmap, &icon);
        GdipDisposeImage(bitmap);
    }
    GdiplusShutdown(token);
    return icon;
}

HICON ShellIconSetFile(LPCWSTR path, int size)
{
    int length = lstrlenW(path);
    if (length < 4) return NULL;
    if (!lstrcmpiW(path + length - 4, L".png")) return load_png(path);
    if (!lstrcmpiW(path + length - 4, L".ico"))
        return LoadImageW(NULL, path, IMAGE_ICON, size, size, LR_LOADFROMFILE);
    return NULL;
}

HICON ShellIconSetAsset(LPCWSTR directory, LPCWSTR filename, int size)
{
    WCHAR path[MAX_PATH];
    if (!ShellIconSetPath(path, directory, filename)) return NULL;
    HICON icon = ShellIconSetFile(path, size);
    int length = lstrlenW(path);
    if (icon || length < 4 || lstrcmpiW(path + length - 4, L".ico")) return icon;
    lstrcpyW(path + length - 4, L".png");
    DWORD attributes = GetFileAttributesW(path);
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY) ? load_png(path) : NULL;
}

HICON ShellIconSetStock(LPCWSTR set, LPCWSTR beam_path, int size)
{
    LPCWSTR leaf = beam_path;
    for (LPCWSTR p = beam_path; *p; ++p)
        if (*p == L'\\' || *p == L'/') leaf = p + 1;
    if (!lstrcmpiW(set, L"Beam")) {
        HICON icon = ShellIconSetFile(beam_path, size);
        if (icon) return icon;
    } else if (*set && valid_name(set)) {
        WCHAR directory[MAX_PATH];
        if (ShellIconSetPath(directory, SHELL_ICON_SET_ROOT, set)) {
            HICON icon = ShellIconSetAsset(directory, leaf, size);
            if (icon) return icon;
        }
    }
    HICON builtin = ShellIconSetBuiltin(leaf, size);
    return builtin ? builtin : ShellIconSetFile(beam_path, size);
}
