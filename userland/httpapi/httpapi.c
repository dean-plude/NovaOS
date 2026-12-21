/*
 * httpapi.dll — the HTTP Server API.  On Windows it is the user-mode face
 * of http.sys, the kernel's HTTP listener; here the listener lives in the
 * process itself: a URL added to a URL group opens a listening socket on
 * its port, each connection gets a thread that reads requests (the head,
 * then the whole body, Content-Length or chunked), and a request whose URL
 * matches a group bound to a request queue waits there for
 * HttpReceiveHttpRequest.  Responses go straight back on the connection;
 * one without HTTP_SEND_RESPONSE_FLAG_MORE_DATA ends the request, and the
 * connection reads the next one unless it is to close.
 *
 * .NET's HttpListener (System.Net.HttpListener on Windows) is what this is
 * for: HandBrake's worker process, OAuth sign-ins that wait on a loopback
 * address, little web servers in desktop programs.  It binds the queue to
 * its thread pool's completion port, so a request queue is a real handle
 * (an event) and overlapped calls finish through kernel32's NovaIoComplete,
 * the way file I/O on that handle would: the OVERLAPPED's status, its
 * event, and a completion packet unless the handle skips them on success.
 *
 * Not here: HTTPS (no certificate bindings), authentication schemes,
 * the response cache, URL reservations (any process may listen on any
 * prefix), and sharing a queue between processes.
 */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define HTTPAPI_LINKAGE __declspec(dllexport)
#include <http.h>

__declspec(dllimport) void WINAPI NovaIoComplete(HANDLE h, OVERLAPPED *o, LONG status, DWORD bytes);
__declspec(dllimport) HANDLE WINAPI NovaIoPort(HANDLE h, ULONG_PTR *key);
__declspec(dllimport) void WINAPI NovaIoCompletePort(HANDLE port, ULONG_PTR key, OVERLAPPED *o, LONG status, DWORD bytes);

#ifndef ERROR_CONNECTION_INVALID
#define ERROR_CONNECTION_INVALID 1229
#endif
#ifndef ERROR_SHARING_VIOLATION
#define ERROR_SHARING_VIOLATION 32
#endif

#define ST_SUCCESS          0
#define ST_BUFFER_OVERFLOW  ((LONG)0x80000005)   /* ERROR_MORE_DATA */
#define ST_CANCELLED        ((LONG)0xC0000120)   /* ERROR_OPERATION_ABORTED */
#define ST_DISCONNECTED     ((LONG)0xC000020C)   /* ERROR_NETNAME_DELETED */

#define MAX_HEAD   (64 * 1024)          /* a request's line and headers */
#define MAX_BODY   (256u * 1024 * 1024)

/* ---------------------------------------------------------------- objects */

typedef struct Queue Queue;
typedef struct Conn Conn;

typedef struct Url {
    struct Url *next;
    WCHAR *text;                        /* as added, for HttpRemoveUrlFromUrlGroup */
    char host[256];                     /* lower case; "+" and "*" match any host */
    USHORT port;
    char path[1024];                    /* lower case, ends with '/' */
    HTTP_URL_CONTEXT context;
} Url;

typedef struct Group {
    struct Group *next;
    HTTP_URL_GROUP_ID id;
    HTTP_SERVER_SESSION_ID session;
    Queue *queue;                       /* bound by HttpServerBindingProperty */
    Url *urls;
} Group;

typedef struct Session { struct Session *next; HTTP_SERVER_SESSION_ID id; } Session;

typedef struct Req {
    struct Req *next;
    Conn *conn;
    HTTP_REQUEST_ID id;
    HTTP_URL_CONTEXT context;
    char *head;                         /* the request line and headers, NUL-separated after parsing */
    ULONG head_len;
    char *method, *target;
    USHORT major, minor;
    int nheaders;
    char **names, **values;
    char *body;
    ULONG body_len, body_pos;
    BOOL head_request, keep_alive;
} Req;

typedef struct Recv {
    struct Recv *next;
    HTTP_REQUEST_ID want;               /* a request given back with ERROR_MORE_DATA, or 0 */
    ULONG flags;
    void *buf;
    ULONG len;
    ULONG *bytes;
    OVERLAPPED *ov;                     /* or wait on done */
    BOOL pended;                        /* returned ERROR_IO_PENDING: finishes on ... */
    HANDLE port;                        /* ... the completion port (and key) the queue had then */
    ULONG_PTR key;
    HANDLE done;
    ULONG error, got;
} Recv;

typedef struct Waiter { struct Waiter *next; HANDLE port; ULONG_PTR key; OVERLAPPED *ov; } Waiter;

struct Queue {
    Queue *next;
    HANDLE h;
    Req *arrived;                       /* waiting for HttpReceiveHttpRequest */
    Req *held;                          /* handed out with ERROR_MORE_DATA */
    Req *active;                        /* handed out, response not finished */
    Recv *recvs;
    BOOL shut;
    Group *v1group;                     /* HttpCreateHttpHandle's queue: its URLs */
};

struct Conn {
    SOCKET s;
    HTTP_CONNECTION_ID id;
    struct sockaddr_storage local, remote;
    int local_len, remote_len;
    USHORT port;
    LONG refs;
    HANDLE finished;                    /* the current request's response is done */
    BOOL close_after, closed;
    Waiter *waiters;                    /* HttpWaitForDisconnect */
    Conn *next;
};

typedef struct Listener {
    struct Listener *next;
    USHORT port;
    BOOL any;                           /* bound to every address, not only loopback */
    SOCKET s[2];
    int refs;
} Listener;

static SRWLOCK g_lock = SRWLOCK_INIT;
static Session *g_sessions;
static Group *g_groups;
static Queue *g_queues;
static Listener *g_listeners;
static Conn *g_conns;
static ULONGLONG g_next_id = 0x1000000000000001ull;

static void lock(void) { AcquireSRWLockExclusive(&g_lock); }
static void unlock(void) { ReleaseSRWLockExclusive(&g_lock); }
static ULONGLONG new_id(void) { return g_next_id++; }

/* A finished overlapped call, to complete once the lock is dropped.  One
 * that finished at once goes through the handle (NovaIoComplete: no
 * packet on success when the handle skips them); one that pended always
 * posts its packet, to the port the handle had when it pended */
typedef struct Done { BOOL pended; HANDLE h; ULONG_PTR key; OVERLAPPED *ov; LONG status; DWORD bytes; } Done;
typedef struct Dones { Done d[64]; int n; } Dones;

static void add_done(Dones *ds, HANDLE h, OVERLAPPED *ov, LONG status, DWORD bytes)
{
    if (ds->n < 64) { Done *d = &ds->d[ds->n++]; d->pended = FALSE; d->h = h; d->key = 0; d->ov = ov; d->status = status; d->bytes = bytes; }
}

static void add_pended(Dones *ds, HANDLE port, ULONG_PTR key, OVERLAPPED *ov, LONG status, DWORD bytes)
{
    if (ds->n < 64) { Done *d = &ds->d[ds->n++]; d->pended = TRUE; d->h = port; d->key = key; d->ov = ov; d->status = status; d->bytes = bytes; }
}

static void run_dones(Dones *ds)
{
    for (int i = 0; i < ds->n; i++) {
        Done *d = &ds->d[i];
        if (d->pended) NovaIoCompletePort(d->h, d->key, d->ov, d->status, d->bytes);
        else NovaIoComplete(d->h, d->ov, d->status, d->bytes);
    }
    ds->n = 0;
}

static Queue *find_queue(HANDLE h)
{
    for (Queue *q = g_queues; q; q = q->next) if (q->h == h && h) return q;
    return 0;
}

static Group *find_group(HTTP_URL_GROUP_ID id)
{
    for (Group *g = g_groups; g; g = g->next) if (g->id == id) return g;
    return 0;
}

static Req *take_req(Req **list, HTTP_REQUEST_ID id)
{
    for (Req **p = list; *p; p = &(*p)->next)
        if ((*p)->id == id) { Req *r = *p; *p = r->next; r->next = 0; return r; }
    return 0;
}

static Req *find_req(Req *list, HTTP_REQUEST_ID id)
{
    for (; list; list = list->next) if (list->id == id) return list;
    return 0;
}

static void conn_release(Conn *c)
{
    if (InterlockedDecrement(&c->refs)) return;
    CloseHandle(c->finished);
    free(c);
}

static void free_req(Req *r)
{
    free(r->head);
    free(r->names);
    free(r->values);
    free(r->body);
    free(r);
}

/* The request is over (answered, cancelled or its queue gone): its
 * connection reads the next one, or closes */
static void finish_req(Req *r, BOOL close)
{
    Conn *c = r->conn;
    if (close || !r->keep_alive) c->close_after = TRUE;
    SetEvent(c->finished);
    free_req(r);
}

