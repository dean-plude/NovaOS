/* Bounded JSON catalog reader. A candidate owns its decoded strings and is
 * published only after the entire document and every install path validate. */
#pragma once
/* The App Store (userland/programs/novastore.c) and winget.exe (winget.c)
 * read the same catalog with this parser.  An includer that draws has
 * GdiColor and GDI_C from novaui.h.  uint32_t and bool are C's own, so it
 * goes with windows.h and without. */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifndef GDI_C
typedef unsigned GdiColor;
#define GDI_C(r, g, b) ((GdiColor)((r) << 16 | (g) << 8 | (b)))
#endif

/* What the downloaded file is, and how it is installed */
enum {
    KIND_SETUP,        /* a 64-bit installer (.exe) or a Windows Installer package (.msi) */
    KIND_PORTABLE,     /* the 64-bit program itself: Run it from Downloads */
    KIND_ARCHIVE,      /* a .zip, .7z, .tar.gz, .tar.zst or 7-Zip self-extractor: 7-Zip unpacks it into C:\Programs\<dest> */
};

/* StoreApp.category */
enum { SC_UTILITIES = 1, SC_INTERNET, SC_MEDIA, SC_GRAPHICS, SC_OFFICE, SC_DEVELOPER, SC_RUNTIMES, SC_GAMES };
typedef struct {
    const char *name;
    const char *publisher;
    const char *summary;       /* one line */
    int         category;
    const char *url;           /* the download (the official 64-bit package where there is one) */
    const char *file;          /* saved as C:\Downloads\<file> */
    const char *dest;          /* KIND_ARCHIVE: unpacked into C:\Programs\<dest> */
    const char *exe;           /* installed: C:\Programs\<exe>, or an absolute path
                                * starting with '\'; a "**" component stands for
                                * any folders (archives with a versioned top folder) */
    int         kind;          /* KIND_* */
    unsigned    size_mb;       /* approximate download size */
    const char *note;          /* NovaOS compatibility note */
    const char *label;         /* 1-3 letter tile label */
    GdiColor    color;         /* tile colour */
    const char *system;        /* KIND_ARCHIVE: only these files (space-separated) are
                                * unpacked, and they go into the system folders:
                                * from an x86, x32 or Win32 folder to SysWOW64, others to
                                * System32; "path>name" renames.  Vulkan driver
                                * manifests (*_icd.*.json) among them are registered */
    const char *id;            /* winget's package identifier (winget.exe), or NULL */
    const char *version;       /* the version the download installs, or NULL */
    const char *path;          /* KIND_ARCHIVE: a folder of the program's, under C:\Programs
                                * and inside dest ("Git\\cmd"), added to the system Path
                                * as its own installer would, so that other programs find
                                * it by name (git for Git Extensions), or NULL */
    /* "requires": other catalog entries (by name) the program needs, which
     * Get (and winget) install first; each must name its installed file
     * (exe), so that it is known to be there */
    int         nreq;
    const char *req_name[4];
    int         req[4];        /* their catalog indices */
    /* Schema 2 (catalog-2.json, built by the nightly run): what the nightly
     * app corpus learned about the program; zero/NULL in a schema 1 catalog */
    const char *rating;        /* "Platinum" ... "Borked", or NULL */
    int         nightly;       /* NIGHTLY_*: the latest nightly run's result */
    const char *tested;        /* the day it last passed, YYYY-MM-DD, or NULL */
    unsigned    failed_nights; /* with NIGHTLY_FAILED: nights in a row */
    const char *icon;          /* its pictures' paths under STORE_MEDIA_BASE, or NULL */
    const char *shot;          /* (the first of "screenshots") */
    const char *works, *problems;   /* lines from its compatibility file, or NULL */
    bool        hidden;        /* runtimes and helpers: off the shelves and categories */
} StoreApp;
enum { NIGHTLY_NONE, NIGHTLY_PASSED, NIGHTLY_FAILED };
#define STORE_MAX_REQUIRES 4
#define STORE_QUEUE_MAX 16     /* a program and what it needs, all the way down */

/* Schema 2 holds up to 1024 programs in 2 MiB; schema 1 stays within 256
 * and 512 KiB, the limits of NovaOS releases before schema 2 */
#define STORE_MAX_APPS 1024
#define STORE_JSON_MAX (2048u * 1024u)
#define STORE_V1_MAX_APPS 256
#define STORE_V1_JSON_MAX (512u * 1024u)
#define STORE_CATALOG_PATH "\\Windows\\AppStore\\catalog.json"
/* The nightly run's schema 2 catalog, published beside the badges: read
 * before catalog.json, and fetched first by a refresh from the default channel */
