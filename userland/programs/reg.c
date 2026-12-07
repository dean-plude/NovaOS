/*
 * reg.exe — the registry console tool.
 *
 *   reg query  KEY [/v NAME | /ve] [/s]
 *   reg add    KEY [/v NAME | /ve] [/t TYPE] [/d DATA] [/s SEP] [/f]
 *   reg delete KEY [/v NAME | /ve | /va] [/f]
 *   reg export KEY FILE [/y]
 *   reg import FILE
 *
 * KEY starts with a root: HKLM, HKCU, HKCR, HKU, HKCC (or the long names).
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <wchar.h>
#include <wctype.h>

static const struct { const char *s, *l; HKEY k; } roots[] = {
    { "HKLM", "HKEY_LOCAL_MACHINE",  HKEY_LOCAL_MACHINE },
    { "HKCU", "HKEY_CURRENT_USER",   HKEY_CURRENT_USER },
    { "HKCR", "HKEY_CLASSES_ROOT",   HKEY_CLASSES_ROOT },
    { "HKU",  "HKEY_USERS",          HKEY_USERS },
    { "HKCC", "HKEY_CURRENT_CONFIG", HKEY_CURRENT_CONFIG },
};

static const struct { const char *name; DWORD type; } types[] = {
    { "REG_NONE", REG_NONE }, { "REG_SZ", REG_SZ }, { "REG_EXPAND_SZ", REG_EXPAND_SZ },
    { "REG_BINARY", REG_BINARY }, { "REG_DWORD", REG_DWORD }, { "REG_DWORD_BIG_ENDIAN", REG_DWORD_BIG_ENDIAN },
    { "REG_LINK", REG_LINK }, { "REG_MULTI_SZ", REG_MULTI_SZ }, { "REG_QWORD", REG_QWORD },
};

static const char *type_name(DWORD t)
{
    for (size_t i = 0; i < sizeof types / sizeof *types; i++) if (types[i].type == t) return types[i].name;
    return "REG_UNKNOWN";
}

static int usage(void)
{
    fprintf(stderr,
        "usage: reg query  KEY [/v NAME | /ve] [/s]\n"
        "       reg add    KEY [/v NAME | /ve] [/t TYPE] [/d DATA] [/s SEP] [/f]\n"
        "       reg delete KEY [/v NAME | /ve | /va] [/f]\n"
        "       reg export KEY FILE [/y]\n"
        "       reg import FILE\n"
        "KEY is ROOT\\path, ROOT one of HKLM HKCU HKCR HKU HKCC\n");
    return 1;
}

static int fail(LSTATUS e, const char *what)
{
    if (e == ERROR_FILE_NOT_FOUND)
        fprintf(stderr, "ERROR: The system was unable to find the specified registry key or value.\n");
    else if (e == ERROR_ACCESS_DENIED)
        fprintf(stderr, "ERROR: Access is denied.\n");
    else
        fprintf(stderr, "ERROR: %s failed (%ld)\n", what, (long)e);
    return 1;
}

/* splits "HKLM\path" into a root and a subpath; *full receives the long form */
static int parse_key(const char *s, HKEY *root, const char **sub, const char **rootname)
{
    size_t n = strcspn(s, "\\");
    for (size_t i = 0; i < sizeof roots / sizeof *roots; i++)
        if ((strlen(roots[i].s) == n && !_strnicmp(s, roots[i].s, n)) ||
            (strlen(roots[i].l) == n && !_strnicmp(s, roots[i].l, n))) {
            *root = roots[i].k;
            *sub = s[n] ? s + n + 1 : "";
            *rootname = roots[i].l;
            return 1;
        }
    fprintf(stderr, "ERROR: Invalid key name.\n");
    return 0;
}

