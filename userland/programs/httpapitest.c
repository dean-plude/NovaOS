/* httpapitest.exe — the HTTP Server API (httpapi.dll) as .NET's
 * HttpListener drives it, against requests sent with Winsock over
 * 127.0.0.1: a server session, a URL group bound to a request queue and a
 * prefix with its context; a request that needs a bigger buffer
 * (ERROR_MORE_DATA, then the same request by its id); the verb, the raw
 * and cooked URL, known and unknown headers, the addresses and the body
 * copied into the buffer; a response with a known and an unknown header;
 * a second request on the same connection, received through a completion
 * port (ERROR_IO_PENDING, then the packet); a response sent in two parts
 * (HTTP_SEND_RESPONSE_FLAG_MORE_DATA, then HttpSendResponseEntityBody);
 * a large chunked body read with HttpReceiveRequestEntityBody until
 * ERROR_HANDLE_EOF; a path no prefix covers (404); a prefix added twice;
 * and closing the queue under a receive that waits. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <http.h>

static int passed, failed;

static void check(const char *what, int ok)
{
    printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    if (ok) passed++; else failed++;
}

#define PORT 8137

static SOCKET dial(void)
{
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    DWORD ms = 20000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof(ms));
    if (connect(s, (struct sockaddr *)&a, sizeof(a))) { closesocket(s); return INVALID_SOCKET; }
    return s;
}

static int send_text(SOCKET s, const char *p, int n)
{
    while (n > 0) { int k = send(s, p, n, 0); if (k <= 0) return 0; p += k; n -= k; }
    return 1;
}

/* One response: its head, then Content-Length bytes (or until close) */
static int read_response(SOCKET s, char *out, int cap)
{
    int n = 0;
    char *end = 0;
    while (!end && n < cap - 1) {
        int k = recv(s, out + n, cap - 1 - n, 0);
        if (k <= 0) break;
        n += k;
        out[n] = 0;
        end = strstr(out, "\r\n\r\n");
    }
    if (!end) return n;
    const char *cl = strstr(out, "Content-Length: ");
    int want = cl ? atoi(cl + 16) : -1;
    int head = (int)(end - out) + 4;
    while ((want < 0 || n - head < want) && n < cap - 1) {
        int k = recv(s, out + n, cap - 1 - n, 0);
        if (k <= 0) break;
        n += k;
        out[n] = 0;
    }
    return n;
}

static int wide_is(const WCHAR *w, USHORT bytes, const WCHAR *want)
{
    return w && bytes == wcslen(want) * sizeof(WCHAR) && !memcmp(w, want, bytes);
}

static int str_is(const char *p, USHORT len, const char *want)
{
    return p && len == strlen(want) && !memcmp(p, want, len);
}

static HTTP_UNKNOWN_HEADER *unknown(HTTP_REQUEST *r, const char *name)
{
    for (USHORT i = 0; i < r->Headers.UnknownHeaderCount; i++)
        if (str_is(r->Headers.pUnknownHeaders[i].pName, r->Headers.pUnknownHeaders[i].NameLength, name))
            return &r->Headers.pUnknownHeaders[i];
    return 0;
}

static HANDLE g_queue;

static DWORD WINAPI wait_receive(void *arg)
{
    char buf[4096];
    ULONG got = 0;
    *(ULONG *)arg = HttpReceiveHttpRequest(g_queue, 0, 0, (HTTP_REQUEST *)buf, sizeof(buf), &got, 0);
    return 0;
}

static ULONG respond(HANDLE q, HTTP_REQUEST_ID id, USHORT status, const char *body, ULONG flags)
{
    HTTP_RESPONSE res;
    memset(&res, 0, sizeof(res));
    res.StatusCode = status;
    res.pReason = status == 200 ? "OK" : "Teapot";
    res.ReasonLength = (USHORT)strlen(res.pReason);
    char len[16];
    snprintf(len, sizeof(len), "%u", (unsigned)strlen(body));
    if (!(flags & HTTP_SEND_RESPONSE_FLAG_MORE_DATA)) {
        res.Headers.KnownHeaders[HttpHeaderContentLength].pRawValue = len;
        res.Headers.KnownHeaders[HttpHeaderContentLength].RawValueLength = (USHORT)strlen(len);
    }
    res.Headers.KnownHeaders[HttpHeaderContentType].pRawValue = "text/plain";
    res.Headers.KnownHeaders[HttpHeaderContentType].RawValueLength = 10;
    HTTP_UNKNOWN_HEADER extra = { 7, 4, "X-Novas", "here" };
    res.Headers.UnknownHeaderCount = 1;
    res.Headers.pUnknownHeaders = &extra;
    HTTP_DATA_CHUNK chunk;
    memset(&chunk, 0, sizeof(chunk));
    chunk.DataChunkType = HttpDataChunkFromMemory;
    chunk.FromMemory.pBuffer = (void *)body;
    chunk.FromMemory.BufferLength = (ULONG)strlen(body);
    if (*body) { res.EntityChunkCount = 1; res.pEntityChunks = &chunk; }
    ULONG sent = 0;
    return HttpSendHttpResponse(q, id, flags, &res, 0, &sent, 0, 0, 0, 0);
}