/* ------------------------------------------------------------ sockets I/O */

static BOOL send_all(SOCKET s, const char *p, size_t n)
{
    while (n) {
        int k = send(s, p, n > 0x40000000 ? 0x40000000 : (int)n, 0);
        if (k <= 0) return FALSE;
        p += k; n -= (size_t)k;
    }
    return TRUE;
}

static void send_simple(SOCKET s, int status, const char *reason, BOOL close)
{
    char buf[256];
    int n = snprintf(buf, sizeof(buf), "HTTP/1.1 %d %s\r\nContent-Type: text/html\r\nServer: Microsoft-HTTPAPI/2.0\r\n"
                     "%sContent-Length: 0\r\n\r\n", status, reason, close ? "Connection: close\r\n" : "");
    send_all(s, buf, (size_t)n);
}

/* ---------------------------------------------------------------- matching */

static void lower(char *s) { for (; *s; s++) if (*s >= 'A' && *s <= 'Z') *s += 32; }

static BOOL is_loopback_host(const char *h)
{
    return !strcmp(h, "localhost") || !strcmp(h, "127.0.0.1") || !strcmp(h, "[::1]");
}

/* "http://host:port/path/" into @u; FALSE if it is not one */
static BOOL parse_prefix(PCWSTR url, Url *u, BOOL *https)
{
    char a[1400];
    if (!url || WideCharToMultiByte(CP_UTF8, 0, url, -1, a, sizeof(a), 0, 0) <= 0) return FALSE;
    const char *p = a;
    if (!_strnicmp(p, "http://", 7)) { p += 7; *https = FALSE; }
    else if (!_strnicmp(p, "https://", 8)) { p += 8; *https = TRUE; }
    else return FALSE;
    const char *slash = strchr(p, '/');
    if (!slash) return FALSE;
    const char *colon = 0;
    if (*p == '[') { const char *e = strchr(p, ']'); if (!e || e > slash) return FALSE; colon = e[1] == ':' ? e + 1 : 0; }
    else { for (const char *q = p; q < slash; q++) if (*q == ':') colon = q; }
    const char *hend = colon ? colon : slash;
    if (hend == p || hend - p >= (int)sizeof(u->host)) return FALSE;
    memcpy(u->host, p, (size_t)(hend - p));
    u->host[hend - p] = 0;
    lower(u->host);
    u->port = *https ? 443 : 80;
    if (colon) {
        long port = strtol(colon + 1, 0, 10);
        if (port <= 0 || port > 65535) return FALSE;
        u->port = (USHORT)port;
    }
    size_t plen = strlen(slash);
    if (plen + 2 >= sizeof(u->path)) return FALSE;
    memcpy(u->path, slash, plen + 1);
    if (u->path[plen - 1] != '/') { u->path[plen] = '/'; u->path[plen + 1] = 0; }
    lower(u->path);
    return TRUE;
}

/* The request's path, decoded and in lower case, for matching prefixes */
static void match_path(const char *target, char *out, size_t cap)
{
    if (!_strnicmp(target, "http://", 7)) { target = strchr(target + 7, '/'); if (!target) target = "/"; }
    size_t n = 0;
    for (const char *p = target; *p && *p != '?' && *p != '#' && n + 1 < cap; p++) {
        char ch = *p;
        if (ch == '%' && p[1] && p[2]) {
            char hex[3] = { p[1], p[2], 0 };
            char *end;
            long v = strtol(hex, &end, 16);
            if (!*end) { ch = (char)v; p += 2; }
        }
        out[n++] = ch >= 'A' && ch <= 'Z' ? ch + 32 : ch;
    }
    out[n] = 0;
}

/* The group and URL a request goes to: the longest matching prefix */
static Url *route(USHORT port, const char *host, const char *path, Group **group)
{
    Url *best = 0;
    size_t best_len = 0;
    *group = 0;
    for (Group *g = g_groups; g; g = g->next) {
        if (!g->queue) continue;
        for (Url *u = g->urls; u; u = u->next) {
            if (u->port != port) continue;
            BOOL wild = !strcmp(u->host, "+") || !strcmp(u->host, "*");
            if (!wild && strcmp(u->host, host)) {
                /* "localhost" also answers 127.0.0.1 and ::1, as http.sys treats them */
                if (!(is_loopback_host(u->host) && is_loopback_host(host))) continue;
            }
            size_t ul = strlen(u->path);
            BOOL match = !strncmp(path, u->path, ul) ||
                         (strlen(path) == ul - 1 && !strncmp(path, u->path, ul - 1));
            if (match && (ul > best_len || !best)) { best = u; best_len = ul; *group = g; }
        }
    }
    return best;
}

/* ------------------------------------------------------------ the request */

static const char *const g_known[HttpHeaderRequestMaximum] = {
    "cache-control", "connection", "date", "keep-alive", "pragma", "trailer", "transfer-encoding",
    "upgrade", "via", "warning", "allow", "content-length", "content-type", "content-encoding",
    "content-language", "content-location", "content-md5", "content-range", "expires",
    "last-modified", "accept", "accept-charset", "accept-encoding", "accept-language",
    "authorization", "cookie", "expect", "from", "host", "if-match", "if-modified-since",
    "if-none-match", "if-range", "if-unmodified-since", "max-forwards", "proxy-authorization",
    "referer", "range", "te", "translate", "user-agent",
};

static const char *const g_known_response[HttpHeaderResponseMaximum] = {
    "Cache-Control", "Connection", "Date", "Keep-Alive", "Pragma", "Trailer", "Transfer-Encoding",
    "Upgrade", "Via", "Warning", "Allow", "Content-Length", "Content-Type", "Content-Encoding",
    "Content-Language", "Content-Location", "Content-MD5", "Content-Range", "Expires",
    "Last-Modified", "Accept-Ranges", "Age", "ETag", "Location", "Proxy-Authenticate",
    "Retry-After", "Server", "Set-Cookie", "Vary", "WWW-Authenticate",
};

static const char *const g_verbs[HttpVerbMaximum] = {
    0, 0, 0, "OPTIONS", "GET", "HEAD", "POST", "PUT", "DELETE", "TRACE", "CONNECT", "TRACK",
    "MOVE", "COPY", "PROPFIND", "PROPPATCH", "MKCOL", "LOCK", "UNLOCK", "SEARCH",
};

static int known_index(const char *name)
{
    for (int i = 0; i < HttpHeaderRequestMaximum; i++) if (!_stricmp(name, g_known[i])) return i;
    return -1;
}

static const char *header(Req *r, const char *name)
{
    for (int i = 0; i < r->nheaders; i++) if (!_stricmp(r->names[i], name)) return r->values[i];
    return 0;
}

static size_t align8(size_t n) { return (n + 7) & ~(size_t)7; }

/* The bytes of @s decoded from %XX and UTF-8 into UTF-16 at @out (cap
 * characters); its length in characters */
static int cook_path(const char *s, size_t n, WCHAR *out, int cap)
{
    char *tmp = malloc(n + 1);
    if (!tmp) return 0;
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '%' && i + 2 < n) {
            char hex[3] = { s[i + 1], s[i + 2], 0 };
            char *end;
            long v = strtol(hex, &end, 16);
            if (!*end) { tmp[k++] = (char)v; i += 2; continue; }
        }
        tmp[k++] = s[i];
    }
    int w = k ? MultiByteToWideChar(CP_UTF8, 0, tmp, (int)k, out, cap) : 0;
    if (k && !w) w = MultiByteToWideChar(CP_ACP, 0, tmp, (int)k, out, cap);
    free(tmp);
    return w;
}

/* Write @r into the caller's buffer as an HTTP_REQUEST_V2.  Returns the
 * size the request needs; when @len is smaller nothing is written but
 * the request's id (so the caller can ask again for it) */
