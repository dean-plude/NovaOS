/* Win32 adapter for the shared catalog validation and data model. */
#pragma once

#ifndef GDI_C
typedef unsigned GdiColor;
#define GDI_C(r, g, b) ((GdiColor)((r) << 16 | (g) << 8 | (b)))
#endif
#define RAMFS_PATH_MAX 256
static void *kzalloc(size_t n) { return calloc(1, n); }
static void kfree(void *p) { free(p); }
/* The kernel's URL check (net/http.c): a scheme, a host, a port */
static bool NetParseUrl(const char *url, char *host, int host_cap, UINT16 *port, char *path, int path_cap, bool *https)
{
    const char *p = url;
    *https = !strncmp(p, "https://", 8);
    *port = *https ? 443 : 80;
    if (*https) p += 8; else if (!strncmp(p, "http://", 7)) p += 7; else return false;
    int n = 0;
    while (*p && *p != '/' && *p != ':' && *p != '?' && *p != '#') { if (n >= host_cap - 1) return false; host[n++] = *p++; }
    host[n] = 0;
    if (!n) return false;
    if (*p == ':') {
        unsigned v = 0;
        for (p++; *p >= '0' && *p <= '9'; p++) v = v * 10 + (unsigned)(*p - '0');
        if (!v || v > 65535) return false;
        *port = (UINT16)v;
    }
    snprintf(path, (size_t)path_cap, "%s%s", *p == '/' ? "" : "/", p);
    return true;
}
#include "../../kernel/apps/store_catalog.h"

/* Keep the same prefix and recursive directory patterns as the stock Store.
 * The result is a concrete file path suitable for CreateProcess. */
static bool store_find_file(const char *base, const char *pattern, char found[MAX_PATH], unsigned depth)
{
    pattern += strspn(pattern, "\\/");
    if (!*pattern) {
        DWORD attrs = GetFileAttributesA(base);
        if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY)) return false;
        strcpy(found, base);
        return true;
    }
    size_t length = strcspn(pattern, "\\/");
    const char *rest = pattern + length;
    bool recursive = length == 2 && !strncmp(pattern, "**", 2);
    char path[MAX_PATH];
    if (pattern[length - 1] != '*') {
        int n = snprintf(path, sizeof(path), "%s\\%.*s", base, (int)length, pattern);
        return n >= 0 && n < (int)sizeof(path) && store_find_file(path, rest, found, depth);
    }
    if (recursive && store_find_file(base, rest, found, depth)) return true;
    if (depth >= 6) return false;
    int n = snprintf(path, sizeof(path), "%s\\*", base);
    if (n < 0 || n >= (int)sizeof(path)) return false;
    WIN32_FIND_DATAA entry;
    HANDLE search = FindFirstFileA(path, &entry);
    if (search == INVALID_HANDLE_VALUE) return false;
    bool resolved = false;
    do {
        if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (entry.dwFileAttributes & 0x400 /* FILE_ATTRIBUTE_REPARSE_POINT */) ||
            !strcmp(entry.cFileName, ".") || !strcmp(entry.cFileName, "..")) continue;
        if (!recursive && _strnicmp(entry.cFileName, pattern, length - 1)) continue;
        n = snprintf(path, sizeof(path), "%s\\%s", base, entry.cFileName);
        if (n >= 0 && n < (int)sizeof(path))
            resolved = store_find_file(path, recursive ? pattern : rest, found, depth + 1);
    } while (!resolved && FindNextFileA(search, &entry));
    FindClose(search);
    return resolved;
}

static bool store_downloaded(const StoreApp *app, char path[MAX_PATH])
{
    return store_find_file("C:\\Downloads", app->file, path, 0);
}

static bool store_installed(const StoreApp *app, char path[MAX_PATH])
{
    char fallback[MAX_PATH];
    if (!path) path = fallback;
    if (app->exe) {
        const char *base = strspn(app->exe, "\\/") ? "C:" : "C:\\Programs";
        return store_find_file(base, app->exe, path, 0);
    }
    return app->kind == KIND_PORTABLE && store_downloaded(app, path);
}

typedef enum {
    STORE_REFRESH_OK,
    STORE_REFRESH_BADGES_KEPT,
    STORE_REFRESH_FAILED,
    STORE_REFRESH_BAD_URL,
    STORE_REFRESH_BAD_JSON,
    STORE_REFRESH_WRITE_FAILED,
} StoreRefreshResult;

#define STORE_DOWNLOAD_LIMIT (1024u * 1024u * 1024u)
typedef enum {
    STORE_DOWNLOAD_OK,
    STORE_DOWNLOAD_FAILED,
    STORE_DOWNLOAD_CANCELLED,
    STORE_DOWNLOAD_TOO_LARGE,
} StoreDownloadResult;
