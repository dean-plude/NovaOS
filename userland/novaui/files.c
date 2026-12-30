/*
 * files.c — novaui.dll's files and clipboard: what an app's own code would
 * ask Windows for, in UTF-8 (novaui.h)
 */
#include <windows.h>
#include <stdbool.h>
#include <string.h>
#include "surface.h"

__declspec(dllimport) HRESULT WINAPI SHGetFolderPathW(HWND, int, HANDLE, DWORD, LPWSTR);
#define CSIDL_PERSONAL 5                                   /* Documents */

#define PATH_W 1024                                        /* novaui.h's UI_PATH_MAX */

static bool wide(const char *s, WCHAR *w) { return MultiByteToWideChar(CP_UTF8, 0, s, -1, w, PATH_W) > 0; }
static bool utf8(const WCHAR *w, char *s, int cap) { return WideCharToMultiByte(CP_UTF8, 0, w, -1, s, cap, NULL, NULL) > 0; }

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

bool UiDocuments(char *path, int cap)
{
    WCHAR w[MAX_PATH];
    return SHGetFolderPathW(NULL, CSIDL_PERSONAL, NULL, 0, w) == S_OK && utf8(w, path, cap);
}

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