static ULONG write_request(Req *r, ULONG flags, void *buf, ULONG len, ULONG *body_copied)
{
    *body_copied = 0;
    const char *host = header(r, "host");
    char hostbuf[64];
    if (!host || !*host) {
        snprintf(hostbuf, sizeof(hostbuf), "127.0.0.1:%u", r->conn->port);
        host = hostbuf;
    }
    const char *t = r->target;
    if (!_strnicmp(t, "http://", 7)) {               /* an absolute URI: its path */
        const char *p = strchr(t + 7, '/');
        t = p ? p : "/";
    }
    const char *q = strchr(t, '?');
    size_t path_bytes = q ? (size_t)(q - t) : strlen(t);
    size_t query_bytes = q ? strlen(q) : 0;
    char hostport[300];
    if (strchr(host, ':') && host[0] != '[') snprintf(hostport, sizeof(hostport), "%s", host);
    else if (host[0] == '[' && strstr(host, "]:")) snprintf(hostport, sizeof(hostport), "%s", host);
    else snprintf(hostport, sizeof(hostport), "%s:%u", host, r->conn->port);
    int host_chars = MultiByteToWideChar(CP_UTF8, 0, hostport, -1, 0, 0) - 1;
    if (host_chars < 0) host_chars = 0;
    int path_cap = (int)path_bytes + 1;
    int query_chars = query_bytes ? MultiByteToWideChar(CP_UTF8, 0, q, (int)query_bytes, 0, 0) : 0;

    int verb = HttpVerbUnknown;
    for (int i = HttpVerbOPTIONS; i < HttpVerbMaximum; i++) if (!strcmp(r->method, g_verbs[i])) { verb = i; break; }

    int unknown = 0;
    for (int i = 0; i < r->nheaders; i++) if (known_index(r->names[i]) < 0) unknown++;

    /* sizes */
    size_t need = align8(sizeof(HTTP_REQUEST_V2));
    size_t at_addr = need; need += 2 * align8(sizeof(struct sockaddr_storage));
    size_t at_unknown = need; need += align8(sizeof(HTTP_UNKNOWN_HEADER) * (size_t)unknown);
    size_t at_chunk = need; need += align8(sizeof(HTTP_DATA_CHUNK));
    size_t at_url = need; need += align8(sizeof(WCHAR) * (7 + (size_t)host_chars + (size_t)path_cap + (size_t)query_chars + 1));
    size_t at_strings = need;
    size_t strings = strlen(r->target) + 1 + (verb == HttpVerbUnknown ? strlen(r->method) + 1 : 0);
    for (int i = 0; i < r->nheaders; i++) strings += strlen(r->names[i]) + strlen(r->values[i]) + 4;
    need += align8(strings);
    size_t at_body = need;
    if (need > 0xFFFFFFF0u) return 0xFFFFFFF0u;

    if (len < need) {
        if (len >= sizeof(HTTP_REQUEST_V1)) ((HTTP_REQUEST_V1 *)buf)->RequestId = r->id;
        return (ULONG)need;
    }

    char *b = buf;
    memset(b, 0, need);
    HTTP_REQUEST_V2 *rq2 = (HTTP_REQUEST_V2 *)b;
    HTTP_REQUEST_V1 *rq = &rq2->v1;
    rq->ConnectionId = r->conn->id;
    rq->RequestId = r->id;
    rq->UrlContext = r->context;
    rq->Version.MajorVersion = r->major;
    rq->Version.MinorVersion = r->minor;
    rq->Verb = (HTTP_VERB)verb;
    rq->RawConnectionId = r->conn->id;

    struct sockaddr *remote = (struct sockaddr *)(b + at_addr);
    struct sockaddr *local = (struct sockaddr *)(b + at_addr + align8(sizeof(struct sockaddr_storage)));
    memcpy(remote, &r->conn->remote, (size_t)r->conn->remote_len);
    memcpy(local, &r->conn->local, (size_t)r->conn->local_len);
    rq->Address.pRemoteAddress = remote;
    rq->Address.pLocalAddress = local;

    /* the cooked URL: http://host:port/path?query */
    WCHAR *url = (WCHAR *)(b + at_url), *w = url;
    memcpy(w, L"http://", 7 * sizeof(WCHAR)); w += 7;
    WCHAR *whost = w;
    if (host_chars) MultiByteToWideChar(CP_UTF8, 0, hostport, -1, w, host_chars + 1);
    w += host_chars;
    WCHAR *wpath = w;
    int pc = path_bytes ? cook_path(t, path_bytes, w, path_cap) : 0;
    if (!pc) { *w = L'/'; pc = 1; }
    w += pc;
    WCHAR *wquery = w;
    if (query_chars) MultiByteToWideChar(CP_UTF8, 0, q, (int)query_bytes, w, query_chars);
    w += query_chars;
    *w = 0;
    rq->CookedUrl.pFullUrl = url;
    rq->CookedUrl.FullUrlLength = (USHORT)((w - url) * sizeof(WCHAR));
    rq->CookedUrl.pHost = whost;
    rq->CookedUrl.HostLength = (USHORT)(host_chars * sizeof(WCHAR));
    rq->CookedUrl.pAbsPath = wpath;
    rq->CookedUrl.AbsPathLength = (USHORT)(pc * sizeof(WCHAR));
    rq->CookedUrl.pQueryString = query_chars ? wquery : 0;
    rq->CookedUrl.QueryStringLength = (USHORT)(query_chars * sizeof(WCHAR));

    /* strings: the raw URL, the verb, the headers */
    char *s = b + at_strings;
    size_t n = strlen(r->target);
    memcpy(s, r->target, n + 1);
    rq->pRawUrl = s;
    rq->RawUrlLength = (USHORT)n;
    s += n + 1;
    if (verb == HttpVerbUnknown) {
        n = strlen(r->method);
        memcpy(s, r->method, n + 1);
        rq->pUnknownVerb = s;
        rq->UnknownVerbLength = (USHORT)n;
        s += n + 1;
    }
    HTTP_UNKNOWN_HEADER *uh = (HTTP_UNKNOWN_HEADER *)(b + at_unknown);
    for (int i = 0; i < r->nheaders; i++) {
        int k = known_index(r->names[i]);
        size_t vl = strlen(r->values[i]);
        if (k >= 0) {
            HTTP_KNOWN_HEADER *kh = &rq->Headers.KnownHeaders[k];
            if (kh->pRawValue) {                        /* a header given twice: one value, comma-separated */
                char *joined = s;
                memcpy(s, kh->pRawValue, kh->RawValueLength); s += kh->RawValueLength;
                *s++ = ','; *s++ = ' ';
                memcpy(s, r->values[i], vl); s += vl;
                *s++ = 0;
                kh->RawValueLength = (USHORT)(s - joined - 1);
                kh->pRawValue = joined;
            } else {
                memcpy(s, r->values[i], vl + 1);
                kh->pRawValue = s;
                kh->RawValueLength = (USHORT)vl;
                s += vl + 1;
            }
        } else {
            size_t nl = strlen(r->names[i]);
            memcpy(s, r->names[i], nl + 1);
            uh->pName = s; uh->NameLength = (USHORT)nl; s += nl + 1;
            memcpy(s, r->values[i], vl + 1);
            uh->pRawValue = s; uh->RawValueLength = (USHORT)vl; s += vl + 1;
            uh++;
            rq->Headers.UnknownHeaderCount++;
        }
    }
    rq->Headers.pUnknownHeaders = rq->Headers.UnknownHeaderCount ? (HTTP_UNKNOWN_HEADER *)(b + at_unknown) : 0;
    rq->BytesReceived = r->head_len + r->body_len;

    /* the body, as much as fits, when asked for */
    ULONG left = r->body_len - r->body_pos;
    if ((flags & HTTP_RECEIVE_REQUEST_FLAG_COPY_BODY) && left && len > at_body) {
        ULONG k = len - (ULONG)at_body;
        if (k > left) k = left;
        memcpy(b + at_body, r->body + r->body_pos, k);
        HTTP_DATA_CHUNK *ch = (HTTP_DATA_CHUNK *)(b + at_chunk);
        ch->DataChunkType = HttpDataChunkFromMemory;
        ch->FromMemory.pBuffer = b + at_body;
        ch->FromMemory.BufferLength = k;
        rq->EntityChunkCount = 1;
        rq->pEntityChunks = ch;
        *body_copied = k;
        left -= k;
    }
    if (left) rq->Flags |= HTTP_REQUEST_FLAG_MORE_ENTITY_BODY_EXISTS;
    return (ULONG)(at_body + *body_copied);
}

/* Give @r to @v (both off their lists); when @v's buffer is too small
 * @r is held for a second call with its id (ERROR_MORE_DATA) */
static void deliver(Queue *q, Req *r, Recv *v, Dones *ds)
{
    ULONG copied;
    ULONG need = write_request(r, v->flags, v->buf, v->len, &copied);
    if (need > v->len) {
        r->next = q->held; q->held = r;
        v->error = ERROR_MORE_DATA;
        v->got = need;
    } else {
        r->body_pos += copied;
        r->next = q->active; q->active = r;
        v->error = NO_ERROR;
        v->got = need;
    }
    if (v->bytes && !v->ov) *v->bytes = v->got;
    if (v->ov) {
        LONG st = v->error == NO_ERROR ? ST_SUCCESS : ST_BUFFER_OVERFLOW;
        if (v->pended) add_pended(ds, v->port, v->key, v->ov, st, v->got);
        else add_done(ds, q->h, v->ov, st, v->got);
        free(v);
    } else {
        SetEvent(v->done);
    }
}