#define STORE_CATALOG2_PATH "\\Windows\\AppStore\\catalog-2.json"
#define STORE_CATALOG2_URL "https://raw.githubusercontent.com/dean-plude/NovaOS/store-badges/catalog-2.json"
#define STORE_DEFAULT_PATH "\\Windows\\AppStore\\default-catalog.json"
#define STORE_CHANNEL_PATH "\\Windows\\AppStore\\catalog-url.txt"
#define STORE_CHANNEL "https://raw.githubusercontent.com/dean-plude/NovaOS/main/userland/store/catalog.json"
/* The nightly app corpus's verdicts (tools/ci/store_badges.py), fetched after
 * each catalog refresh and kept for offline use */
#define STORE_BADGES_MAX (64u * 1024u)
#define STORE_BADGES_PATH "\\Windows\\AppStore\\badges.json"
#define STORE_BADGES_URL "https://raw.githubusercontent.com/dean-plude/NovaOS/store-badges/store-badges.json"
/* Each badge's icon and screenshot: files beside the badges on the same
 * branch (tools/ci/store_badges.py --media), kept in STORE_MEDIA_DIR */
#define STORE_MEDIA_BASE "https://raw.githubusercontent.com/dean-plude/NovaOS/store-badges/"
#define STORE_MEDIA_DIR  "\\Windows\\AppStore\\Media"
#define STORE_MEDIA_MAX  (1024u * 1024u)

typedef struct {
    int count;
    int schema;                /* schema_version: 1 or 2 */
    const char *date, *commit; /* schema 2: the nightly run it comes from, or NULL */
    StoreApp apps[STORE_MAX_APPS];
    char text[];
} StoreCatalog;