static void print_data(FILE *f, DWORD type, const BYTE *d, DWORD n)
{
    switch (type) {
    case REG_SZ: case REG_EXPAND_SZ: case REG_LINK:
        fprintf(f, "%.*s", (int)n, (const char *)d);
        break;
    case REG_MULTI_SZ: {
        const char *p = (const char *)d, *end = p + n;
        int first = 1;
        while (p < end && *p) {
            fprintf(f, "%s%s", first ? "" : "\\0", p);
            first = 0;
            p += strlen(p) + 1;
        }
        break;
    }
    case REG_DWORD:
        if (n >= 4) fprintf(f, "0x%lx", (unsigned long)*(const DWORD *)d);
        break;
    case REG_DWORD_BIG_ENDIAN:
        if (n >= 4) fprintf(f, "0x%lx", (unsigned long)((DWORD)d[0] << 24 | (DWORD)d[1] << 16 | (DWORD)d[2] << 8 | d[3]));
        break;
    case REG_QWORD:
        if (n >= 8) fprintf(f, "0x%llx", *(const unsigned long long *)d);
        break;
    default:
        for (DWORD i = 0; i < n; i++) fprintf(f, "%02X", d[i]);
    }
}

static void print_value(const char *name, DWORD type, const BYTE *d, DWORD n)
{
    printf("    %s    %s    ", *name ? name : "(Default)", type_name(type));
    print_data(stdout, type, d, n);
    printf("\n");
}

/* prints one key's values (and, with recurse, its subkeys); returns values printed */
static int query_key(HKEY k, const char *path, const char *only, int recurse)
{
    DWORD nvals = 0, maxname = 0, maxdata = 0, nsub = 0, maxsub = 0;
    if (RegQueryInfoKeyA(k, 0, 0, 0, &nsub, &maxsub, 0, &nvals, &maxname, &maxdata, 0, 0)) return 0;
    char *name = malloc(maxname * 4 + 4);           /* sizes are in UTF-16 units; UTF-8 can be 3x */
    BYTE *data = malloc(maxdata * 2 + 4);
    int shown = 0;
    for (DWORD i = 0;; i++) {
        DWORD nn = maxname * 4 + 4, nd = maxdata * 2 + 4, type;
        if (RegEnumValueA(k, i, name, &nn, 0, &type, data, &nd)) break;
        if (only && _stricmp(only, name)) continue;
        if (!shown++) printf("\n%s\n", path);
        print_value(name, type, data, nd);
    }
    free(name);
    free(data);
    if (!only && !recurse && !shown) printf("\n%s\n", path);
    char sub[512];
    for (DWORD i = 0;; i++) {
        DWORD n = sizeof sub;
        if (RegEnumKeyExA(k, i, sub, &n, 0, 0, 0, 0)) break;
        size_t plen = strlen(path) + strlen(sub) + 2;
        char *child = malloc(plen);
        snprintf(child, plen, "%s\\%s", path, sub);
        if (recurse) {
            HKEY c;
            if (!RegOpenKeyExA(k, sub, 0, KEY_READ, &c)) {
                shown += query_key(c, child, only, 1);
                RegCloseKey(c);
            }
        } else if (!only) {
            if (!i) printf("\n");
            printf("%s\n", child);
        }
        free(child);
    }
    return shown;
}

static int cmd_query(int argc, char **argv)
{
    HKEY root, k;
    const char *sub, *rootname, *only = 0;
    int recurse = 0;
    if (argc < 1 || !parse_key(argv[0], &root, &sub, &rootname)) return usage();
    for (int i = 1; i < argc; i++) {
        if (!_stricmp(argv[i], "/v") && i + 1 < argc) only = argv[++i];
        else if (!_stricmp(argv[i], "/ve")) only = "";
        else if (!_stricmp(argv[i], "/s")) recurse = 1;
        else return usage();
    }
    LSTATUS e = RegOpenKeyExA(root, sub, 0, KEY_READ, &k);
    if (e) return fail(e, "open");
    char path[1024];
    snprintf(path, sizeof path, "%s%s%s", rootname, *sub ? "\\" : "", sub);
    int shown = query_key(k, path, only, recurse);
    RegCloseKey(k);
    if (only && !shown) return fail(ERROR_FILE_NOT_FOUND, "query");
    if (recurse) printf("\nEnd of search: %d match(es) found.\n", shown);
    return 0;
}