/* Hand waiting requests to waiting receives */
static void pump(Queue *q, Dones *ds)
{
    for (Recv **pv = &q->recvs; *pv; ) {
        Recv *v = *pv;
        if (v->want) { pv = &v->next; continue; }
        if (!q->arrived) break;
        Req *r = q->arrived;
        q->arrived = r->next;
        r->next = 0;
        *pv = v->next;
        deliver(q, r, v, ds);
    }
}

/* -------------------------------------------------------- the connection */

static int recv_some(SOCKET s, char *p, int n)
{
    int k = recv(s, p, n, 0);
    return k > 0 ? k : 0;
}

typedef struct Reader { SOCKET s; char *buf; int len, pos; } Reader;  /* bytes read past the head */

static int reader_get(Reader *rd, char *out, int n)
{
    if (rd->pos < rd->len) {
        int k = rd->len - rd->pos;
        if (k > n) k = n;
        memcpy(out, rd->buf + rd->pos, (size_t)k);
        rd->pos += k;
        return k;
    }
    return recv_some(rd->s, out, n);
}

static BOOL reader_line(Reader *rd, char *out, int cap)
{
    int n = 0;
    for (;;) {
        char ch;
        if (reader_get(rd, &ch, 1) != 1) return FALSE;
        if (ch == '\n') break;
        if (n + 1 < cap) out[n++] = ch;
    }
    if (n && out[n - 1] == '\r') n--;
    out[n] = 0;
    return TRUE;
}

/* The body: Content-Length bytes, or chunked */
static BOOL read_body(Reader *rd, Req *r)
{
    const char *te = header(r, "transfer-encoding");
    const char *cl = header(r, "content-length");
    if (te && strstr(te, "chunked")) {
        size_t cap = 4096, len = 0;
        char *b = malloc(cap);
        if (!b) return FALSE;
        for (;;) {
            char line[256];
            if (!reader_line(rd, line, sizeof(line))) { free(b); return FALSE; }
            unsigned long size = strtoul(line, 0, 16);
            if (!size) {                                    /* trailers, up to an empty line */
                while (reader_line(rd, line, sizeof(line)) && line[0]) ;
                break;
            }
            if (len + size > MAX_BODY) { free(b); return FALSE; }
            if (len + size > cap) {
                while (len + size > cap) cap *= 2;
                char *nb = realloc(b, cap);
                if (!nb) { free(b); return FALSE; }
                b = nb;
            }
            for (unsigned long got = 0; got < size; ) {
                int k = reader_get(rd, b + len + got, (int)(size - got > 65536 ? 65536 : size - got));
                if (k <= 0) { free(b); return FALSE; }
                got += (unsigned long)k;
            }
            len += size;
            reader_line(rd, line, sizeof(line));            /* the chunk's CRLF */
        }
        r->body = b;
        r->body_len = (ULONG)len;
        return TRUE;
    }
    if (cl) {
        unsigned long long n = strtoull(cl, 0, 10);
        if (n > MAX_BODY) return FALSE;
        if (!n) return TRUE;
        r->body = malloc((size_t)n);
        if (!r->body) return FALSE;
        for (unsigned long long got = 0; got < n; ) {
            int k = reader_get(rd, r->body + got, (int)(n - got > 65536 ? 65536 : n - got));
            if (k <= 0) return FALSE;
            got += (unsigned long long)k;
        }
        r->body_len = (ULONG)n;
    }
    return TRUE;
}

