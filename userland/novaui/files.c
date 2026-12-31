/*
 * files.c — novaui.dll's files and clipboard: what an app's own code would
 * ask Windows for, in UTF-8 (novaui.h)
 */
#include <windows.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "surface.h"

__declspec(dllimport) HRESULT WINAPI SHGetFolderPathW(HWND, int, HANDLE, DWORD, LPWSTR);
#define CSIDL_PERSONAL   0x05                              /* Documents */
#define CSIDL_MYPICTURES 0x27

#define PATH_W 1024                                        /* novaui.h's UI_PATH_MAX */

static bool wide(const char *s, WCHAR *w) { return MultiByteToWideChar(CP_UTF8, 0, s, -1, w, PATH_W) > 0; }
static bool utf8(const WCHAR *w, char *s, int cap) { return WideCharToMultiByte(CP_UTF8, 0, w, -1, s, cap, NULL, NULL) > 0; }

bool UiHasArg(const char *name)
{
    size_t n = strlen(name);
    for (const WCHAR *p = GetCommandLineW(); *p; p++) {
        size_t i = 0;
        if ((*p != '/' && *p != '-') || p == GetCommandLineW() || (p[-1] != ' ' && p[-1] != '\t')) continue;
        while (i < n && p[1 + i] < 0x80 && (p[1 + i] | 0x20) == (name[i] | 0x20)) i++;
        if (i == n && (!p[1 + n] || p[1 + n] == ' ' || p[1 + n] == '\t')) return true;
    }
    return false;
}

bool UiFileArg(char *path, int cap)
{
    const WCHAR *p = GetCommandLineW();
    bool quoted = false;
    for (; *p && (quoted || (*p != ' ' && *p != '\t')); p++)  /* the program's name */
        if (*p == '"') quoted = !quoted;
    while (*p == ' ' || *p == '\t') p++;
    WCHAR name[PATH_W], full[PATH_W];
    int n = 0;
    if (*p == '"') {
        for (p++; *p && *p != '"' && n < PATH_W - 1; p++) name[n++] = *p;
    } else {
        for (; *p && n < PATH_W - 1; p++) name[n++] = *p;  /* a name with spaces needs no quotes, as in Windows' Notepad */
        while (n > 0 && (name[n - 1] == ' ' || name[n - 1] == '\t')) n--;
    }
    name[n] = 0;
    if (!n) return false;
    DWORD k = GetFullPathNameW(name, PATH_W, full, NULL);
    return k > 0 && k < PATH_W && utf8(full, path, cap);
}

bool UiFileExists(const char *path)
{
    WCHAR w[PATH_W];
    return wide(path, w) && GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES;
}

int UiFileRead(const char *path, void *buf, unsigned cap, unsigned long long *size)
{
    WCHAR w[PATH_W];
    if (!wide(path, w)) return -1;
    HANDLE f = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return -1;
    LARGE_INTEGER whole;
    int got = -1;
    if (GetFileSizeEx(f, &whole)) {
        DWORD n = 0;
        got = 0;
        while ((unsigned)got < cap) {
            if (!ReadFile(f, (char *)buf + got, cap - (unsigned)got, &n, NULL)) { got = -1; break; }
            if (!n) break;
            got += (int)n;
        }
        if (size) *size = (unsigned long long)whole.QuadPart;
    }
    CloseHandle(f);
    return got;
}

bool UiFileWrite(const char *path, const void *data, unsigned len)
{
    WCHAR w[PATH_W];
    if (!wide(path, w)) return false;
    HANDLE f = CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD n = 0;
    bool ok = (!len || (WriteFile(f, data, len, &n, NULL) && n == len)) && SetEndOfFile(f);
    return CloseHandle(f) && ok;
}

void *UiFileLoad(const char *path, unsigned max, unsigned *len)
{
    unsigned long long size = 0;
    char none;
    if (UiFileRead(path, &none, 0, &size) < 0 || size > max) return NULL;
    char *p = nui_alloc(size ? size : 1, 0);
    int n = p ? UiFileRead(path, p, (unsigned)size, NULL) : -1;
    if (n < 0) { nui_release(p); return NULL; }
    *len = (unsigned)n;
    return p;
}