static int cmd_add(int argc, char **argv)
{
    HKEY root, k;
    const char *sub, *rootname, *name = 0, *data = 0, *sep = "\\0";
    DWORD type = REG_SZ;
    int have_type = 0;
    if (argc < 1 || !parse_key(argv[0], &root, &sub, &rootname)) return usage();
    for (int i = 1; i < argc; i++) {
        if (!_stricmp(argv[i], "/v") && i + 1 < argc) name = argv[++i];
        else if (!_stricmp(argv[i], "/ve")) name = "";
        else if (!_stricmp(argv[i], "/d") && i + 1 < argc) data = argv[++i];
        else if (!_stricmp(argv[i], "/s") && i + 1 < argc) sep = argv[++i];
        else if (!_stricmp(argv[i], "/f")) ;
        else if (!_stricmp(argv[i], "/t") && i + 1 < argc) {
            const char *t = argv[++i];
            size_t j;
            for (j = 0; j < sizeof types / sizeof *types; j++) if (!_stricmp(t, types[j].name)) break;
            if (j == sizeof types / sizeof *types) { fprintf(stderr, "ERROR: Invalid type %s\n", t); return 1; }
            type = types[j].type;
            have_type = 1;
        } else return usage();
    }
    LSTATUS e = RegCreateKeyExA(root, sub, 0, 0, 0, KEY_WRITE, 0, &k, 0);
    if (e) return fail(e, "create");
    if (name) {
        if (!have_type && !data) type = REG_SZ;
        const char *d = data ? data : "";
        BYTE *buf = 0;
        DWORD n = 0;
        switch (type) {
        case REG_DWORD: case REG_DWORD_BIG_ENDIAN: {
            DWORD v = (DWORD)strtoul(d, 0, 0);
            if (type == REG_DWORD_BIG_ENDIAN) v = v >> 24 | (v >> 8 & 0xFF00) | (v << 8 & 0xFF0000) | v << 24;
            buf = malloc(4); memcpy(buf, &v, 4); n = 4;
            break;
        }
        case REG_QWORD: {
            unsigned long long v = strtoull(d, 0, 0);
            buf = malloc(8); memcpy(buf, &v, 8); n = 8;
            break;
        }
        case REG_BINARY: case REG_NONE: {
            size_t l = strlen(d);
            buf = malloc(l / 2 + 1);
            for (size_t j = 0; j + 1 < l + 1 && d[j] && d[j + 1]; j += 2) {
                char hx[3] = { d[j], d[j + 1], 0 };
                buf[n++] = (BYTE)strtoul(hx, 0, 16);
            }
            break;
        }
        case REG_MULTI_SZ: {
            size_t l = strlen(d), sl = strlen(sep);
            buf = malloc(l + 2);
            for (size_t j = 0; j < l;) {
                if (sl && !strncmp(d + j, sep, sl)) { buf[n++] = 0; j += sl; }
                else buf[n++] = (BYTE)d[j++];
            }
            if (l) buf[n++] = 0;
            buf[n++] = 0;
            break;
        }
        default:
            n = (DWORD)strlen(d) + 1;
            buf = malloc(n);
            memcpy(buf, d, n);
        }
        e = RegSetValueExA(k, name, 0, type, buf, n);
        free(buf);
    }
    RegCloseKey(k);
    if (e) return fail(e, "set");
    printf("The operation completed successfully.\n");
    return 0;
}

