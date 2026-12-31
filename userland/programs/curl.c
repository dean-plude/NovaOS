/*
 * curl.exe: fetches web addresses, printed or saved, with the options of
 * curl that scripts and installers use most
 *
 *   curl [-o FILE | -O] [-L] [-s] [-S] [-f] [-i] [-I] [-k] [-4 | -6] [-A AGENT]
 *        [-H "NAME: VALUE"] [-X METHOD] [-d DATA] [-m SECONDS]
 *        [--connect-timeout SECONDS] URL...
 *
 * NovaOS's own program over winhttp.dll, not the curl project's; an option
 * it doesn't know ends it (exit code 2) instead of being skipped.  The exit
 * codes are curl's.
 */
#include "fetch.h"

enum { OK = 0, USAGE = 2, BAD_URL = 3, NO_HOST = 6, NO_CONNECT = 7, HTTP_ERROR = 22, WRITE_ERROR = 23, NO_MEMORY = 27,
       TIMED_OUT = 28, TLS_FAILED = 35, TOO_MANY_REDIRECTS = 47, RECEIVE_FAILED = 56, BAD_CERTIFICATE = 60 };

static int g_silent, g_show;

static int exit_code(DWORD e)
{
    switch (e) {
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:        return NO_HOST;
    case ERROR_WINHTTP_CANNOT_CONNECT:           return NO_CONNECT;
    case ERROR_WINHTTP_TIMEOUT:                  return TIMED_OUT;
    case ERROR_WINHTTP_INVALID_URL:
    case ERROR_WINHTTP_UNRECOGNIZED_SCHEME:      return BAD_URL;
    case ERROR_WINHTTP_SECURE_CERT_DATE_INVALID:
    case ERROR_WINHTTP_SECURE_CERT_CN_INVALID:
    case ERROR_WINHTTP_SECURE_INVALID_CA:        return BAD_CERTIFICATE;
    case ERROR_WINHTTP_SECURE_FAILURE:           return TLS_FAILED;
    case ERROR_WINHTTP_REDIRECT_FAILED:          return TOO_MANY_REDIRECTS;
    case ERROR_NOT_ENOUGH_MEMORY:                return NO_MEMORY;
    default:                                     return RECEIVE_FAILED;
    }
}

static int failed(int code, const char *why)
{
    if (!g_silent || g_show) fprintf(stderr, "curl: (%d) %s\n", code, why);
    return code;
}

static BOOL write_all(HANDLE h, const void *data, DWORD n)
{
    DWORD k;
    for (const char *p = data; n; p += k, n -= k)
        if (!WriteFile(h, p, n, &k, NULL) || !k) return FALSE;
    return TRUE;
}

/* One URL, to @file or the output; the exit code */
static int fetch(const char *url, const FetchOptions *o, const char *file, int show_headers, int headers_only, int fail_on_error)
{
    Fetch f;
    char msg[96];
    DWORD e = fetch_open(&f, url, o), got;
    int code = OK;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (e) { code = failed(exit_code(e), fetch_error(e, msg, sizeof(msg))); goto done; }
    if (fail_on_error && f.status >= 400) {
        snprintf(msg, sizeof(msg), "The requested URL returned error: %lu", f.status);
        code = failed(HTTP_ERROR, msg);
        goto done;
    }
    if (file && (out = CreateFileA(file, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL)) == INVALID_HANDLE_VALUE) {
        code = failed(WRITE_ERROR, "Failed to open the output file");
        file = NULL;
        goto done;
    }
    if (show_headers || headers_only) {
        char *h = fetch_headers(&f);
        if (h && !write_all(out, h, (DWORD)strlen(h))) code = failed(WRITE_ERROR, "Failed writing the output");
        free(h);
    }
    static char buf[65536];
    while (!code && !headers_only) {
        e = fetch_read(&f, buf, sizeof(buf), &got);
        if (e) code = failed(exit_code(e), fetch_error(e, msg, sizeof(msg)));
        else if (!got) break;
        else if (!write_all(out, buf, got)) code = failed(WRITE_ERROR, "Failed writing the output");
    }
    if (file) CloseHandle(out);
done:
    fetch_close(&f);
    return code;
}

static int usage(void)
{
    puts("Usage: curl [options...] <url>...\n"
         " -o, --output <file>    Write to file instead of the output\n"
         " -O, --remote-name      Write to a file named as the URL ends\n"
         " -L, --location         Follow redirects\n"
         " -s, --silent           No messages (with -S: errors only)\n"
         " -f, --fail             Fail on HTTP errors, without output\n"
         " -i, --include          Show the response headers too\n"
         " -I, --head             Ask for and show the headers only\n"
         " -H, --header <line>    Send a header of your own\n"
         " -A, --user-agent <name>, -X, --request <method>, -d, --data <data>\n"
         " -m, --max-time <s>     Longest wait for the server; --connect-timeout <s>\n"
         " -k, --insecure         Accept any certificate\n"
         " -4, --ipv4, -6, --ipv6 Only that kind of address");
    return 0;
}

