/*
 * fetch.h: one web request for curl.exe and wget.exe, on winhttp.dll
 * (which has the redirects, HTTP/2 and TLS)
 */
#pragma once
#include <winsock2.h>
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

typedef struct {
    int         family;             /* AF_INET or AF_INET6 for only that one; 0 for either */
    int         redirects;          /* how many to follow */
    int         insecure;           /* accept any certificate */
    int         connect_ms, receive_ms;     /* 0: winhttp's */
    const char *agent, *method;     /* (method NULL: GET) */
    const char *headers;            /* "Name: value\r\n"..., or NULL */
    const char *body;               /* a body to send, or NULL */
    size_t      body_len;
} FetchOptions;

typedef struct { HINTERNET session, server, request; DWORD status; } Fetch;

static WCHAR *fetch_wide(const char *s)
{
    int n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
    WCHAR *w = malloc((size_t)n * sizeof(WCHAR));
    if (w) MultiByteToWideChar(CP_ACP, 0, s, -1, w, n);
    return w;
}

/* The response headers as they came ("HTTP/1.1 200 OK\r\n...\r\n\r\n"); free it */
static char *fetch_headers(Fetch *f)
{
    DWORD n = 0;
    WinHttpQueryHeaders(f->request, WINHTTP_QUERY_RAW_HEADERS_CRLF, NULL, NULL, &n, NULL);
    WCHAR *w = calloc(1, n + sizeof(WCHAR));
    char *s = malloc(n + 1);
    if (!w || !s || !WinHttpQueryHeaders(f->request, WINHTTP_QUERY_RAW_HEADERS_CRLF, NULL, w, &n, NULL)) { free(w); free(s); return NULL; }
    WideCharToMultiByte(CP_ACP, 0, w, -1, s, (int)(n + 1), NULL, NULL);
    free(w);
    return s;
}

static void fetch_close(Fetch *f)
{
    if (f->request) WinHttpCloseHandle(f->request);
    if (f->server) WinHttpCloseHandle(f->server);
    if (f->session) WinHttpCloseHandle(f->session);
    memset(f, 0, sizeof(*f));
}

/* Ask for @url and read the headers: 0 with f->status set, or winhttp's
 * error (fetch_close it either way).  "http://" may be left out. */