static int cmd_delete(int argc, char **argv)
{
    HKEY root, k;
    const char *sub, *rootname, *name = 0;
    int all = 0;
    if (argc < 1 || !parse_key(argv[0], &root, &sub, &rootname)) return usage();
    for (int i = 1; i < argc; i++) {
        if (!_stricmp(argv[i], "/v") && i + 1 < argc) name = argv[++i];
        else if (!_stricmp(argv[i], "/ve")) name = "";
        else if (!_stricmp(argv[i], "/va")) all = 1;
        else if (!_stricmp(argv[i], "/f")) ;
        else return usage();
    }
    LSTATUS e;
    if (!name && !all) {
        if (!*sub) { fprintf(stderr, "ERROR: Cannot delete a root key.\n"); return 1; }
        e = RegDeleteTreeA(root, sub);      /* the key, its values and subkeys */
        if (e) return fail(e, "delete");
    } else {
        e = RegOpenKeyExA(root, sub, 0, KEY_READ | KEY_WRITE, &k);
        if (e) return fail(e, "open");
        if (all) {
            char vn[512];
            for (;;) {
                DWORD n = sizeof vn;
                if (RegEnumValueA(k, 0, vn, &n, 0, 0, 0, 0)) break;
                if ((e = RegDeleteValueA(k, vn))) break;
            }
        } else e = RegDeleteValueA(k, name);
        RegCloseKey(k);
        if (e) return fail(e, "delete");
    }
    printf("The operation completed successfully.\n");
    return 0;
}

/* .reg files as regedit and Windows' reg.exe write them: UTF-16LE with a
 * byte order mark, CRLF line ends, one [key] section per key and
 * "name"=data lines (strings quoted with \ and " escaped, dword:, hex: and
 * hex(type): for everything else, a string type's data as UTF-16 bytes) */
typedef struct { WCHAR *p; size_t n, cap; } wbuf;

static void wput(wbuf *b, const WCHAR *s, size_t n)
{
    if (b->n + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        while (b->n + n + 1 > cap) cap *= 2;
        WCHAR *p = realloc(b->p, cap * sizeof(WCHAR));
        if (!p) return;
        b->p = p;
        b->cap = cap;
    }
    memcpy(b->p + b->n, s, n * sizeof(WCHAR));
    b->n += n;
    b->p[b->n] = 0;
}

static void wputs(wbuf *b, const WCHAR *s) { wput(b, s, wcslen(s)); }

static void wputa(wbuf *b, const char *s)            /* ASCII */
{
    while (*s) { WCHAR c = (unsigned char)*s++; wput(b, &c, 1); }
}

static void wquote(wbuf *b, const WCHAR *s, size_t n)
{
    wputs(b, L"\"");
    for (size_t i = 0; i < n && s[i]; i++) {
        if (s[i] == L'"' || s[i] == L'\\') wputs(b, L"\\");
        wput(b, s + i, 1);
    }
    wputs(b, L"\"");
}

static void export_key(wbuf *b, HKEY k, const WCHAR *path)
{
    wputs(b, L"\r\n[");
    wputs(b, path);
    wputs(b, L"]\r\n");
    DWORD maxname = 0, maxdata = 0;
    RegQueryInfoKeyW(k, 0, 0, 0, 0, 0, 0, 0, &maxname, &maxdata, 0, 0);
    WCHAR *name = malloc((maxname + 1) * sizeof(WCHAR));
    BYTE *data = malloc(maxdata + 2);
    for (DWORD i = 0; name && data; i++) {
        DWORD nn = maxname + 1, nd = maxdata + 2, type;
        if (RegEnumValueW(k, i, name, &nn, 0, &type, data, &nd)) break;
        if (*name) wquote(b, name, nn); else wputs(b, L"@");
        wputs(b, L"=");
        char num[32];
        if (type == REG_SZ) wquote(b, (WCHAR *)data, nd / 2);
        else if (type == REG_DWORD && nd == 4) { snprintf(num, sizeof num, "dword:%08lx", (unsigned long)*(DWORD *)data); wputa(b, num); }
        else {
            if (type == REG_BINARY) wputa(b, "hex:");
            else { snprintf(num, sizeof num, "hex(%lx):", (unsigned long)type); wputa(b, num); }
            for (DWORD j = 0; j < nd; j++) { snprintf(num, sizeof num, "%02x%s", data[j], j + 1 < nd ? "," : ""); wputa(b, num); }
        }
        wputs(b, L"\r\n");
    }
    free(name);
    free(data);
    WCHAR sub[256];
    for (DWORD i = 0;; i++) {
        DWORD n = sizeof sub / sizeof *sub;
        if (RegEnumKeyExW(k, i, sub, &n, 0, 0, 0, 0)) break;
        HKEY c;
        if (RegOpenKeyExW(k, sub, 0, KEY_READ, &c)) continue;
        size_t plen = wcslen(path) + wcslen(sub) + 2;
        WCHAR *child = malloc(plen * sizeof(WCHAR));
        if (child) {
            _snwprintf(child, plen, L"%s\\%s", path, sub);
            export_key(b, c, child);
            free(child);
        }
        RegCloseKey(c);
    }
}