typedef struct { char *p, *end; } StoreJson;
static void sj_space(StoreJson *j)
{
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\r' || *j->p == '\n' || *j->p == '\t')) j->p++;
}
static bool sj_take(StoreJson *j, char c)
{
    sj_space(j);
    if (j->p == j->end || *j->p != c) return false;
    j->p++; return true;
}
static int sj_hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static bool sj_u16(StoreJson *j, unsigned *u)
{
    *u = 0;
    for (int i = 0; i < 4; i++) {
        if (j->p == j->end) return false;
        int h = sj_hex(*j->p++);
        if (h < 0) return false;
        *u = (*u << 4) | (unsigned)h;
    }
    return true;
}
static char *sj_string(StoreJson *j)
{
    if (!sj_take(j, '"')) return NULL;
    char *start = j->p, *out = start;
    while (j->p < j->end) {
        unsigned char c = (unsigned char)*j->p++;
        if (c == '"') { *out = 0; return start; }
        if (c < 32) return NULL;
        if (c != '\\') {
            *out++ = (char)c;
            if (c >= 128) {
                int extra = c >= 0xC2 && c <= 0xDF ? 1 : c >= 0xE0 && c <= 0xEF ? 2 : c >= 0xF0 && c <= 0xF4 ? 3 : -1;
                if (extra < 0 || j->end - j->p < extra) return NULL;
                unsigned char next = (unsigned char)*j->p;
                if ((c == 0xE0 && next < 0xA0) || (c == 0xED && next > 0x9F) ||
                    (c == 0xF0 && next < 0x90) || (c == 0xF4 && next > 0x8F)) return NULL;
                while (extra--) {
                    next = (unsigned char)*j->p++;
                    if ((next & 0xC0) != 0x80) return NULL;
                    *out++ = (char)next;
                }
            }
            continue;
        }
        if (j->p == j->end) return NULL;
        c = (unsigned char)*j->p++;
        switch (c) {
        case '"': case '\\': case '/': *out++ = (char)c; break;
        case 'b': *out++ = '\b'; break;
        case 'f': *out++ = '\f'; break;
        case 'n': *out++ = '\n'; break;
        case 'r': *out++ = '\r'; break;
        case 't': *out++ = '\t'; break;
        case 'u': {
            unsigned u, low;
            if (!sj_u16(j, &u) || !u) return NULL;
            if (u >= 0xD800 && u <= 0xDBFF) {
                if (j->end - j->p < 6 || j->p[0] != '\\' || j->p[1] != 'u') return NULL;
                j->p += 2;
                if (!sj_u16(j, &low) || low < 0xDC00 || low > 0xDFFF) return NULL;
                u = 0x10000 + ((u - 0xD800) << 10) + low - 0xDC00;
            } else if (u >= 0xDC00 && u <= 0xDFFF) return NULL;
            if (u < 0x80) *out++ = (char)u;
            else if (u < 0x800) { *out++ = (char)(0xC0 | (u >> 6)); *out++ = (char)(0x80 | (u & 63)); }
            else if (u < 0x10000) {
                *out++ = (char)(0xE0 | (u >> 12)); *out++ = (char)(0x80 | ((u >> 6) & 63)); *out++ = (char)(0x80 | (u & 63));
            } else {
                *out++ = (char)(0xF0 | (u >> 18)); *out++ = (char)(0x80 | ((u >> 12) & 63));
                *out++ = (char)(0x80 | ((u >> 6) & 63)); *out++ = (char)(0x80 | (u & 63));
            }
            break; }
        default: return NULL;
        }
    }
    return NULL;
}
static bool sj_literal(StoreJson *j, const char *s)
{
    sj_space(j);
    size_t n = strlen(s);
    if ((size_t)(j->end - j->p) < n || memcmp(j->p, s, n)) return false;
    j->p += n; return true;
}
static bool sj_uint(StoreJson *j, unsigned *n)
{
    sj_space(j); *n = 0;
    if (j->p == j->end || *j->p < '0' || *j->p > '9') return false;
    bool zero = *j->p == '0';
    do {
        unsigned d = (unsigned)(*j->p++ - '0');
        if (*n > (0xFFFFFFFFu - d) / 10) return false;
        *n = *n * 10 + d;
        if (zero) break;
    } while (j->p < j->end && *j->p >= '0' && *j->p <= '9');
    return true;
}
/* Unknown metadata is ignored, but its JSON syntax must still be valid. */
static bool sj_skip(StoreJson *j, int depth)
{
    sj_space(j);
    if (depth > 16 || j->p == j->end) return false;
    if (*j->p == '"') return sj_string(j) != NULL;
    if (*j->p == '{' || *j->p == '[') {
        bool object = *j->p++ == '{'; char end = object ? '}' : ']';
        if (sj_take(j, end)) return true;
        do {
            if (object && (!sj_string(j) || !sj_take(j, ':'))) return false;
            if (!sj_skip(j, depth + 1)) return false;
            if (sj_take(j, end)) return true;
        } while (sj_take(j, ','));
        return false;
    }
    if (*j->p == 't') return sj_literal(j, "true");
    if (*j->p == 'f') return sj_literal(j, "false");
    if (*j->p == 'n') return sj_literal(j, "null");
    if (*j->p == '-') j->p++;
    /* Skip JSON numbers without imposing the known fields' integer range. */
    if (j->p == j->end || *j->p < '0' || *j->p > '9') return false;
    if (*j->p == '0') j->p++;
    else while (j->p < j->end && *j->p >= '0' && *j->p <= '9') j->p++;
    if (j->p < j->end && *j->p == '.') {
        j->p++; char *s = j->p;
        while (j->p < j->end && *j->p >= '0' && *j->p <= '9') j->p++;
        if (s == j->p) return false;
    }
    if (j->p < j->end && (*j->p == 'e' || *j->p == 'E')) {
        j->p++;
        if (j->p < j->end && (*j->p == '+' || *j->p == '-')) j->p++;
        char *s = j->p;
        while (j->p < j->end && *j->p >= '0' && *j->p <= '9') j->p++;
        if (s == j->p) return false;
    }
    return true;
}
static bool sc_text(const char *s, size_t limit)
{
    if (!s || !*s || strlen(s) > limit) return false;
    for (; *s; s++) if ((unsigned char)*s < 32 || (unsigned char)*s == 127) return false;
    return true;
}
/* An https address: a host (an IPv6 one in brackets) and maybe a port */
static bool sc_url(const char *url)
{
    if (!sc_text(url, 500) || strchr(url, ' ') || strncmp(url, "https://", 8)) return false;
    const char *p = url + 8, *host = p;
    size_t n;
    if (*p == '[') {
        p = strchr(p, ']');
        if (!p) return false;
        n = (size_t)(p++ - host - 1);
    } else {
        p += strcspn(p, "/:?#");
        n = (size_t)(p - host);
    }
    if (!n || n > 127) return false;
    if (*p != ':') return true;
    unsigned v = 0;
    if (*++p < '0' || *p > '9') return false;
    for (; *p >= '0' && *p <= '9'; p++) if ((v = v * 10 + (unsigned)(*p - '0')) > 65535) return false;
    return v != 0;
}
static bool sc_path(const char *s, bool single, bool absolute)
{
    if (!sc_text(s, single ? 180 : 220) || strchr(s, '"') || strchr(s, ':')) return false;
    if (single) for (const char *p = s; *p; p++) if (strchr("\\/<>|*?", *p)) return false;
    if (!absolute && (*s == '\\' || *s == '/')) return false;
    for (const char *p = s; *p;) {
        while (*p == '\\' || *p == '/') p++;
        const char *start = p;
        while (*p && *p != '\\' && *p != '/') p++;
        size_t n = (size_t)(p - start);
        if ((n == 1 && start[0] == '.') || (n == 2 && start[0] == '.' && start[1] == '.')) return false;
    }
    return true;
}
static bool sc_system(const char *s, const char *dest)
{
    if (!s) return true;
    if (!sc_text(s, 480) || !dest) return false;
    while (*s) {
        char token[256]; int n = 0;
        while (*s && *s != ' ') { if (n == (int)sizeof(token) - 1) return false; token[n++] = *s++; }
        token[n] = 0;
        if (*s) s++;
        char *as = strchr(token, '>');
        if (as) { *as++ = 0; if (strchr(as, '>') || !sc_path(as, true, false)) return false; }
        /* Passed to 7-Zip without quotes: no options, whitespace or metacharacters. */
        for (char *p = token; *p; p++)
            if (!( (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
                   (*p >= '0' && *p <= '9') || strchr("\\._-*", *p))) return false;
        if (token[0] == '-' || !sc_path(token, false, false) || strlen(dest) + strlen(token) > 220) return false;
    }
    return true;
}
/* "path": one folder inside the unpacked program (never the system
 * files), spelled with backslashes, that cannot add a second Path entry
 * (';') or a variable ('%') */
static bool sc_search_path(const StoreApp *a)
{
    const char *p = a->path;
    if (!p) return true;
    if (a->kind != KIND_ARCHIVE || a->system || !a->dest || !sc_path(p, false, false)) return false;
    for (const char *c = p; *c; c++) if (strchr("/;%*?<>|", *c)) return false;
    size_t n = strlen(a->dest);
    for (size_t i = 0; i < n; i++) if ((p[i] | 0x20) != (a->dest[i] | 0x20)) return false;
    if (p[n] != '\\' && p[n]) return false;
    return p[strlen(p) - 1] != '\\';
}
/* A winget package identifier: two to eight dot-separated parts of up to
 * 32 characters, none of them blank, a path or wildcard character */
static bool sc_id(const char *s)
{
    if (!sc_text(s, 128)) return false;
    int parts = 1, len = 0;
    for (; *s; s++) {
        if (*s == '.') { if (!len) return false; parts++; len = 0; continue; }
        if (strchr(" \\/:*?\"<>|", *s) || ++len > 32) return false;
    }
    return len && parts >= 2 && parts <= 8;
}
static bool sc_equal(const char *a, const char *b)
{
    while (*a && (*a | 0x20) == (*b | 0x20)) { a++; b++; }
    return !*a && !*b;
}
static bool sb_rating(const char *r)
{
    static const char *ratings[] = { "Platinum", "Gold", "Silver", "Bronze", "Borked" };
    for (int i = 0; i < 5; i++) if (!strcmp(r, ratings[i])) return true;
    return false;
}
/* A picture's path in the badges: "icons/" or "screenshots/", then a name
 * of a-z, 0-9, '.' and '-' ending in ".png" (it becomes a file name) */
static bool sb_media(const char *p)
{
    const char *n = !strncmp(p, "icons/", 6) ? p + 6 : !strncmp(p, "screenshots/", 12) ? p + 12 : NULL;
    size_t len = n ? strlen(n) : 0;
    if (!n || len < 5 || len > 100 || n[0] == '.' || strcmp(n + len - 4, ".png")) return false;
    for (const char *c = n; *c; c++)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '.' || *c == '-')) return false;
    return true;
}
/* Schema 2's nightly fields of an app; false: invalid */
static bool sc_nightly(StoreJson *j, int k, StoreApp *a)
{
    if (k == 8) {                                     /* "hidden" */
        if (sj_literal(j, "true")) a->hidden = true;
        else if (!sj_literal(j, "false")) return false;
        return true;
    }
    if (k == 3) {                                     /* "failed_nights" */
        unsigned n;
        if (!sj_uint(j, &n) || n > 100000) return false;
        a->failed_nights = n; return true;
    }
    if (k == 5) {                                     /* "screenshots": [ "screenshots/..." ... ] */
        if (!sj_take(j, '[')) return false;
        if (sj_take(j, ']')) return true;
        for (int n = 0;; n++) {
            char *v = sj_string(j);
            if (!v || n >= 16 || !sb_media(v) || strncmp(v, "screenshots/", 12)) return false;
            if (!n) a->shot = v;
            if (sj_take(j, ']')) return true;
            if (!sj_take(j, ',')) return false;
        }
    }
    if (sj_literal(j, "null")) return true;
    char *v = sj_string(j);
    if (!v) return false;
    switch (k) {
    case 0: a->rating = v; return sb_rating(v);
    case 1: a->nightly = !strcmp(v, "passed") ? NIGHTLY_PASSED : !strcmp(v, "failed") ? NIGHTLY_FAILED : NIGHTLY_NONE;
            return a->nightly != NIGHTLY_NONE;
    case 2: a->tested = v; return sc_text(v, 40);
    case 4: a->icon = v; return sb_media(v) && !strncmp(v, "icons/", 6);
    case 6: a->works = v; return sc_text(v, 1280);
    case 7: a->problems = v; return sc_text(v, 1280);
    }
    return false;
}
static bool sc_app(StoreJson *j, StoreApp *a, int schema)
{
    static const char *keys[] = { "name", "publisher", "summary", "category", "url", "file", "dest", "exe",
                                 "kind", "size_mb", "note", "label", "color", "system", "id", "version",
                                 "store_category", "path", "requires" };
    /* schema 2 only (schema 1 skips them, as older releases do) */
    static const char *nightly[] = { "rating", "result", "tested", "failed_nights", "icon", "screenshots",
                                     "works", "problems", "hidden" };
    const char *values[18] = {0}; unsigned seen = 0, seen2 = 0;
    a->nreq = 0;
    if (!sj_take(j, '{')) return false;
    do {
        char *key = sj_string(j); if (!key || !sj_take(j, ':')) return false;
        int k = 0; while (k < 19 && strcmp(key, keys[k])) k++;
        int n = 0; while (schema == 2 && k == 19 && n < 9 && strcmp(key, nightly[n])) n++;
        if (schema == 2 && k == 19 && n < 9) {
            if ((seen2 & (1u << n)) || !sc_nightly(j, n, a)) return false;
            seen2 |= 1u << n;
        } else if (k == 19) {
            if (!sj_skip(j, 0)) return false;
        } else if (k == 18) {                          /* "requires": [ "name", ... ] */
            if ((seen & (1u << k)) || !sj_take(j, '[')) return false;
            seen |= 1u << k;
            if (!sj_take(j, ']')) do {
                char *r = a->nreq < STORE_MAX_REQUIRES ? sj_string(j) : NULL;
                if (!sc_text(r, 80)) return false;
                for (int q = 0; q < a->nreq; q++) if (sc_equal(a->req_name[q], r)) return false;
                a->req_name[a->nreq++] = r;
                if (sj_take(j, ']')) break;
                if (!sj_take(j, ',')) return false;
            } while (true);
        } else {
            if (seen & (1u << k)) return false;
            seen |= 1u << k;
            if (k == 9) { if (!sj_uint(j, &a->size_mb) || a->size_mb > 4096) return false; }
            else if ((k == 6 || k == 7 || k >= 13) && sj_literal(j, "null")) values[k] = NULL;
            else if (!(values[k] = sj_string(j))) return false;
        }
        if (sj_take(j, '}')) break;
        if (!sj_take(j, ',')) return false;
    } while (true);
    const unsigned required = 0x1FFFu & ~((1u << 6) | (1u << 7));
    if ((seen & required) != required) return false;
    a->name=values[0]; a->publisher=values[1]; a->summary=values[2]; a->url=values[4];
    a->file=values[5]; a->dest=values[6]; a->exe=values[7]; a->note=values[10]; a->label=values[11]; a->system=values[13];
    a->id=values[14]; a->version=values[15]; a->path=values[17];
    static const char *categories[] = { "", "utilities", "internet", "media", "graphics", "office", "developer", "runtimes",
                                        "games" };
    /* schema 2's "category" may be "games" (schema 1 keeps "store_category" for it) */
    int ncat = schema == 2 ? 9 : 8;
    a->category = 1;
    while (a->category < ncat && strcmp(values[3], categories[a->category])) a->category++;
    if (a->category == ncat) return false;
    /* "store_category": where the redesigned App Store files the program, when
     * that is a category older NovaOS releases (which refuse an unknown
     * "category" but skip an unknown key) do not have: "games" */
    if (values[16]) {
        a->category = 1;
        while (a->category < 9 && strcmp(values[16], categories[a->category])) a->category++;
        if (a->category == 9) return false;
    }
    if (!strcmp(values[8], "setup")) a->kind = KIND_SETUP;
    else if (!strcmp(values[8], "portable")) a->kind = KIND_PORTABLE;
    else if (!strcmp(values[8], "archive")) a->kind = KIND_ARCHIVE;
    else return false;
    if (!sc_text(a->name, 80) || !sc_text(a->publisher, 100) || !sc_text(a->summary, 320) ||
        !sc_text(a->note, 512) || !sc_text(a->label, 4) || !sc_url(a->url) ||
        !sc_path(a->file, true, false) || strchr(a->file, '*') || strchr(a->file, '?') ||
        (a->dest && (!sc_path(a->dest, true, false) || strchr(a->dest, '*') || strchr(a->dest, '?'))) ||
        (a->exe && !sc_path(a->exe, false, true)) ||
        (a->id && !sc_id(a->id)) || (a->version && !sc_text(a->version, 64)) ||
        (a->kind == KIND_ARCHIVE && !a->dest) || (a->system && a->kind != KIND_ARCHIVE) || !sc_system(a->system, a->dest) ||
        !sc_search_path(a)) return false;
    const char *color = values[12];
    if (strlen(color) != 7 || color[0] != '#') return false;
    unsigned rgb = 0;
    for (int i = 1; i < 7; i++) { int h = sj_hex(color[i]); if (h < 0) return false; rgb = (rgb << 4) | (unsigned)h; }
    a->color = GDI_C((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
    return true;
}
/* Each "requires" names another entry that has an installed file (exe),
 * and no program needs itself, however far down */
static bool sc_cycle(const StoreCatalog *c, int i, int *state)
{
    if (state[i] == 1) return true;
    if (state[i] == 2) return false;
    state[i] = 1;
    for (int q = 0; q < c->apps[i].nreq; q++) if (sc_cycle(c, c->apps[i].req[q], state)) return true;
    state[i] = 2;
    return false;
}
static bool sc_requires(StoreCatalog *c)
{
    for (int i = 0; i < c->count; i++) {
        StoreApp *a = &c->apps[i];
        for (int q = 0; q < a->nreq; q++) {
            int r = 0;
            while (r < c->count && !sc_equal(c->apps[r].name, a->req_name[q])) r++;
            if (r == c->count || r == i || !c->apps[r].exe) return false;
            a->req[q] = r;
        }
    }
    static int state[STORE_MAX_APPS];
    memset(state, 0, sizeof(state));
    for (int i = 0; i < c->count; i++) if (sc_cycle(c, i, state)) return false;
    return true;
}
static StoreCatalog *store_catalog_parse(const char *data, uint32_t len)
{
    if (!data || !len || len > STORE_JSON_MAX || memchr(data, 0, len)) return NULL;
    StoreCatalog *c = calloc(1, sizeof(*c) + len + 1); if (!c) return NULL;
    memcpy(c->text, data, len);
    StoreJson j = { c->text, c->text + len }; unsigned seen = 0, version = 0;
    if (!sj_take(&j, '{')) goto bad;
    do {
        char *key = sj_string(&j); if (!key || !sj_take(&j, ':')) goto bad;
        if (!strcmp(key, "schema_version")) {
            /* first, so that "apps" is read by its rules */
            if (seen || !sj_uint(&j, &version) || (version != 1 && version != 2)) goto bad;
            seen |= 1; c->schema = (int)version;
        } else if (c->schema == 2 && (!strcmp(key, "date") || !strcmp(key, "commit"))) {
            unsigned bit = key[0] == 'd' ? 4 : 8;
            char *v = sj_string(&j);
            if ((seen & bit) || !sc_text(v, 40)) goto bad;
            seen |= bit;
            if (bit == 4) c->date = v; else c->commit = v;
        } else if (!strcmp(key, "apps")) {
            if (!(seen & 1) || (seen & 2) || !sj_take(&j, '[')) goto bad;
            seen |= 2;
            int max = c->schema == 2 ? STORE_MAX_APPS : STORE_V1_MAX_APPS;
            if (!sj_take(&j, ']')) do {
                if (c->count == max || !sc_app(&j, &c->apps[c->count], c->schema)) goto bad;
                for (int i = 0; i < c->count; i++)
                    if (sc_equal(c->apps[i].name, c->apps[c->count].name) ||
                        sc_equal(c->apps[i].file, c->apps[c->count].file) ||
                        (c->apps[i].id && c->apps[c->count].id &&
                         sc_equal(c->apps[i].id, c->apps[c->count].id))) goto bad;
                c->count++;
                if (sj_take(&j, ']')) break;
                if (!sj_take(&j, ',')) goto bad;
            } while (true);
        } else if (!sj_skip(&j, 0)) goto bad;
        if (sj_take(&j, '}')) break;
        if (!sj_take(&j, ',')) goto bad;
    } while (true);
    sj_space(&j);
    if ((seen & 3) != 3 || j.p != j.end || (c->schema == 1 && len > STORE_V1_JSON_MAX) || !sc_requires(c)) goto bad;
    return c;
bad:
    free(c); return NULL;
}

/* The programs to install before catalog entry @i, each after what it needs
 * in turn, leaving out those @installed finds; with @sevenzip >= 0 (7-Zip's
 * entry, when it is missing) 7-Zip comes first if any of them, or @i, is an
 * archive.  Returns how many went into @out */
static int sc_visit(const StoreCatalog *c, int i, bool (*installed)(const StoreApp *), int *out, int n, int cap, int depth)
{
    for (int q = 0; q < c->apps[i].nreq && depth < STORE_QUEUE_MAX; q++) {
        int r = c->apps[i].req[q], seen = 0;
        for (int k = 0; k < n; k++) if (out[k] == r) seen = 1;
        if (seen || installed(&c->apps[r])) continue;
        n = sc_visit(c, r, installed, out, n, cap, depth + 1);
        if (n < cap) out[n++] = r;
    }
    return n;
}
static int store_requirements(const StoreCatalog *c, int i, bool (*installed)(const StoreApp *), int sevenzip,
                              int *out, int cap)
{
    int n = sc_visit(c, i, installed, out, 0, cap, 0);
    bool archive = c->apps[i].kind == KIND_ARCHIVE;
    for (int k = 0; k < n; k++) if (out[k] == sevenzip) sevenzip = -1;
    for (int k = 0; k < n; k++) if (c->apps[out[k]].kind == KIND_ARCHIVE) archive = true;
    if (sevenzip >= 0 && sevenzip != i && archive && n < cap) {
        for (int k = n; k > 0; k--) out[k] = out[k - 1];
        out[0] = sevenzip; n++;
    }
    return n;
}

/* -----------------------------------------------------------------------
 * Nightly badges: { "schema_version": 1, "date": "...", "commit": "...",
 * "apps": [ { "name": "...", "result": "passed"|"failed", "rating": "...",
 *             "icon": "icons/NAME.HASH.png", "screenshot": "screenshots/NAME.HASH.png" } ] }
 * (icon and screenshot are optional; older releases skip them)
 * ----------------------------------------------------------------------- */
enum { BADGE_PASSED, BADGE_FAILED };

typedef struct {
    const char *name;          /* the program's App Store name */
    int         result;        /* BADGE_* in the latest nightly corpus run */
    const char *rating;        /* docs/compatibility.md's rating, or NULL */
    const char *icon;          /* its icon's path under STORE_MEDIA_BASE, or NULL */
    const char *shot;          /* its screenshot's, or NULL */
} StoreBadge;

typedef struct {
    int count;
    const char *date;          /* the nightly run's day, YYYY-MM-DD */
    const char *commit;        /* the commit it tested */
    StoreBadge badges[STORE_MAX_APPS];
    char text[];
} StoreBadges;

static bool sb_badge(StoreJson *j, StoreBadge *b)
{
    static const char *const keys[] = { "name", "result", "rating", "icon", "screenshot" };
    const char *result = NULL; unsigned seen = 0;
    b->rating = b->icon = b->shot = NULL;
    if (!sj_take(j, '{')) return false;
    do {
        char *key = sj_string(j); if (!key || !sj_take(j, ':')) return false;
        int k = 0;
        while (k < 5 && strcmp(key, keys[k])) k++;
        if (k == 5) { if (!sj_skip(j, 0)) return false; }
        else {
            if (seen & (1u << k)) return false;
            seen |= 1u << k;
            if (k >= 2 && sj_literal(j, "null")) { /* (none) */ }
            else {
                char *v = sj_string(j); if (!v) return false;
                if (k == 0) b->name = v; else if (k == 1) result = v; else if (k == 2) b->rating = v;
                else if (k == 3) b->icon = v; else b->shot = v;
            }
        }
        if (sj_take(j, '}')) break;
        if (!sj_take(j, ',')) return false;
    } while (true);
    if ((seen & 3) != 3 || !sc_text(b->name, 80) || (b->rating && !sb_rating(b->rating))) return false;
    if ((b->icon && (!sb_media(b->icon) || strncmp(b->icon, "icons/", 6))) ||
        (b->shot && (!sb_media(b->shot) || strncmp(b->shot, "screenshots/", 12)))) return false;
    if (!strcmp(result, "passed")) b->result = BADGE_PASSED;
    else if (!strcmp(result, "failed")) b->result = BADGE_FAILED;
    else return false;
    return true;
}
static StoreBadges *store_badges_parse(const char *data, uint32_t len)
{
    if (!data || !len || len > STORE_BADGES_MAX || memchr(data, 0, len)) return NULL;
    StoreBadges *c = calloc(1, sizeof(*c) + len + 1); if (!c) return NULL;
    memcpy(c->text, data, len);
    StoreJson j = { c->text, c->text + len }; unsigned seen = 0, version = 0;
    if (!sj_take(&j, '{')) goto bad;
    do {
        char *key = sj_string(&j); if (!key || !sj_take(&j, ':')) goto bad;
        if (!strcmp(key, "schema_version")) {
            if ((seen & 1) || !sj_uint(&j, &version) || version != 1) goto bad;
            seen |= 1;
        } else if (!strcmp(key, "date") || !strcmp(key, "commit")) {
            unsigned bit = key[0] == 'd' ? 2 : 4;
            char *v = sj_string(&j);
            if ((seen & bit) || !sc_text(v, 40)) goto bad;
            seen |= bit;
            if (bit == 2) c->date = v; else c->commit = v;
        } else if (!strcmp(key, "apps")) {
            if ((seen & 8) || !sj_take(&j, '[')) goto bad;
            seen |= 8;
            if (!sj_take(&j, ']')) do {
                if (c->count == STORE_MAX_APPS || !sb_badge(&j, &c->badges[c->count])) goto bad;
                for (int i = 0; i < c->count; i++)
                    if (sc_equal(c->badges[i].name, c->badges[c->count].name)) goto bad;
                c->count++;
                if (sj_take(&j, ']')) break;
                if (!sj_take(&j, ',')) goto bad;
            } while (true);
        } else if (!sj_skip(&j, 0)) goto bad;
        if (sj_take(&j, '}')) break;
        if (!sj_take(&j, ',')) goto bad;
    } while (true);
    sj_space(&j);
    if (seen != 15 || j.p != j.end) goto bad;
    return c;
bad:
    free(c); return NULL;
}
/* A schema 2 catalog's badges: each program the nightly run tested, with
 * its result, rating and pictures (pointing into @c, so they go with it);
 * NULL for a schema 1 catalog or one without a nightly run */
static StoreBadges *store_badges_of(const StoreCatalog *c)
{
    if (!c || c->schema != 2 || !c->date || !c->commit) return NULL;
    StoreBadges *b = calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->date = c->date; b->commit = c->commit;
    for (int i = 0; i < c->count; i++) {
        const StoreApp *a = &c->apps[i];
        if (a->nightly == NIGHTLY_NONE) continue;
        StoreBadge *e = &b->badges[b->count++];
        e->name = a->name; e->rating = a->rating; e->icon = a->icon; e->shot = a->shot;
        e->result = a->nightly == NIGHTLY_PASSED ? BADGE_PASSED : BADGE_FAILED;
    }
    return b;
}
/* @name's badge, or NULL when the nightly corpus does not test it */
static const StoreBadge *store_badge(const StoreBadges *c, const char *name)
{
    for (int i = 0; c && i < c->count; i++)
        if (sc_equal(c->badges[i].name, name)) return &c->badges[i];
    return NULL;
}

/* -----------------------------------------------------------------------
 * Installed programs: the App Store and winget.exe keep one record per
 * program, HKLM\SOFTWARE\NovaOS\WinGet\Packages\<id>, whose Version says
 * what is installed; a catalog entry with a newer "version" is an update
 * ----------------------------------------------------------------------- */
#define STORE_PACKAGES_KEY "SOFTWARE\\NovaOS\\WinGet\\Packages"

/* @a's identifier there: its winget id, or Store.<name> (letters, digits, +-_) */
static void store_app_id(const StoreApp *a, char *out, size_t cap)
{
    size_t n = 0;
    const char *src = a->id ? a->id : "Store.";
    for (; *src && n + 1 < cap; src++) out[n++] = *src;
    for (const char *p = a->id ? "" : a->name; *p && n + 1 < cap; p++)
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
            *p == '+' || *p == '-' || *p == '_')
            out[n++] = *p;
    if (cap) out[n] = 0;
}

/* Versions in winget's order: numbers part by part ("1.10" > "1.9"), a
 * leading "v" ignored, and a part's suffix sorting before none
 * ("1.0-beta" < "1.0"); <0, 0 or >0 */
static int store_version_cmp(const char *a, const char *b)
{
    while (*a || *b) {
        if (*a == 'v' || *a == 'V') a++;
        if (*b == 'v' || *b == 'V') b++;
        unsigned long long x = 0, y = 0;
        bool dx = *a >= '0' && *a <= '9', dy = *b >= '0' && *b <= '9';
        while (*a >= '0' && *a <= '9') x = x * 10 + (unsigned)(*a++ - '0');
        while (*b >= '0' && *b <= '9') y = y * 10 + (unsigned)(*b++ - '0');
        if (x != y) return x < y ? -1 : 1;
        if (dx != dy) return dx ? 1 : -1;
        const char *ea = a, *eb = b;
        while (*ea && *ea != '.') ea++;
        while (*eb && *eb != '.') eb++;
        size_t la = (size_t)(ea - a), lb = (size_t)(eb - b);
        if (la || lb) {
            if (!la) return 1;
            if (!lb) return -1;
            for (size_t k = 0; k < la && k < lb; k++) {
                char ca = a[k] >= 'A' && a[k] <= 'Z' ? (char)(a[k] + 32) : a[k];
                char cb = b[k] >= 'A' && b[k] <= 'Z' ? (char)(b[k] + 32) : b[k];
                if (ca != cb) return ca < cb ? -1 : 1;
            }
            if (la != lb) return la < lb ? -1 : 1;
        }
        a = ea; b = eb;
        if (*a == '.') a++;
        if (*b == '.') b++;
    }
    return 0;
}