int main(void)
{
    WSADATA w;
    WSAStartup(MAKEWORD(2, 2), &w);
    HTTPAPI_VERSION v2 = HTTPAPI_VERSION_2;
    check("HttpInitialize (version 2.0, server)", HttpInitialize(v2, HTTP_INITIALIZE_SERVER, 0) == NO_ERROR);
    HTTP_SERVER_SESSION_ID session = 0;
    HTTP_URL_GROUP_ID group = 0;
    check("HttpCreateServerSession", HttpCreateServerSession(v2, &session, 0) == NO_ERROR && session);
    check("HttpCreateUrlGroup", HttpCreateUrlGroup(session, &group, 0) == NO_ERROR && group);
    HANDLE q = 0;
    check("HttpCreateRequestQueue gives a handle", HttpCreateRequestQueue(v2, 0, 0, 0, &q) == NO_ERROR && q);
    g_queue = q;
    check("SetFileCompletionNotificationModes on the queue (as HttpListener does)",
          SetFileCompletionNotificationModes(q, 1 /* FILE_SKIP_COMPLETION_PORT_ON_SUCCESS */ | 2) != 0);
    HTTP_BINDING_INFO bind;
    memset(&bind, 0, sizeof(bind));
    bind.Flags.Present = 1;
    bind.RequestQueueHandle = q;
    check("HttpSetUrlGroupProperty binds the queue", HttpSetUrlGroupProperty(group, HttpServerBindingProperty, &bind, sizeof(bind)) == NO_ERROR);
    WCHAR url[64];
    swprintf(url, 64, L"http://localhost:%d/nova/", PORT);
    ULONG added = HttpAddUrlToUrlGroup(group, url, 7, 0);
    check("HttpAddUrlToUrlGroup http://localhost:8137/nova/ (just after another run's connections closed)", added == NO_ERROR);
    if (added != NO_ERROR) {                    /* (nothing listens: the receives below would wait for ever) */
        printf("HttpAddUrlToUrlGroup: error %lu\n", added);
        printf("httpapitest: %d passed, %d failed\n", passed, failed);
        return 1;
    }
    HTTP_URL_GROUP_ID other = 0;
    HttpCreateUrlGroup(session, &other, 0);
    check("the same prefix in a second group: ERROR_ALREADY_EXISTS", HttpAddUrlToUrlGroup(other, url, 1, 0) == ERROR_ALREADY_EXISTS);

    /* 1: a POST, received into a buffer too small for it */
    SOCKET c = dial();
    check("a client connects to 127.0.0.1:8137", c != INVALID_SOCKET);
    char req[512];
    int n = snprintf(req, sizeof(req), "POST /nova/a%%20b?x=1 HTTP/1.1\r\nHost: localhost:%d\r\nContent-Length: 5\r\n"
                     "X-Test: yes\r\nAccept: */*\r\n\r\nhello", PORT);
    send_text(c, req, n);
    ULONG small = sizeof(HTTP_REQUEST_V2) + 16, got = 0;
    HTTP_REQUEST *r = calloc(1, small);
    ULONG e = HttpReceiveHttpRequest(q, 0, HTTP_RECEIVE_REQUEST_FLAG_COPY_BODY, r, small, &got, 0);
    check("a buffer too small: ERROR_MORE_DATA with the size needed and the request's id",
          e == ERROR_MORE_DATA && got > small && r->RequestId != 0);
    HTTP_REQUEST_ID id = r->RequestId;
    ULONG size = got + 64;
    r = realloc(r, size);
    e = HttpReceiveHttpRequest(q, id, HTTP_RECEIVE_REQUEST_FLAG_COPY_BODY, r, size, &got, 0);
    check("the same request again by its id", e == NO_ERROR && r->RequestId == id);
    check("the verb is POST, HTTP/1.1", r->Verb == HttpVerbPOST && r->Version.MajorVersion == 1 && r->Version.MinorVersion == 1);
    check("the URL context is the prefix's (7)", r->UrlContext == 7);
    check("the raw URL", str_is(r->pRawUrl, r->RawUrlLength, "/nova/a%20b?x=1"));
    check("the cooked URL: full, host, decoded path, query",
          wide_is(r->CookedUrl.pFullUrl, r->CookedUrl.FullUrlLength, L"http://localhost:8137/nova/a b?x=1") &&
          wide_is(r->CookedUrl.pHost, r->CookedUrl.HostLength, L"localhost:8137") &&
          wide_is(r->CookedUrl.pAbsPath, r->CookedUrl.AbsPathLength, L"/nova/a b") &&
          wide_is(r->CookedUrl.pQueryString, r->CookedUrl.QueryStringLength, L"?x=1"));
    check("known headers: Host, Content-Length, Accept",
          str_is(r->Headers.KnownHeaders[HttpHeaderHost].pRawValue, r->Headers.KnownHeaders[HttpHeaderHost].RawValueLength, "localhost:8137") &&
          str_is(r->Headers.KnownHeaders[HttpHeaderContentLength].pRawValue, r->Headers.KnownHeaders[HttpHeaderContentLength].RawValueLength, "5") &&
          str_is(r->Headers.KnownHeaders[HttpHeaderAccept].pRawValue, r->Headers.KnownHeaders[HttpHeaderAccept].RawValueLength, "*/*"));
    HTTP_UNKNOWN_HEADER *xt = unknown(r, "X-Test");
    check("an unknown header: X-Test: yes", xt && str_is(xt->pRawValue, xt->RawValueLength, "yes"));
    struct sockaddr_in *ra = (struct sockaddr_in *)r->Address.pRemoteAddress, *la = (struct sockaddr_in *)r->Address.pLocalAddress;
    check("the addresses: from 127.0.0.1, to 127.0.0.1:8137",
          ra && la && ra->sin_family == AF_INET && ra->sin_addr.s_addr == htonl(INADDR_LOOPBACK) && ntohs(la->sin_port) == PORT);
    check("the body copied into the buffer, nothing more to come",
          r->EntityChunkCount == 1 && r->pEntityChunks->FromMemory.BufferLength == 5 &&
          !memcmp(r->pEntityChunks->FromMemory.pBuffer, "hello", 5) && !(r->Flags & HTTP_REQUEST_FLAG_MORE_ENTITY_BODY_EXISTS));
    char buf2[16];
    ULONG k = 0;
    check("HttpReceiveRequestEntityBody after the whole body: ERROR_HANDLE_EOF",
          HttpReceiveRequestEntityBody(q, id, 0, buf2, sizeof(buf2), &k, 0) == ERROR_HANDLE_EOF);
    check("HttpSendHttpResponse", respond(q, id, 200, "ok", 0) == NO_ERROR);
    char resp[20000];
    read_response(c, resp, sizeof(resp));
    check("the client reads HTTP/1.1 200 OK", !strncmp(resp, "HTTP/1.1 200 OK\r\n", 17));
    check("with the headers sent and the body",
          strstr(resp, "Content-Type: text/plain\r\n") && strstr(resp, "X-Novas: here\r\n") && strstr(resp, "\r\n\r\nok"));

    /* 2: on the same connection, received through a completion port */
    HANDLE port = CreateIoCompletionPort(q, 0, 42, 0);
    check("the queue binds to a completion port", port != 0);
    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    ULONG big = 8192;
    HTTP_REQUEST *r2 = calloc(1, big);
    e = HttpReceiveHttpRequest(q, 0, HTTP_RECEIVE_REQUEST_FLAG_COPY_BODY, r2, big, 0, &ov);
    check("an overlapped receive with nothing waiting: ERROR_IO_PENDING", e == ERROR_IO_PENDING);
    n = snprintf(req, sizeof(req), "GET /nova/two HTTP/1.1\r\nHost: localhost:%d\r\n\r\n", PORT);
    send_text(c, req, n);
    DWORD bytes = 0;
    ULONG_PTR key = 0;
    OVERLAPPED *done = 0;
    BOOL ok = GetQueuedCompletionStatus(port, &bytes, &key, &done, 20000);
    check("the request arrives as a completion packet", ok && done == &ov && key == 42 && bytes > sizeof(HTTP_REQUEST_V1));
    check("it is the GET on the same connection",
          r2->Verb == HttpVerbGET && str_is(r2->pRawUrl, r2->RawUrlLength, "/nova/two") && r2->ConnectionId == r->ConnectionId);
    check("a first part, more to come", respond(q, r2->RequestId, 200, "", HTTP_SEND_RESPONSE_FLAG_MORE_DATA) == NO_ERROR);
    HTTP_DATA_CHUNK part;
    memset(&part, 0, sizeof(part));
    part.DataChunkType = HttpDataChunkFromMemory;
    part.FromMemory.pBuffer = "second";
    part.FromMemory.BufferLength = 6;
    ULONG sent = 0;
    check("the rest with HttpSendResponseEntityBody, closing the connection",
          HttpSendResponseEntityBody(q, r2->RequestId, HTTP_SEND_RESPONSE_FLAG_DISCONNECT, 1, &part, &sent, 0, 0, 0, 0) == NO_ERROR);
    n = read_response(c, resp, sizeof(resp));
    check("the client reads the head, then the second part, then the end",
          !strncmp(resp, "HTTP/1.1 200 OK\r\n", 17) && n > 6 && !memcmp(resp + n - 6, "second", 6));
    closesocket(c);

    /* 3: a large chunked body, read in pieces */
    c = dial();
    int body = 100000;
    n = snprintf(req, sizeof(req), "PUT /nova/big HTTP/1.1\r\nHost: localhost:%d\r\nTransfer-Encoding: chunked\r\n\r\n", PORT);
    send_text(c, req, n);
    char *data = malloc((size_t)body);
    for (int i = 0; i < body; i++) data[i] = (char)('a' + i % 26);
    for (int at = 0; at < body; at += 30000) {
        int part_len = body - at < 30000 ? body - at : 30000;
        char line[32];
        int ln = snprintf(line, sizeof(line), "%x\r\n", part_len);
        send_text(c, line, ln);
        send_text(c, data + at, part_len);
        send_text(c, "\r\n", 2);
    }
    send_text(c, "0\r\n\r\n", 5);
    memset(r2, 0, big);
    e = HttpReceiveHttpRequest(q, 0, 0, r2, big, &got, 0);
    check("a chunked PUT without the body copied: more body exists",
          e == NO_ERROR && r2->Verb == HttpVerbPUT && !r2->EntityChunkCount && (r2->Flags & HTTP_REQUEST_FLAG_MORE_ENTITY_BODY_EXISTS));
    char *back = malloc((size_t)body + 1);
    int total = 0;
    for (;;) {
        ULONG piece = 0;
        e = HttpReceiveRequestEntityBody(q, r2->RequestId, 0, back + total, (ULONG)(body + 1 - total) < 7000 ? (ULONG)(body + 1 - total) : 7000, &piece, 0);
        if (e != NO_ERROR) break;
        total += (int)piece;
    }
    check("HttpReceiveRequestEntityBody reads all 100000 bytes, then ERROR_HANDLE_EOF",
          e == ERROR_HANDLE_EOF && total == body && !memcmp(back, data, (size_t)body));
    check("a status of its own (418)", respond(q, r2->RequestId, 418, "t", 0) == NO_ERROR);
    read_response(c, resp, sizeof(resp));
    check("the client reads 418 Teapot", !strncmp(resp, "HTTP/1.1 418 Teapot\r\n", 21));

    /* 4: a path no prefix covers */
    n = snprintf(req, sizeof(req), "GET /elsewhere HTTP/1.1\r\nHost: localhost:%d\r\n\r\n", PORT);
    send_text(c, req, n);
    read_response(c, resp, sizeof(resp));
    check("a path outside the prefix: 404 from httpapi itself", !strncmp(resp, "HTTP/1.1 404 ", 13));
    closesocket(c);

    /* 5: closing the queue under a receive that waits */
    ULONG result = 12345;
    HANDLE t = CreateThread(0, 0, wait_receive, &result, 0, 0);
    Sleep(500);
    check("the receive waits", result == 12345);
    HttpRemoveUrlFromUrlGroup(group, url, 0);
    check("HttpCloseRequestQueue", HttpCloseRequestQueue(q) == NO_ERROR);
    check("the waiting receive ends with ERROR_OPERATION_ABORTED",
          WaitForSingleObject(t, 10000) == WAIT_OBJECT_0 && result == ERROR_OPERATION_ABORTED);
    check("HttpCloseUrlGroup and HttpCloseServerSession",
          HttpCloseUrlGroup(group) == NO_ERROR && HttpCloseServerSession(session) == NO_ERROR);
    c = dial();
    check("the port is free again (nothing listens)", c == INVALID_SOCKET);
    HttpTerminate(HTTP_INITIALIZE_SERVER, 0);
    printf("httpapitest: %d passed, %d failed\n", passed, failed);
    return failed != 0;
}