static WCHAR *widen(const char *s)
{
    int n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
    WCHAR *w = malloc((size_t)(n ? n : 1) * sizeof(WCHAR));
    if (w) { w[0] = 0; MultiByteToWideChar(CP_ACP, 0, s, -1, w, n); }
    return w;
}

static int cmd_export(int argc, char **argv)
{
    HKEY root, k;
    const char *sub, *rootname;
    if (argc < 2 || !parse_key(argv[0], &root, &sub, &rootname)) return usage();
    WCHAR *wsub = widen(sub), *wroot = widen(rootname);
    LSTATUS e = RegOpenKeyExW(root, wsub, 0, KEY_READ, &k);
    if (e) { free(wsub); free(wroot); return fail(e, "open"); }
    wbuf b = { 0 };
    wputs(&b, L"Windows Registry Editor Version 5.00\r\n");
    size_t plen = wcslen(wroot) + wcslen(wsub) + 2;
    WCHAR *path = malloc(plen * sizeof(WCHAR));
    if (path) {
        _snwprintf(path, plen, L"%s%s%s", wroot, *wsub ? L"\\" : L"", wsub);
        export_key(&b, k, path);
        free(path);
    }
    wputs(&b, L"\r\n");
    RegCloseKey(k);
    free(wsub);
    free(wroot);
    FILE *f = fopen(argv[1], "wb");
    if (!f) { perror(argv[1]); free(b.p); return 1; }
    int ok = fwrite("\xFF\xFE", 1, 2, f) == 2 && fwrite(b.p, sizeof(WCHAR), b.n, f) == b.n;
    ok = !fclose(f) && ok;
    free(b.p);
    if (!ok) { fprintf(stderr, "ERROR: Unable to write %s\n", argv[1]); return 1; }
    printf("The operation completed successfully.\n");
    return 0;
}

/* reg import FILE: a .reg file in regedit's format ("Windows Registry
 * Editor Version 5.00", UTF-16LE or UTF-8, or the older ANSI "REGEDIT4"):
 * [key] creates a key, [-key] deletes it with its subkeys, "name"=-
 * deletes a value, @ is the default value, and a line ending in \ goes on
 * on the next */
static int wkey(const WCHAR *s, HKEY *root, const WCHAR **sub)
{
    size_t n = wcscspn(s, L"\\");
    for (size_t i = 0; i < sizeof roots / sizeof *roots; i++)
        for (int form = 0; form < 2; form++) {
            const char *r = form ? roots[i].l : roots[i].s;
            size_t j = 0;
            while (j < n && r[j] && towupper(s[j]) == (WCHAR)toupper((unsigned char)r[j])) j++;
            if (j == n && !r[j]) {
                *root = roots[i].k;
                *sub = s[n] ? s + n + 1 : L"";
                return 1;
            }
        }
    return 0;
}

/* a quoted name or string at *p (just past its opening quote), unescaped in place */
static WCHAR *unquote(WCHAR **p)
{
    WCHAR *start = *p, *out = start, *s = start;
    while (*s && *s != L'"') {
        if (*s == L'\\' && s[1]) s++;
        *out++ = *s++;
    }
    if (*s != L'"') return NULL;
    *p = s + 1;
    *out = 0;
    return start;
}