static DWORD fetch_open(Fetch *f, const char *url, const FetchOptions *o)
{
    memset(f, 0, sizeof(*f));
    size_t len = strlen(url);
    char *full = malloc(len + 8);
    if (!full) return ERROR_NOT_ENOUGH_MEMORY;
    snprintf(full, len + 8, "%s%s", strstr(url, "://") ? "" : "http://", url);
    WCHAR *wurl = fetch_wide(full), host[256];
    free(full);
    if (!wurl) return ERROR_NOT_ENOUGH_MEMORY;
    WCHAR *hash = wcschr(wurl, '#');                    /* (the fragment is not the server's) */
    if (hash) *hash = 0;
    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.dwHostNameLength = uc.dwUrlPathLength = uc.dwExtraInfoLength = (DWORD)-1;
    DWORD e = 0;
    if (!WinHttpCrackUrl(wurl, 0, 0, &uc)) e = GetLastError();
    else if (!uc.dwHostNameLength || uc.dwHostNameLength >= 256) e = ERROR_WINHTTP_INVALID_URL;
    if (e) { free(wurl); return e; }
    memcpy(host, uc.lpszHostName, uc.dwHostNameLength * sizeof(WCHAR));
    host[uc.dwHostNameLength] = 0;

    WCHAR *agent = fetch_wide(o->agent), *verb = fetch_wide(o->method ? o->method : "GET");
    WCHAR *headers = o->headers && *o->headers ? fetch_wide(o->headers) : NULL;
    f->session = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
    if (f->session) {
        DWORD v = WINHTTP_PROTOCOL_FLAG_HTTP2;
        WinHttpSetOption(f->session, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &v, sizeof(v));
        v = (DWORD)o->family;
        if (v) WinHttpSetOption(f->session, WINHTTP_OPTION_NOVA_FAMILY, &v, sizeof(v));
        v = o->redirects ? WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP : WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(f->session, WINHTTP_OPTION_REDIRECT_POLICY, &v, sizeof(v));
        v = (DWORD)o->redirects;
        if (v) WinHttpSetOption(f->session, WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS, &v, sizeof(v));
        v = (DWORD)o->connect_ms;
        if (v) WinHttpSetOption(f->session, WINHTTP_OPTION_CONNECT_TIMEOUT, &v, sizeof(v));
        v = (DWORD)o->receive_ms;
        if (v) WinHttpSetOption(f->session, WINHTTP_OPTION_RECEIVE_TIMEOUT, &v, sizeof(v));
        v = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE | SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
            SECURITY_FLAG_IGNORE_CERT_DATE_INVALID;
        if (o->insecure) WinHttpSetOption(f->session, WINHTTP_OPTION_SECURITY_FLAGS, &v, sizeof(v));
        f->server = WinHttpConnect(f->session, host, uc.nPort, 0);
    }
    /* (the path and query, which end the URL) */
    if (f->server)
        f->request = WinHttpOpenRequest(f->server, verb, uc.lpszUrlPath && *uc.lpszUrlPath ? uc.lpszUrlPath : L"/", NULL, NULL, NULL,
                                        uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    DWORD n = sizeof(f->status), body = (DWORD)o->body_len;
    if (!f->request ||
        (headers && !WinHttpAddRequestHeaders(f->request, headers, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) ||
        !WinHttpSendRequest(f->request, NULL, 0, (void *)o->body, o->body ? body : 0, o->body ? body : 0, 0) ||
        !WinHttpReceiveResponse(f->request, NULL) ||
        !WinHttpQueryHeaders(f->request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &f->status, &n, NULL)) {
        e = GetLastError();
        if (!e) e = ERROR_WINHTTP_CONNECTION_ERROR;
    }
    free(agent); free(verb); free(headers); free(wurl);
    return e;
}

/* The next piece of the body: its bytes in *got (0: that was all), or an error */
static DWORD fetch_read(Fetch *f, void *buf, DWORD cap, DWORD *got)
{
    *got = 0;
    if (WinHttpReadData(f->request, buf, cap, got)) return 0;
    DWORD e = GetLastError();
    return e ? e : ERROR_WINHTTP_CONNECTION_ERROR;
}

/* The file name a URL ends in, or NULL when it ends in none */
static const char *fetch_name(const char *url, char *out, size_t cap)
{
    const char *p = strstr(url, "://"), *seg;
    p = p ? p + 3 : url;
    p += strcspn(p, "/?#");
    if (*p != '/') return NULL;
    size_t end = strcspn(p, "?#"), n = 0;
    for (seg = p + end; seg[-1] != '/'; seg--) { }
    for (; seg < p + end && n + 1 < cap; seg++) out[n++] = strchr("\\:*\"<>|", *seg) ? '_' : *seg;
    out[n] = 0;
    return n ? out : NULL;
}

/* What went wrong, in words */
static const char *fetch_error(DWORD e, char *buf, size_t cap)
{
    switch (e) {
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:        return "Could not resolve host";
    case ERROR_WINHTTP_CANNOT_CONNECT:           return "Could not connect to the server";
    case ERROR_WINHTTP_TIMEOUT:                  return "The server took too long to answer";
    case ERROR_WINHTTP_INVALID_URL:
    case ERROR_WINHTTP_UNRECOGNIZED_SCHEME:      return "That is not a web address (try https://example.com)";
    case ERROR_WINHTTP_SECURE_CERT_DATE_INVALID: return "The server's certificate is out of date";
    case ERROR_WINHTTP_SECURE_CERT_CN_INVALID:   return "The server's certificate is for another name";
    case ERROR_WINHTTP_SECURE_INVALID_CA:        return "The server's certificate is not from a trusted root";
    case ERROR_WINHTTP_SECURE_FAILURE:           return "The secure connection failed";
    case ERROR_WINHTTP_REDIRECT_FAILED:          return "Too many redirects, or one to an insecure address";
    }
    snprintf(buf, cap, "The connection failed (error %lu)", e);
    return buf;
}