/* Every option: its letter, its long name and whether a value follows */
static const struct { char c; const char *name; int value; } OPTIONS[] = {
    { 'o', "output", 1 }, { 'O', "remote-name", 0 }, { 'L', "location", 0 }, { 's', "silent", 0 }, { 'S', "show-error", 0 },
    { 'f', "fail", 0 }, { 'i', "include", 0 }, { 'I', "head", 0 }, { 'H', "header", 1 }, { 'A', "user-agent", 1 },
    { 'X', "request", 1 }, { 'd', "data", 1 }, { 'm', "max-time", 1 }, { 1, "connect-timeout", 1 }, { 'k', "insecure", 0 },
    { '4', "ipv4", 0 }, { '6', "ipv6", 0 }, { 'h', "help", 0 }, { '#', "progress-bar", 0 }, { 'N', "no-buffer", 0 },
};
#define N_OPTIONS (int)(sizeof(OPTIONS) / sizeof(OPTIONS[0]))
#define CONNECT_TIMEOUT 1                               /* (it has no letter) */

int main(int argc, char **argv)
{
    FetchOptions o = { 0 };
    const char **urls = calloc((size_t)argc, sizeof(*urls)), **files = calloc((size_t)argc, sizeof(*files));
    int nurls = 0, nfiles = 0, remote = 0, include = 0, head = 0, fail = 0;
    size_t cap = 1;
    for (int i = 1; i < argc; i++) cap += strlen(argv[i]) + 64;
    char *headers = calloc(1, cap), *data = calloc(1, cap);
    if (!urls || !files || !headers || !data) return NO_MEMORY;
    int has_data = 0, has_type = 0;
    o.agent = "curl/8.0 (NovaOS)";
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) { urls[nurls++] = a; continue; }
        /* "--name VALUE", or letters together ("-fsSL"), a value at once ("-ofile") or next */
        for (const char *c = a + 1; *c; c++) {
            int k = 0;
            BOOL lng = a[1] == '-';
            while (k < N_OPTIONS && (lng ? strcmp(OPTIONS[k].name, a + 2) : OPTIONS[k].c != *c)) k++;
            if (k == N_OPTIONS) {
                if (lng) fprintf(stderr, "curl: option %s: is unknown\n", a);
                else fprintf(stderr, "curl: option -%c: is unknown\n", *c);
                return USAGE;
            }
            const char *v = NULL;
            if (OPTIONS[k].value) {
                v = !lng && c[1] ? c + 1 : i + 1 < argc ? argv[++i] : NULL;
                if (!v) { fprintf(stderr, "curl: option %s: requires parameter\n", a); return USAGE; }
            }
            switch (OPTIONS[k].c) {
            case 'o': files[nfiles++] = v; break;
            case 'O': remote = 1; break;
            case 'L': o.redirects = 50; break;
            case 's': g_silent = 1; break;
            case 'S': g_show = 1; break;
            case 'f': fail = 1; break;
            case 'i': include = 1; break;
            case 'I': head = 1; break;
            case 'H':
                strcat(headers, v);
                strcat(headers, "\r\n");
                if (!_strnicmp(v, "Content-Type:", 13)) has_type = 1;
                break;
            case 'A': o.agent = v; break;
            case 'X': o.method = v; break;
            case 'd':
                if (has_data) strcat(data, "&");
                strcat(data, v);
                has_data = 1;
                break;
            case 'm': o.receive_ms = (int)(atof(v) * 1000); break;
            case CONNECT_TIMEOUT: o.connect_ms = (int)(atof(v) * 1000); break;
            case 'k': o.insecure = 1; break;
            case '4': o.family = AF_INET; break;
            case '6': o.family = AF_INET6; break;
            case 'h': return usage();
            }
            if (lng || v) break;
        }
    }
    if (!nurls) { fputs("curl: no URL specified (curl --help lists the options)\n", stderr); return USAGE; }
    if (has_data) {
        o.body = data;
        o.body_len = strlen(data);
        if (!o.method) o.method = "POST";
        if (!has_type) strcat(headers, "Content-Type: application/x-www-form-urlencoded\r\n");
    }
    if (head && !o.method) o.method = "HEAD";
    o.headers = headers;
    int code = OK;
    for (int i = 0; i < nurls; i++) {
        char name[MAX_PATH];
        const char *file = i < nfiles ? files[i] : remote ? fetch_name(urls[i], name, sizeof(name)) : NULL;
        int r = !file && remote && i >= nfiles ? failed(WRITE_ERROR, "Remote file name has no length") :
                fetch(urls[i], &o, file, include, head, fail);
        if (r) code = r;
    }
    return code;
}