static int hex_bytes(const WCHAR *s, BYTE *out, DWORD cap, DWORD *n)
{
    *n = 0;
    while (*s) {
        while (*s == L' ' || *s == L'\t' || *s == L',') s++;
        if (!*s) break;
        WCHAR *end;
        unsigned long v = wcstoul(s, &end, 16);
        if (end == s || v > 0xFF || *n >= cap) return 0;
        out[(*n)++] = (BYTE)v;
        s = end;
    }
    return 1;
}

static LSTATUS import_value(HKEY k, WCHAR *line, int regedit4)
{
    WCHAR *p = line, *name;
    if (*p == L'@') { name = L""; p++; }
    else if (*p++ != L'"' || !(name = unquote(&p))) return ERROR_INVALID_DATA;
    while (*p == L' ' || *p == L'\t') p++;
    if (*p++ != L'=') return ERROR_INVALID_DATA;
    while (*p == L' ' || *p == L'\t') p++;
    if (*p == L'-') {
        LSTATUS e = RegDeleteValueW(k, name);
        return e == ERROR_FILE_NOT_FOUND ? 0 : e;
    }
    if (*p == L'"') {
        p++;
        WCHAR *str = unquote(&p);
        if (!str) return ERROR_INVALID_DATA;
        return RegSetValueExW(k, name, 0, REG_SZ, (BYTE *)str, (DWORD)((wcslen(str) + 1) * sizeof(WCHAR)));
    }
    if (!_wcsnicmp(p, L"dword:", 6)) {
        WCHAR *end;
        DWORD v = (DWORD)wcstoul(p + 6, &end, 16);
        if (end == p + 6) return ERROR_INVALID_DATA;
        return RegSetValueExW(k, name, 0, REG_DWORD, (BYTE *)&v, sizeof v);
    }
    DWORD type;
    if (!_wcsnicmp(p, L"hex:", 4)) { type = REG_BINARY; p += 4; }
    else if (!_wcsnicmp(p, L"hex(", 4)) {
        WCHAR *end;
        type = (DWORD)wcstoul(p + 4, &end, 16);
        if (end == p + 4 || end[0] != L')' || end[1] != L':') return ERROR_INVALID_DATA;
        p = end + 2;
    } else return ERROR_INVALID_DATA;
    DWORD cap = (DWORD)wcslen(p) / 2 + 2, n;
    BYTE *data = malloc(cap);
    if (!data) return ERROR_NOT_ENOUGH_MEMORY;
    LSTATUS e = ERROR_INVALID_DATA;
    if (hex_bytes(p, data, cap, &n)) {
        if (regedit4 && (type == REG_EXPAND_SZ || type == REG_MULTI_SZ)) {
            /* REGEDIT4 stored a string type's data as ANSI bytes */
            int wn = MultiByteToWideChar(CP_ACP, 0, (char *)data, (int)n, NULL, 0);
            WCHAR *w = malloc(((size_t)wn + 1) * sizeof(WCHAR));
            if (w) {
                MultiByteToWideChar(CP_ACP, 0, (char *)data, (int)n, w, wn);
                e = RegSetValueExW(k, name, 0, type, (BYTE *)w, (DWORD)wn * sizeof(WCHAR));
                free(w);
            } else e = ERROR_NOT_ENOUGH_MEMORY;
        } else e = RegSetValueExW(k, name, 0, type, data, n);
    }
    free(data);
    return e;
}

static WCHAR *read_reg_text(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 1 << 16, n = 0, got;
    char *raw = malloc(cap + 2);
    while (raw && (got = fread(raw + n, 1, cap - n, f)) > 0) {
        n += got;
        if (n == cap) { char *p = realloc(raw, (cap *= 2) + 2); if (!p) { free(raw); raw = NULL; } else raw = p; }
    }
    fclose(f);
    if (!raw) return NULL;
    WCHAR *text;
    if (n >= 2 && (BYTE)raw[0] == 0xFF && (BYTE)raw[1] == 0xFE) {
        size_t wn = (n - 2) / 2;
        text = malloc((wn + 1) * sizeof(WCHAR));
        if (text) { memcpy(text, raw + 2, wn * sizeof(WCHAR)); text[wn] = 0; }
    } else {
        size_t skip = n >= 3 && !memcmp(raw, "\xEF\xBB\xBF", 3) ? 3 : 0;
        raw[n] = 0;
        text = widen(raw + skip);
    }
    free(raw);
    return text;
}

