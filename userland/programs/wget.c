/*
 * wget.exe: saves web addresses in C:\Downloads
 *
 *   wget [-4 | -6] [-O FILE] [-P FOLDER] [-q] URL...
 *
 * NovaOS's own small program over winhttp.dll, following redirects.  A name
 * that is taken is replaced.
 */
#include "fetch.h"

static int g_quiet;

/* One URL, saved as @path; the exit code */
static int save(const char *url, const char *path, const FetchOptions *o)
{
    Fetch f;
    char msg[96];
    if (!g_quiet) { printf("Connecting to %s...\n", url); fflush(stdout); }
    DWORD e = fetch_open(&f, url, o), got;
    int code = 0;
    if (e) code = 4;                                    /* (wget's: the network failed) */
    else if (f.status >= 400) code = 8;                 /* (the server said no) */
    if (!e && !g_quiet) {
        char *h = fetch_headers(&f);
        const char *sp = h ? strchr(h, ' ') : NULL;
        if (sp) printf("HTTP request sent, awaiting response... %.*s\n", (int)strcspn(sp + 1, "\r\n"), sp + 1);
        free(h);
    }
    if (code) {
        if (e) printf("Failed: %s.\n", fetch_error(e, msg, sizeof(msg)));
        else if (g_quiet) printf("Failed: the server answered with error %lu.\n", f.status);
        fetch_close(&f);
        return code;
    }
    HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { printf("Could not save %s (error %lu).\n", path, GetLastError()); fetch_close(&f); return 3; }
    static char buf[65536];
    unsigned long long total = 0;
    for (;;) {
        DWORD put;
        e = fetch_read(&f, buf, sizeof(buf), &got);
        if (e) { printf("Failed: %s.\n", fetch_error(e, msg, sizeof(msg))); code = 4; break; }
        if (!got) break;
        if (!WriteFile(h, buf, got, &put, NULL) || put != got) { printf("Could not save %s (error %lu).\n", path, GetLastError()); code = 3; break; }
        total += got;
    }
    CloseHandle(h);
    fetch_close(&f);
    if (code) DeleteFileA(path);                        /* (no half files) */
    else if (!g_quiet) printf("Saved %llu bytes to %s\n", total, path);
    return code;
}

int main(int argc, char **argv)
{
    FetchOptions o = { 0 };
    const char *folder = "C:\\Downloads", *file = NULL;
    const char **urls = calloc((size_t)argc, sizeof(*urls));
    int n = 0, code = 0;
    if (!urls) return 1;
    o.agent = "Wget/1.21 (NovaOS)";
    o.redirects = 20;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-4")) o.family = AF_INET;
        else if (!strcmp(a, "-6")) o.family = AF_INET6;
        else if (!strcmp(a, "-q")) g_quiet = 1;
        else if (!strcmp(a, "-O") && i + 1 < argc) file = argv[++i];
        else if (!strcmp(a, "-P") && i + 1 < argc) folder = argv[++i];
        else if (a[0] == '-') { printf("wget: unknown option %s\n", a); n = 0; break; }
        else urls[n++] = a;
    }
    if (!n) { puts("Usage: wget [-4 | -6] [-O file] [-P folder] [-q] <url> [url...]"); return 2; }
    if (!file) CreateDirectoryA(folder, NULL);
    for (int i = 0; i < n; i++) {
        char name[MAX_PATH], path[MAX_PATH];
        const char *last = fetch_name(urls[i], name, sizeof(name));
        snprintf(path, sizeof(path), "%s\\%s", folder, last ? last : "index.html");
        int r = save(urls[i], file ? file : path, &o);
        if (r) code = r;
    }
    return code;
}