void UiPathJoin(char *out, int cap, const char *dir, const char *name)
{
    size_t n = strlen(dir);
    snprintf(out, (size_t)cap, "%s%s%s", dir, n && dir[n - 1] == '\\' ? "" : "\\", name);
}

typedef struct { char name[768]; unsigned long long size, mtime; bool dir; } UiDirEntry;   /* novaui.h's */

int UiDirList(const char *dir, UiDirEntry **out)
{
    char all[PATH_W + 4];
    WCHAR w[PATH_W];
    WIN32_FIND_DATAW d;
    *out = NULL;
    UiPathJoin(all, sizeof(all), dir, "*");
    if (!wide(all, w)) return -1;
    HANDLE h = FindFirstFileW(w, &d);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : -1;
    UiDirEntry *list = NULL;
    int n = 0, cap = 0;
    do {
        if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
        if (n == cap) {
            int more = cap ? cap * 2 : 32;
            UiDirEntry *l = nui_alloc((size_t)more * sizeof(*l), 0);
            if (!l) break;                                 /* (shows what fits) */
            if (n) memcpy(l, list, (size_t)n * sizeof(*l));
            nui_release(list);
            list = l;
            cap = more;
        }
        UiDirEntry *e = &list[n];
        if (!utf8(d.cFileName, e->name, sizeof(e->name))) continue;
        e->size = (unsigned long long)d.nFileSizeHigh << 32 | d.nFileSizeLow;
        e->mtime = (unsigned long long)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime;
        e->dir = (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        n++;
    } while (FindNextFileW(h, &d));
    FindClose(h);
    *out = list;
    return n;
}

static bool folder(int csidl, char *path, int cap)
{
    WCHAR w[MAX_PATH];
    return SHGetFolderPathW(NULL, csidl, NULL, 0, w) == S_OK && utf8(w, path, cap);
}

bool UiDocuments(char *path, int cap) { return folder(CSIDL_PERSONAL, path, cap); }
bool UiPictures(char *path, int cap)  { return folder(CSIDL_MYPICTURES, path, cap); }

const char *UiFileName(const char *path)
{
    const char *b = strrchr(path, '\\');
    return b ? b + 1 : path;
}

/* -----------------------------------------------------------------------
 * The clipboard
 * ----------------------------------------------------------------------- */
void UiClipSetText(const char *s, unsigned len)
{
    /* LF -> CR LF, as the clipboard's text has it */
    char *t = nui_alloc(2ull * len + 1, 0);
    if (!t) return;
    unsigned n = 0;
    for (unsigned i = 0; i < len; i++) {
        if (s[i] == '\n' && !(i && s[i - 1] == '\r')) t[n++] = '\r';
        t[n++] = s[i];
    }
    int k = n ? MultiByteToWideChar(CP_UTF8, 0, t, (int)n, NULL, 0) : 0;
    HGLOBAL m = GlobalAlloc(GMEM_MOVEABLE, ((SIZE_T)k + 1) * sizeof(WCHAR));
    WCHAR *w = m ? GlobalLock(m) : NULL;
    if (w) {
        if (k) MultiByteToWideChar(CP_UTF8, 0, t, (int)n, w, k);
        w[k] = 0;
        GlobalUnlock(m);
        if (OpenClipboard(NULL)) {
            EmptyClipboard();
            if (SetClipboardData(CF_UNICODETEXT, m)) m = NULL;   /* the clipboard's now */
            CloseClipboard();
        }
    }
    if (m) GlobalFree(m);
    nui_release(t);
}

char *UiClipGetText(unsigned *len)
{
    if (!OpenClipboard(NULL)) return NULL;
    char *s = NULL;
    HANDLE m = GetClipboardData(CF_UNICODETEXT);
    const WCHAR *w = m ? GlobalLock(m) : NULL;
    if (w) {
        int k = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
        if (k > 0) s = nui_alloc((unsigned)k, 0);
        if (s) WideCharToMultiByte(CP_UTF8, 0, w, -1, s, k, NULL, NULL);
        if (s && len) *len = (unsigned)k - 1;
        GlobalUnlock(m);
    }
    CloseClipboard();
    return s;
}

void UiFree(void *p) { nui_release(p); }
