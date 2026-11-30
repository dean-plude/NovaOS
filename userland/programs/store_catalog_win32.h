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