static int cmd_import(int argc, char **argv)
{
    if (argc < 1) return usage();
    WCHAR *text = read_reg_text(argv[0]);
    if (!text) { fprintf(stderr, "ERROR: Error opening the file. There may be a disk or file system error.\n"); return 1; }
    WCHAR *line = text, *next;
    int regedit4 = -1, errors = 0;
    HKEY cur = NULL;
    for (; line; line = next) {
        next = wcschr(line, L'\n');
        if (next) *next++ = 0;
        size_t l = wcslen(line);
        while (l && (line[l - 1] == L'\r' || line[l - 1] == L' ' || line[l - 1] == L'\t')) line[--l] = 0;
        /* a hex list goes on on the next line after a trailing backslash */
        while (l && line[l - 1] == L'\\' && next && wcsstr(line, L"=hex")) {
            WCHAR *more = next, *after = wcschr(more, L'\n');
            if (after) *after++ = 0;
            while (*more == L' ' || *more == L'\t') more++;
            line[--l] = 0;
            memmove(line + l, more, (wcslen(more) + 1) * sizeof(WCHAR));
            next = after;
            l = wcslen(line);
            while (l && (line[l - 1] == L'\r' || line[l - 1] == L' ' || line[l - 1] == L'\t')) line[--l] = 0;
        }
        while (*line == L' ' || *line == L'\t') line++;
        if (regedit4 < 0) {
            if (!*line) continue;
            if (!wcscmp(line, L"Windows Registry Editor Version 5.00")) regedit4 = 0;
            else if (!wcscmp(line, L"REGEDIT4")) regedit4 = 1;
            else break;
            continue;
        }
        if (!*line || *line == L';') continue;
        if (*line == L'[') {
            if (cur) { RegCloseKey(cur); cur = NULL; }
            WCHAR *close = wcsrchr(line, L']');
            if (!close) { errors++; continue; }
            *close = 0;
            int del = line[1] == L'-';
            HKEY root;
            const WCHAR *sub;
            if (!wkey(line + 1 + del, &root, &sub) || !*sub) { errors++; continue; }
            LSTATUS e;
            if (del) {
                e = RegDeleteTreeW(root, sub);
                if (!e || e == ERROR_FILE_NOT_FOUND) e = RegDeleteKeyW(root, sub);
                if (e == ERROR_FILE_NOT_FOUND) e = 0;
            } else e = RegCreateKeyExW(root, sub, 0, NULL, 0, KEY_READ | KEY_WRITE, NULL, &cur, NULL);
            if (e) { errors++; cur = NULL; }
            continue;
        }
        if (cur && import_value(cur, line, regedit4 == 1)) errors++;
    }
    if (cur) RegCloseKey(cur);
    free(text);
    if (regedit4 < 0) { fprintf(stderr, "ERROR: The specified file is not a registry script.\n"); return 1; }
    if (errors) { fprintf(stderr, "ERROR: Error accessing the registry.\n"); return 1; }
    printf("The operation completed successfully.\n");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) return usage();
    const char *c = argv[1];
    if (!_stricmp(c, "query"))  return cmd_query(argc - 2, argv + 2);
    if (!_stricmp(c, "add"))    return cmd_add(argc - 2, argv + 2);
    if (!_stricmp(c, "delete")) return cmd_delete(argc - 2, argv + 2);
    if (!_stricmp(c, "export")) return cmd_export(argc - 2, argv + 2);
    if (!_stricmp(c, "import")) return cmd_import(argc - 2, argv + 2);
    return usage();
}