/* Split @r->head (NUL-terminated) into its request line and headers */
static BOOL parse_head(Req *r)
{
    char *p = r->head;
    char *eol = strstr(p, "\r\n");
    if (!eol) return FALSE;
    *eol = 0;
    r->method = p;
    char *sp = strchr(p, ' ');
    if (!sp) return FALSE;
    *sp = 0;
    r->target = sp + 1;
    sp = strchr(r->target, ' ');
    if (!sp) return FALSE;
    *sp = 0;
    const char *ver = sp + 1;
    if (strncmp(ver, "HTTP/", 5) || !ver[5] || ver[6] != '.') return FALSE;
    r->major = (USHORT)(ver[5] - '0');
    r->minor = (USHORT)(ver[7] - '0');
    if (!*r->method || !*r->target) return FALSE;

    int cap = 0;
    for (char *c = eol + 2; *c; c++) if (*c == '\n') cap++;
    r->names = calloc((size_t)cap + 1, sizeof(char *));
    r->values = calloc((size_t)cap + 1, sizeof(char *));
    if (!r->names || !r->values) return FALSE;
    for (char *line = eol + 2; *line; ) {
        char *e = strstr(line, "\r\n");
        if (!e) e = line + strlen(line);
        char *next = *e ? e + 2 : e;
        *e = 0;
        if (!*line) break;
        char *colon = strchr(line, ':');
        if (colon && r->nheaders < cap + 1) {
            *colon = 0;
            char *v = colon + 1;
            while (*v == ' ' || *v == '\t') v++;
            char *end = v + strlen(v);
            while (end > v && (end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
            r->names[r->nheaders] = line;
            r->values[r->nheaders] = v;
            r->nheaders++;
        }
        line = next;
    }
    r->head_request = !strcmp(r->method, "HEAD");
    const char *conn = header(r, "connection");
    if (r->major == 1 && r->minor == 0) r->keep_alive = conn && !_strnicmp(conn, "keep-alive", 10);
    else r->keep_alive = !(conn && strstr(conn, "close"));
    return TRUE;
}

static void close_conn(Conn *c, Dones *ds)
{
    /* under the lock: wake HttpWaitForDisconnect */
    c->closed = TRUE;
    for (Waiter *w = c->waiters; w; ) {
        Waiter *n = w->next;
        add_pended(ds, w->port, w->key, w->ov, ST_SUCCESS, 0);
        free(w);
        w = n;
    }
    c->waiters = 0;
    for (Conn **p = &g_conns; *p; p = &(*p)->next) if (*p == c) { *p = c->next; break; }
}

static DWORD WINAPI conn_thread(void *arg)
{
    Conn *c = arg;
    char *buf = malloc(MAX_HEAD + 1);
    int have = 0;
    while (buf) {
        /* the head */
        char *end = 0;
        while (!(end = have >= 4 ? strstr(buf, "\r\n\r\n") : 0)) {
            if (have >= MAX_HEAD) { send_simple(c->s, 431, "Request Header Fields Too Large", TRUE); goto out; }
            int k = recv_some(c->s, buf + have, MAX_HEAD - have);
            if (!k) goto out;
            have += k;
            buf[have] = 0;
            /* (leading empty lines between requests are allowed) */
            while (have >= 2 && buf[0] == '\r' && buf[1] == '\n') { memmove(buf, buf + 2, (size_t)have - 1); have -= 2; }
        }
        int head_len = (int)(end - buf) + 4;
        Req *r = calloc(1, sizeof(*r));
        if (!r) goto out;
        r->head = malloc((size_t)head_len + 1);
        if (!r->head) { free(r); goto out; }
        memcpy(r->head, buf, (size_t)head_len);
        r->head[head_len] = 0;
        r->head_len = (ULONG)head_len;
        r->conn = c;
        Reader rd = { c->s, buf + head_len, have - head_len, 0 };
        if (!parse_head(r)) { send_simple(c->s, 400, "Bad Request", TRUE); free_req(r); goto out; }
        const char *expect = header(r, "expect");
        if (expect && !_stricmp(expect, "100-continue") && r->minor >= 1)
            send_all(c->s, "HTTP/1.1 100 Continue\r\n\r\n", 25);
        if (!read_body(&rd, r)) { send_simple(c->s, 400, "Bad Request", TRUE); free_req(r); goto out; }
        /* keep what was read past this request for the next one */
        int rest = rd.len - rd.pos;
        if (rest > 0) memmove(buf, rd.buf + rd.pos, (size_t)rest);
        have = rest > 0 ? rest : 0;
        buf[have] = 0;

        /* where it goes */
        char hostname[300] = "";
        const char *h = header(r, "host");
        if (h) {
            snprintf(hostname, sizeof(hostname), "%s", h);
            char *colon = hostname[0] == '[' ? strstr(hostname, "]:") : strrchr(hostname, ':');
            if (colon) colon[hostname[0] == '[' ? 1 : 0] = 0;
            lower(hostname);
        }
        char path[1024];
        match_path(r->target, path, sizeof(path));
        Dones ds = { .n = 0 };
        lock();
        Group *g;
        Url *u = route(c->port, hostname, path, &g);
        Queue *q = u ? g->queue : 0;
        if (q && !q->shut) {
            r->id = new_id();
            r->context = u->context;
            ResetEvent(c->finished);
            Req **tail = &q->arrived;
            while (*tail) tail = &(*tail)->next;
            *tail = r;
            pump(q, &ds);
            unlock();
            run_dones(&ds);
            WaitForSingleObject(c->finished, INFINITE);  /* until its response is done */
            if (c->close_after) goto out;
            continue;
        }
        unlock();
        BOOL close = !r->keep_alive;
        if (u) send_simple(c->s, 503, "Service Unavailable", close);
        else send_simple(c->s, 404, "Not Found", close);
        free_req(r);
        if (close) goto out;
    }
out:
    free(buf);
    shutdown(c->s, SD_BOTH);
    closesocket(c->s);
    Dones ds = { .n = 0 };
    lock();
    close_conn(c, &ds);
    unlock();
    run_dones(&ds);
    conn_release(c);
    return 0;
}

static DWORD WINAPI accept_thread(void *arg)
{
    USHORT port = (USHORT)(ULONG_PTR)((void **)arg)[0];
    SOCKET s = (SOCKET)(ULONG_PTR)((void **)arg)[1];
    free(arg);
    for (;;) {
        struct sockaddr_storage from;
        int fl = sizeof(from);
        SOCKET a = accept(s, (struct sockaddr *)&from, &fl);
        if (a == INVALID_SOCKET) break;
        Conn *c = calloc(1, sizeof(*c));
        if (!c) { closesocket(a); continue; }
        c->s = a;
        c->remote = from;
        c->remote_len = fl;
        c->local_len = sizeof(c->local);
        getsockname(a, (struct sockaddr *)&c->local, &c->local_len);
        c->port = port;
        c->refs = 1;                                         /* the connection thread's */
        c->finished = CreateEventW(0, TRUE, FALSE, 0);
        int one = 1;
        setsockopt(a, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof(one));
        lock();
        c->id = new_id();
        c->next = g_conns;
        g_conns = c;
        unlock();
        HANDLE t = CreateThread(0, 256 * 1024, conn_thread, c, 0, 0);
        if (t) CloseHandle(t);
        else {
            Dones ds = { .n = 0 };
            lock(); close_conn(c, &ds); unlock();
            closesocket(a);
            conn_release(c);
        }
    }
    return 0;
}

static SOCKET listen_on(int family, BOOL any, USHORT port, ULONG *error)
{
    SOCKET s = socket(family, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) { *error = ERROR_NOT_SUPPORTED; return s; }
    int one = 1;
    /* (connections accepted here inherit this, so the port can be listened
     * on again while closed ones from it wait out TIME-WAIT, as on Windows;
     * a second listener on the port is still refused) */
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
    struct sockaddr_storage a;
    memset(&a, 0, sizeof(a));
    int alen;
    if (family == AF_INET) {
        struct sockaddr_in *v4 = (struct sockaddr_in *)&a;
        v4->sin_family = AF_INET;
        v4->sin_port = htons(port);
        v4->sin_addr.s_addr = htonl(any ? INADDR_ANY : INADDR_LOOPBACK);
        alen = sizeof(*v4);
    } else {
        struct sockaddr_in6 *v6 = (struct sockaddr_in6 *)&a;
        v6->sin6_family = AF_INET6;
        v6->sin6_port = htons(port);
        if (!any) v6->sin6_addr = in6addr_loopback;
        alen = sizeof(*v6);
        setsockopt(s, IPPROTO_IPV6, 27 /* IPV6_V6ONLY */, (const char *)&one, sizeof(one));
    }
    if (bind(s, (struct sockaddr *)&a, alen) || listen(s, SOMAXCONN)) {
        *error = WSAGetLastError() == WSAEADDRINUSE ? ERROR_SHARING_VIOLATION : ERROR_ACCESS_DENIED;
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

static void start_accepting(Listener *l, SOCKET s)
{
    void **arg = malloc(2 * sizeof(void *));
    if (!arg) return;
    arg[0] = (void *)(ULONG_PTR)l->port;
    arg[1] = (void *)(ULONG_PTR)s;
    HANDLE t = CreateThread(0, 64 * 1024, accept_thread, arg, 0, 0);
    if (t) CloseHandle(t); else free(arg);
}

static void stop_listener(Listener *l)
{
    for (int i = 0; i < 2; i++) if (l->s[i] != INVALID_SOCKET) { closesocket(l->s[i]); l->s[i] = INVALID_SOCKET; }
}

/* Listening sockets for @port (loopback alone unless @any); under the lock */
static ULONG open_port(USHORT port, BOOL any)
{
    Listener *l;
    for (l = g_listeners; l; l = l->next) if (l->port == port) break;
    if (l && (l->any || !any)) { l->refs++; return NO_ERROR; }
    ULONG error = NO_ERROR;
    SOCKET v4 = listen_on(AF_INET, any, port, &error);
    if (v4 == INVALID_SOCKET && l && !l->any) {          /* (our own loopback socket holds the port) */
        stop_listener(l);
        error = NO_ERROR;
        v4 = listen_on(AF_INET, any, port, &error);
    }
    if (v4 == INVALID_SOCKET) return error;
    ULONG e6 = 0;
    SOCKET v6 = listen_on(AF_INET6, any, port, &e6);     /* (no IPv6 is fine) */
    if (l) stop_listener(l);
    else {
        l = calloc(1, sizeof(*l));
        if (!l) { closesocket(v4); if (v6 != INVALID_SOCKET) closesocket(v6); return ERROR_NOT_ENOUGH_MEMORY; }
        l->port = port;
        l->next = g_listeners;
        g_listeners = l;
    }
    l->any = any;
    l->s[0] = v4;
    l->s[1] = v6;
    l->refs++;
    start_accepting(l, v4);
    if (v6 != INVALID_SOCKET) start_accepting(l, v6);
    return NO_ERROR;
}

static void close_port(USHORT port)
{
    for (Listener **p = &g_listeners; *p; p = &(*p)->next) {
        Listener *l = *p;
        if (l->port != port) continue;
        if (--l->refs > 0) return;
        stop_listener(l);
        *p = l->next;
        free(l);
        return;
    }
}

/* ------------------------------------------------------------- the API */

HTTPAPI_LINKAGE ULONG WINAPI HttpInitialize(HTTPAPI_VERSION version, ULONG flags, PVOID reserved)
{
    (void)flags;
    if (reserved || (version.HttpApiMajorVersion != 1 && version.HttpApiMajorVersion != 2)) return ERROR_INVALID_PARAMETER;
    WSADATA w;
    WSAStartup(MAKEWORD(2, 2), &w);
    return NO_ERROR;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpTerminate(ULONG flags, PVOID reserved)
{
    (void)flags; (void)reserved;
    return NO_ERROR;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpCreateServerSession(HTTPAPI_VERSION version, PHTTP_SERVER_SESSION_ID id, ULONG reserved)
{
    if (!id || reserved || version.HttpApiMajorVersion != 2) return ERROR_INVALID_PARAMETER;
    Session *s = calloc(1, sizeof(*s));
    if (!s) return ERROR_NOT_ENOUGH_MEMORY;
    lock();
    s->id = new_id();
    s->next = g_sessions;
    g_sessions = s;
    *id = s->id;
    unlock();
    return NO_ERROR;
}

static void drop_urls(Group *g)
{
    while (g->urls) {
        Url *u = g->urls;
        g->urls = u->next;
        close_port(u->port);
        free(u->text);
        free(u);
    }
}

static ULONG close_group(HTTP_URL_GROUP_ID id)
{
    for (Group **p = &g_groups; *p; p = &(*p)->next) {
        if ((*p)->id != id) continue;
        Group *g = *p;
        *p = g->next;
        drop_urls(g);
        free(g);
        return NO_ERROR;
    }
    return ERROR_INVALID_PARAMETER;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpCloseServerSession(HTTP_SERVER_SESSION_ID id)
{
    lock();
    Session **p;
    for (p = &g_sessions; *p; p = &(*p)->next) if ((*p)->id == id) break;
    if (!*p) { unlock(); return ERROR_INVALID_PARAMETER; }
    Session *s = *p;
    *p = s->next;
    for (Group *g = g_groups; g; ) {
        Group *n = g->next;
        if (g->session == id) close_group(g->id);
        g = n;
    }
    unlock();
    free(s);
    return NO_ERROR;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpCreateUrlGroup(HTTP_SERVER_SESSION_ID session, PHTTP_URL_GROUP_ID id, ULONG reserved)
{
    if (!id || reserved) return ERROR_INVALID_PARAMETER;
    lock();
    Session *s;
    for (s = g_sessions; s; s = s->next) if (s->id == session) break;
    Group *g = s ? calloc(1, sizeof(*g)) : 0;
    if (!g) { unlock(); return s ? ERROR_NOT_ENOUGH_MEMORY : ERROR_INVALID_PARAMETER; }
    g->id = new_id();
    g->session = session;
    g->next = g_groups;
    g_groups = g;
    *id = g->id;
    unlock();
    return NO_ERROR;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpCloseUrlGroup(HTTP_URL_GROUP_ID id)
{
    lock();
    ULONG e = close_group(id);
    unlock();
    return e;
}

static ULONG add_url(Group *g, PCWSTR url, HTTP_URL_CONTEXT context)
{
    Url *u = calloc(1, sizeof(*u));
    if (!u) return ERROR_NOT_ENOUGH_MEMORY;
    BOOL https = FALSE;
    if (!parse_prefix(url, u, &https)) { free(u); return ERROR_INVALID_PARAMETER; }
    if (https) { free(u); return ERROR_NOT_SUPPORTED; }
    for (Group *o = g_groups; o; o = o->next)
        for (Url *x = o->urls; x; x = x->next)
            if (x->port == u->port && !strcmp(x->host, u->host) && !strcmp(x->path, u->path)) { free(u); return ERROR_ALREADY_EXISTS; }
    size_t n = wcslen(url) + 1;
    u->text = malloc(n * sizeof(WCHAR));
    if (!u->text) { free(u); return ERROR_NOT_ENOUGH_MEMORY; }
    memcpy(u->text, url, n * sizeof(WCHAR));
    u->context = context;
    ULONG e = open_port(u->port, !is_loopback_host(u->host));
    if (e) { free(u->text); free(u); return e; }
    u->next = g->urls;
    g->urls = u;
    return NO_ERROR;
}

static ULONG remove_url(Group *g, PCWSTR url, BOOL all)
{
    if (all) { drop_urls(g); return NO_ERROR; }
    for (Url **p = &g->urls; *p; p = &(*p)->next) {
        if (_wcsicmp((*p)->text, url)) continue;
        Url *u = *p;
        *p = u->next;
        close_port(u->port);
        free(u->text);
        free(u);
        return NO_ERROR;
    }
    return ERROR_FILE_NOT_FOUND;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpAddUrlToUrlGroup(HTTP_URL_GROUP_ID id, PCWSTR url, HTTP_URL_CONTEXT context, ULONG reserved)
{
    if (reserved) return ERROR_INVALID_PARAMETER;
    lock();
    Group *g = find_group(id);
    ULONG e = g ? add_url(g, url, context) : ERROR_INVALID_PARAMETER;
    unlock();
    return e;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpRemoveUrlFromUrlGroup(HTTP_URL_GROUP_ID id, PCWSTR url, ULONG flags)
{
    lock();
    Group *g = find_group(id);
    ULONG e = g ? remove_url(g, url, (flags & HTTP_URL_FLAG_REMOVE_ALL) != 0) : ERROR_INVALID_PARAMETER;
    unlock();
    return e;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpSetUrlGroupProperty(HTTP_URL_GROUP_ID id, HTTP_SERVER_PROPERTY property, PVOID info, ULONG length)
{
    if (!info) return ERROR_INVALID_PARAMETER;
    lock();
    Group *g = find_group(id);
    ULONG e = g ? NO_ERROR : ERROR_INVALID_PARAMETER;
    if (g && property == HttpServerBindingProperty) {
        HTTP_BINDING_INFO *b = info;
        if (length < sizeof(*b)) e = ERROR_INVALID_PARAMETER;
        else if (!b->Flags.Present) g->queue = 0;
        else if (!(g->queue = find_queue(b->RequestQueueHandle))) e = ERROR_INVALID_PARAMETER;
    }
    unlock();
    return e;                       /* (time-outs, logging, authentication: accepted) */
}

HTTPAPI_LINKAGE ULONG WINAPI HttpQueryUrlGroupProperty(HTTP_URL_GROUP_ID id, HTTP_SERVER_PROPERTY property, PVOID info,
                                                       ULONG length, PULONG returned)
{
    (void)id; (void)property; (void)info; (void)length;
    if (returned) *returned = 0;
    return ERROR_NOT_SUPPORTED;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpSetServerSessionProperty(HTTP_SERVER_SESSION_ID id, HTTP_SERVER_PROPERTY property,
                                                          PVOID info, ULONG length)
{
    (void)id; (void)property; (void)length;
    return info ? NO_ERROR : ERROR_INVALID_PARAMETER;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpQueryServerSessionProperty(HTTP_SERVER_SESSION_ID id, HTTP_SERVER_PROPERTY property,
                                                            PVOID info, ULONG length, PULONG returned)
{
    (void)id; (void)property; (void)info; (void)length;
    if (returned) *returned = 0;
    return ERROR_NOT_SUPPORTED;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpSetRequestQueueProperty(HANDLE queue, HTTP_SERVER_PROPERTY property, PVOID info,
                                                         ULONG length, ULONG reserved1, PVOID reserved2)
{
    (void)property; (void)length; (void)reserved1; (void)reserved2;
    lock();
    BOOL ok = find_queue(queue) != 0;
    unlock();
    return ok && info ? NO_ERROR : ERROR_INVALID_PARAMETER;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpQueryRequestQueueProperty(HANDLE queue, HTTP_SERVER_PROPERTY property, PVOID info,
                                                           ULONG length, ULONG reserved1, PULONG returned, PVOID reserved2)
{
    (void)queue; (void)property; (void)info; (void)length; (void)reserved1; (void)reserved2;
    if (returned) *returned = 0;
    return ERROR_NOT_SUPPORTED;
}

static Queue *new_queue(void)
{
    Queue *q = calloc(1, sizeof(*q));
    if (!q) return 0;
    q->h = CreateEventW(0, TRUE, FALSE, 0);         /* a real handle, for completion ports */
    if (!q->h) { free(q); return 0; }
    return q;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpCreateRequestQueue(HTTPAPI_VERSION version, PCWSTR name, LPSECURITY_ATTRIBUTES sa,
                                                    ULONG flags, PHANDLE queue)
{
    (void)sa;
    if (!queue || version.HttpApiMajorVersion != 2) return ERROR_INVALID_PARAMETER;
    if (flags & HTTP_CREATE_REQUEST_QUEUE_FLAG_OPEN_EXISTING) return name ? ERROR_FILE_NOT_FOUND : ERROR_INVALID_PARAMETER;
    Queue *q = new_queue();
    if (!q) return ERROR_NOT_ENOUGH_MEMORY;
    lock();
    q->next = g_queues;
    g_queues = q;
    unlock();
    *queue = q->h;
    return NO_ERROR;
}

/* Stop @q: its waiting receives fail, its requests are dropped; under the lock */
static void shut_queue(Queue *q, Dones *ds)
{
    q->shut = TRUE;
    while (q->recvs) {
        Recv *v = q->recvs;
        q->recvs = v->next;
        v->error = ERROR_OPERATION_ABORTED;
        v->got = 0;
        if (v->ov) { add_pended(ds, v->port, v->key, v->ov, ST_CANCELLED, 0); free(v); }
        else SetEvent(v->done);
    }
    Req **lists[3] = { &q->arrived, &q->held, &q->active };
    for (int i = 0; i < 3; i++)
        while (*lists[i]) {
            Req *r = *lists[i];
            *lists[i] = r->next;
            if (i < 2) send_simple(r->conn->s, 503, "Service Unavailable", TRUE);
            finish_req(r, TRUE);
        }
    for (Group *g = g_groups; g; g = g->next) if (g->queue == q) g->queue = 0;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpShutdownRequestQueue(HANDLE queue)
{
    Dones ds = { .n = 0 };
    lock();
    Queue *q = find_queue(queue);
    if (q) shut_queue(q, &ds);
    unlock();
    run_dones(&ds);
    return q ? NO_ERROR : ERROR_INVALID_HANDLE;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpCloseRequestQueue(HANDLE queue)
{
    Dones ds = { .n = 0 };
    lock();
    Queue *q = find_queue(queue);
    if (q) {
        shut_queue(q, &ds);
        for (Queue **p = &g_queues; *p; p = &(*p)->next) if (*p == q) { *p = q->next; break; }
        if (q->v1group) close_group(q->v1group->id);
    }
    unlock();
    if (!q) return ERROR_INVALID_HANDLE;
    run_dones(&ds);
    CloseHandle(q->h);
    free(q);
    return NO_ERROR;
}

/* Version 1.0: a handle that is its own queue and URL group */
HTTPAPI_LINKAGE ULONG WINAPI HttpCreateHttpHandle(PHANDLE queue, ULONG reserved)
{
    if (!queue || reserved) return ERROR_INVALID_PARAMETER;
    Queue *q = new_queue();
    Group *g = calloc(1, sizeof(*g));
    if (!q || !g) { if (q) { CloseHandle(q->h); free(q); } free(g); return ERROR_NOT_ENOUGH_MEMORY; }
    lock();
    g->id = new_id();
    g->queue = q;
    g->next = g_groups;
    g_groups = g;
    q->v1group = g;
    q->next = g_queues;
    g_queues = q;
    unlock();
    *queue = q->h;
    return NO_ERROR;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpAddUrl(HANDLE queue, PCWSTR url, PVOID reserved)
{
    if (reserved) return ERROR_INVALID_PARAMETER;
    lock();
    Queue *q = find_queue(queue);
    ULONG e = q && q->v1group ? add_url(q->v1group, url, 0) : ERROR_INVALID_HANDLE;
    unlock();
    return e;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpRemoveUrl(HANDLE queue, PCWSTR url)
{
    lock();
    Queue *q = find_queue(queue);
    ULONG e = q && q->v1group ? remove_url(q->v1group, url, FALSE) : ERROR_INVALID_HANDLE;
    unlock();
    return e;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpReceiveHttpRequest(HANDLE queue, HTTP_REQUEST_ID id, ULONG flags, PHTTP_REQUEST request,
                                                    ULONG length, PULONG bytes, LPOVERLAPPED ov)
{
    if (!request || length < sizeof(HTTP_REQUEST_V1)) return length ? ERROR_INSUFFICIENT_BUFFER : ERROR_INVALID_PARAMETER;
    if (!ov && !bytes) return ERROR_INVALID_PARAMETER;
    Recv *v = calloc(1, sizeof(*v));
    if (!v) return ERROR_NOT_ENOUGH_MEMORY;
    v->want = id;
    v->flags = flags;
    v->buf = request;
    v->len = length;
    v->bytes = bytes;
    v->ov = ov;
    if (!ov) v->done = CreateEventW(0, TRUE, FALSE, 0);
    Dones ds = { .n = 0 };
    lock();
    Queue *q = find_queue(queue);
    if (!q || q->shut) {
        unlock();
        if (v->done) CloseHandle(v->done);
        free(v);
        return q ? ERROR_OPERATION_ABORTED : ERROR_INVALID_HANDLE;
    }
    if (id) {                                   /* the request given back for a bigger buffer */
        Req *r = take_req(&q->held, id);
        if (!r) {
            unlock();
            if (v->done) CloseHandle(v->done);
            free(v);
            return ERROR_INVALID_PARAMETER;
        }
        deliver(q, r, v, &ds);
    } else if (q->arrived) {
        Req *r = q->arrived;
        q->arrived = r->next;
        r->next = 0;
        deliver(q, r, v, &ds);
    } else {
        Recv **tail = &q->recvs;                /* to wait, in order */
        while (*tail) tail = &(*tail)->next;
        *tail = v;
        if (ov) {
            /* (pending: it finishes on the port the handle has now, with a
             * packet even on success, as a pended request does on Windows) */
            v->pended = TRUE;
            v->port = NovaIoPort(q->h, &v->key);
            unlock();
            return ERROR_IO_PENDING;
        }
        unlock();
        WaitForSingleObject(v->done, INFINITE);
        ULONG e = v->error;
        CloseHandle(v->done);
        free(v);
        return e;
    }
    unlock();
    if (ov) {
        /* (finished at once: the status, the event and a completion
         * packet unless the handle skips it on success) */
        ULONG e = ds.n && ds.d[0].status == ST_SUCCESS ? NO_ERROR : ERROR_MORE_DATA;
        if (bytes) *bytes = ds.n ? ds.d[0].bytes : 0;
        if (e == ERROR_MORE_DATA) {
            /* a synchronous ERROR_MORE_DATA is an error: no packet */
            ov->Internal = (ULONG_PTR)ST_BUFFER_OVERFLOW;
            ov->InternalHigh = ds.d[0].bytes;
            return e;
        }
        run_dones(&ds);
        return e;
    }
    ULONG e = v->error;
    CloseHandle(v->done);
    free(v);
    return e;
}

/* @req's request, handed out and not yet answered; under the lock */
static Req *active_req(HANDLE queue, HTTP_REQUEST_ID id, Queue **qq)
{
    Queue *q = find_queue(queue);
    *qq = q;
    return q ? find_req(q->active, id) : 0;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpReceiveRequestEntityBody(HANDLE queue, HTTP_REQUEST_ID id, ULONG flags, PVOID buffer,
                                                          ULONG length, PULONG bytes, LPOVERLAPPED ov)
{
    (void)flags;
    if (!buffer && length) return ERROR_INVALID_PARAMETER;
    lock();
    Queue *q;
    Req *r = active_req(queue, id, &q);
    if (!q) { unlock(); return ERROR_INVALID_HANDLE; }
    if (!r) { unlock(); return ERROR_CONNECTION_INVALID; }
    ULONG left = r->body_len - r->body_pos;
    if (!left) { unlock(); if (bytes) *bytes = 0; return ERROR_HANDLE_EOF; }
    ULONG k = left < length ? left : length;
    memcpy(buffer, r->body + r->body_pos, k);
    r->body_pos += k;
    HANDLE h = q->h;
    unlock();
    if (bytes) *bytes = k;
    if (ov) NovaIoComplete(h, ov, ST_SUCCESS, k);
    return NO_ERROR;
}

/* Data chunks onto the connection */
static BOOL send_chunks(SOCKET s, USHORT count, const HTTP_DATA_CHUNK *chunks, ULONG *sent, BOOL head_only)
{
    for (USHORT i = 0; i < count; i++) {
        const HTTP_DATA_CHUNK *c = &chunks[i];
        if (c->DataChunkType == HttpDataChunkFromMemory) {
            if (!head_only && !send_all(s, c->FromMemory.pBuffer, c->FromMemory.BufferLength)) return FALSE;
            *sent += c->FromMemory.BufferLength;
        } else if (c->DataChunkType == HttpDataChunkFromFileHandle) {
            ULONGLONG at = c->FromFileHandle.ByteRange.StartingOffset.QuadPart;
            ULONGLONG left = c->FromFileHandle.ByteRange.Length.QuadPart;
            char buf[65536];
            while (left) {
                OVERLAPPED o;
                memset(&o, 0, sizeof(o));
                o.Offset = (DWORD)at;
                o.OffsetHigh = (DWORD)(at >> 32);
                DWORD want = left < sizeof(buf) ? (DWORD)left : (DWORD)sizeof(buf), got = 0;
                if (!ReadFile(c->FromFileHandle.FileHandle, buf, want, &got, &o) || !got) {
                    if (left == HTTP_BYTE_RANGE_TO_EOF || got == 0) break;
                    return FALSE;
                }
                if (!head_only && !send_all(s, buf, got)) return FALSE;
                *sent += got;
                at += got;
                if (left != HTTP_BYTE_RANGE_TO_EOF) left -= got;
            }
        } else {
            return FALSE;
        }
    }
    return TRUE;
}

/* The end of a send: the request finishes unless more data follows */
static ULONG after_send(HANDLE queue, HTTP_REQUEST_ID id, ULONG flags, BOOL ok, BOOL close, ULONG sent,
                        PULONG bytes, LPOVERLAPPED ov)
{
    lock();
    Queue *q = find_queue(queue);
    Req *r = q ? take_req(&q->active, id) : 0;
    if (r) {
        if (ok && (flags & HTTP_SEND_RESPONSE_FLAG_MORE_DATA)) { r->next = q->active; q->active = r; r = 0; }
    }
    if (r) finish_req(r, !ok || close || (flags & HTTP_SEND_RESPONSE_FLAG_DISCONNECT));
    HANDLE h = q ? q->h : 0;
    unlock();
    if (!ok) return ERROR_CONNECTION_INVALID;
    if (bytes) *bytes = sent;
    if (ov && h) NovaIoComplete(h, ov, ST_SUCCESS, sent);
    return NO_ERROR;
}

static const char *reason_for(USHORT code)
{
    switch (code) {
    case 100: return "Continue"; case 101: return "Switching Protocols";
    case 200: return "OK"; case 201: return "Created"; case 202: return "Accepted"; case 204: return "No Content";
    case 206: return "Partial Content"; case 301: return "Moved Permanently"; case 302: return "Found";
    case 303: return "See Other"; case 304: return "Not Modified"; case 307: return "Temporary Redirect";
    case 308: return "Permanent Redirect";
    case 400: return "Bad Request"; case 401: return "Unauthorized"; case 403: return "Forbidden";
    case 404: return "Not Found"; case 405: return "Method Not Allowed"; case 409: return "Conflict";
    case 413: return "Payload Too Large"; case 500: return "Internal Server Error"; case 501: return "Not Implemented";
    case 503: return "Service Unavailable";
    }
    return "";
}

HTTPAPI_LINKAGE ULONG WINAPI HttpSendHttpResponse(HANDLE queue, HTTP_REQUEST_ID id, ULONG flags, PHTTP_RESPONSE response,
                                                  PVOID cache_policy, PULONG bytes, PVOID reserved1, ULONG reserved2,
                                                  LPOVERLAPPED ov, PVOID log)
{
    (void)cache_policy; (void)reserved1; (void)reserved2; (void)log;
    if (!response) return ERROR_INVALID_PARAMETER;
    lock();
    Queue *q;
    Req *r = active_req(queue, id, &q);
    if (!q) { unlock(); return ERROR_INVALID_HANDLE; }
    if (!r) { unlock(); return ERROR_CONNECTION_INVALID; }
    SOCKET s = r->conn->s;
    BOOL head_only = r->head_request;
    USHORT major = r->major, minor = r->minor;
    BOOL close = !r->keep_alive;
    unlock();

    /* the status line and the headers */
    size_t cap = 1024;
    const HTTP_RESPONSE_HEADERS *hd = &response->Headers;
    for (int i = 0; i < HttpHeaderResponseMaximum; i++) cap += hd->KnownHeaders[i].RawValueLength + 32;
    for (USHORT i = 0; i < hd->UnknownHeaderCount; i++)
        cap += hd->pUnknownHeaders[i].NameLength + hd->pUnknownHeaders[i].RawValueLength + 8;
    if (response->pReason) cap += response->ReasonLength;
    char *head = malloc(cap);
    if (!head) return ERROR_NOT_ENOUGH_MEMORY;
    size_t n = 0;
    if (response->Version.MajorVersion == 1 && response->Version.MinorVersion == 0) { major = 1; minor = 0; }
    if (major != 1) { major = 1; minor = 1; }
    n += (size_t)sprintf(head + n, "HTTP/%u.%u %u ", major, minor, response->StatusCode);
    if (response->pReason && response->ReasonLength) { memcpy(head + n, response->pReason, response->ReasonLength); n += response->ReasonLength; }
    else { const char *rs = reason_for(response->StatusCode); size_t rl = strlen(rs); memcpy(head + n, rs, rl); n += rl; }
    n += (size_t)sprintf(head + n, "\r\n");
    BOOL has_server = FALSE, has_date = FALSE;
    for (int i = 0; i < HttpHeaderResponseMaximum; i++) {
        const HTTP_KNOWN_HEADER *k = &hd->KnownHeaders[i];
        if (!k->pRawValue || !k->RawValueLength) continue;
        if (i == HttpHeaderServer) has_server = TRUE;
        if (i == HttpHeaderDate) has_date = TRUE;
        if (i == HttpHeaderConnection && k->RawValueLength >= 5 && !_strnicmp(k->pRawValue, "close", 5)) close = TRUE;
        n += (size_t)sprintf(head + n, "%s: ", g_known_response[i]);
        memcpy(head + n, k->pRawValue, k->RawValueLength); n += k->RawValueLength;
        head[n++] = '\r'; head[n++] = '\n';
    }
    for (USHORT i = 0; i < hd->UnknownHeaderCount; i++) {
        const HTTP_UNKNOWN_HEADER *u = &hd->pUnknownHeaders[i];
        if (!u->pName || !u->NameLength) continue;
        memcpy(head + n, u->pName, u->NameLength); n += u->NameLength;
        head[n++] = ':'; head[n++] = ' ';
        if (u->pRawValue) { memcpy(head + n, u->pRawValue, u->RawValueLength); n += u->RawValueLength; }
        head[n++] = '\r'; head[n++] = '\n';
    }
    if (!has_server) n += (size_t)sprintf(head + n, "Server: Microsoft-HTTPAPI/2.0\r\n");
    if (!has_date) {
        static const char *const days[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
        static const char *const months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
        SYSTEMTIME st;
        GetSystemTime(&st);
        n += (size_t)sprintf(head + n, "Date: %s, %02u %s %04u %02u:%02u:%02u GMT\r\n", days[st.wDayOfWeek % 7],
                             st.wDay, months[(st.wMonth + 11) % 12], st.wYear, st.wHour, st.wMinute, st.wSecond);
    }
    head[n++] = '\r'; head[n++] = '\n';
    BOOL ok = send_all(s, head, n);
    free(head);
    ULONG sent = 0;
    if (ok) ok = send_chunks(s, response->EntityChunkCount, response->pEntityChunks, &sent, head_only);
    return after_send(queue, id, flags, ok, close, (ULONG)n + sent, bytes, ov);
}

HTTPAPI_LINKAGE ULONG WINAPI HttpSendResponseEntityBody(HANDLE queue, HTTP_REQUEST_ID id, ULONG flags, USHORT count,
                                                        PHTTP_DATA_CHUNK chunks, PULONG bytes, PVOID reserved1,
                                                        ULONG reserved2, LPOVERLAPPED ov, PVOID log)
{
    (void)reserved1; (void)reserved2; (void)log;
    if (count && !chunks) return ERROR_INVALID_PARAMETER;
    lock();
    Queue *q;
    Req *r = active_req(queue, id, &q);
    if (!q) { unlock(); return ERROR_INVALID_HANDLE; }
    if (!r) { unlock(); return ERROR_CONNECTION_INVALID; }
    SOCKET s = r->conn->s;
    BOOL head_only = r->head_request;
    unlock();
    ULONG sent = 0;
    BOOL ok = send_chunks(s, count, chunks, &sent, head_only);
    return after_send(queue, id, flags, ok, FALSE, sent, bytes, ov);
}

HTTPAPI_LINKAGE ULONG WINAPI HttpCancelHttpRequest(HANDLE queue, HTTP_REQUEST_ID id, LPOVERLAPPED ov)
{
    lock();
    Queue *q = find_queue(queue);
    Req *r = q ? take_req(&q->active, id) : 0;
    if (q && !r) r = take_req(&q->held, id);
    if (r) { shutdown(r->conn->s, SD_BOTH); finish_req(r, TRUE); }
    HANDLE h = q ? q->h : 0;
    unlock();
    if (!q) return ERROR_INVALID_HANDLE;
    if (!r) return ERROR_CONNECTION_INVALID;
    if (ov) NovaIoComplete(h, ov, ST_SUCCESS, 0);
    return NO_ERROR;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpWaitForDisconnect(HANDLE queue, HTTP_CONNECTION_ID id, LPOVERLAPPED ov)
{
    lock();
    Queue *q = find_queue(queue);
    Conn *c;
    for (c = g_conns; c; c = c->next) if (c->id == id) break;
    if (!q) { unlock(); return ERROR_INVALID_HANDLE; }
    if (!c || c->closed) {
        unlock();
        if (ov) NovaIoComplete(queue, ov, ST_SUCCESS, 0);
        return NO_ERROR;
    }
    HANDLE done = 0;
    OVERLAPPED own;
    if (!ov) {                                  /* synchronous: wait on an event of our own */
        memset(&own, 0, sizeof(own));
        done = CreateEventW(0, TRUE, FALSE, 0);
        own.hEvent = (HANDLE)((ULONG_PTR)done | 1);     /* (low bit: no completion packet) */
    }
    Waiter *w = calloc(1, sizeof(*w));
    if (!w) { unlock(); if (done) CloseHandle(done); return ERROR_NOT_ENOUGH_MEMORY; }
    if (ov) w->port = NovaIoPort(queue, &w->key);       /* (synchronous: no port, the event alone) */
    w->ov = ov ? ov : &own;
    w->next = c->waiters;
    c->waiters = w;
    unlock();
    if (ov) return ERROR_IO_PENDING;
    WaitForSingleObject(done, INFINITE);
    CloseHandle(done);
    return NO_ERROR;
}

/* ------------------------------------------------ configuration (netsh http) */

HTTPAPI_LINKAGE ULONG WINAPI HttpSetServiceConfiguration(HANDLE h, int id, PVOID info, ULONG length, LPOVERLAPPED ov)
{
    (void)h; (void)id; (void)info; (void)length; (void)ov;
    return NO_ERROR;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpUpdateServiceConfiguration(HANDLE h, int id, PVOID info, ULONG length, LPOVERLAPPED ov)
{
    (void)h; (void)id; (void)info; (void)length; (void)ov;
    return NO_ERROR;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpDeleteServiceConfiguration(HANDLE h, int id, PVOID info, ULONG length, LPOVERLAPPED ov)
{
    (void)h; (void)id; (void)info; (void)length; (void)ov;
    return ERROR_FILE_NOT_FOUND;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpQueryServiceConfiguration(HANDLE h, int id, PVOID query, ULONG query_length, PVOID out,
                                                           ULONG out_length, PULONG returned, LPOVERLAPPED ov)
{
    (void)h; (void)id; (void)query; (void)query_length; (void)out; (void)out_length; (void)ov;
    if (returned) *returned = 0;
    return ERROR_NO_MORE_ITEMS;
}

HTTPAPI_LINKAGE ULONG WINAPI HttpFlushResponseCache(HANDLE queue, PCWSTR url, ULONG flags, LPOVERLAPPED ov)
{
    (void)queue; (void)url; (void)flags; (void)ov;
    return NO_ERROR;
}
