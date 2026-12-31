/*
 * icmp.c: ICMP echo requests (IcmpSendEcho and its kin), what ping.exe,
 * .NET's Ping and network tools are built on.
 *
 * The kernel's network stack sends one request and waits for the answer
 * (NtNovaSockCtl op 24, novanet.h); this file has the handles, the reply
 * buffers and the asynchronous forms (an event, or an APC on the calling
 * thread), which wait on a thread of their own.
 */
#include <winsock2.h>
#include <windows.h>
#include <winternl.h>
#define ICMPAPI __declspec(dllexport)
#include <icmpapi.h>
#include <novanet.h>

WINBASEAPI DWORD WINAPI QueueUserAPC(PAPCFUNC fn, HANDLE thread, ULONG_PTR arg);
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);

/* One request, from the call until its answer is in the caller's buffer */
typedef struct {
    NovaEcho echo;
    void    *reply;
    DWORD    reply_size;
    HANDLE   event, thread;                 /* how to tell the caller (both NULL: it waits) */
    PIO_APC_ROUTINE_ICMP apc;
    PVOID    ctx;
} Request;

/* The handle: an event of its own, so that CloseHandle works on it too */
ICMPAPI HANDLE WINAPI IcmpCreateFile(void)
{
    HANDLE h = CreateEventW(NULL, TRUE, FALSE, NULL);
    return h ? h : INVALID_HANDLE_VALUE;
}
ICMPAPI HANDLE WINAPI Icmp6CreateFile(void) { return IcmpCreateFile(); }
ICMPAPI BOOL WINAPI IcmpCloseHandle(HANDLE h) { return CloseHandle(h); }

/* Ask, wait, and write the reply structure with the data after it.
 * Returns the number of replies: 0 with the last error set for none (the
 * structure still has the status, for callers told by an event). */
static DWORD run(Request *r)
{
    NovaEcho *e = &r->echo;
    BOOL v6 = e->v6;
    DWORD head = v6 ? sizeof(ICMPV6_ECHO_REPLY) : sizeof(ICMP_ECHO_REPLY);
    LONG_PTR k = NtNovaSockCtl(0, NOVANET_ECHO, 0, e);
    if (k) { e->status = IP_GENERAL_FAILURE; e->len = 0; }
    if (!e->status && e->len > r->reply_size - head) { e->status = IP_BUF_TOO_SMALL; e->len = 0; }
    DWORD ms = e->status == IP_REQ_TIMED_OUT || k ? 0 : e->rtt_us / 1000;
    if (v6) {
        ICMPV6_ECHO_REPLY *o = r->reply;
        memset(o, 0, sizeof(*o));
        memcpy(o->Address.sin6_addr, e->addr, 16);
        o->Status = e->status;
        o->RoundTripTime = ms;
    } else {
        ICMP_ECHO_REPLY *o = r->reply;
        memset(o, 0, sizeof(*o));
        if (e->status != IP_REQ_TIMED_OUT && !k) memcpy(&o->Address, e->addr, 4);
        o->Status = e->status;
        o->RoundTripTime = ms;
        o->DataSize = (USHORT)e->len;
        o->Data = (BYTE *)r->reply + head;
        o->Options.Ttl = e->status && e->status != IP_TTL_EXPIRED_TRANSIT ? 0 : (UCHAR)e->ttl;
    }
    memcpy((BYTE *)r->reply + head, e->data, e->len);
    if (k || e->status == IP_REQ_TIMED_OUT || e->status == IP_BUF_TOO_SMALL) { SetLastError(e->status); return 0; }
    return 1;
}

typedef struct { PIO_APC_ROUTINE_ICMP fn; PVOID ctx; struct { ULONG_PTR status, info; } iosb; } Apc;

static VOID WINAPI call_apc(ULONG_PTR p)
{
    Apc a = *(Apc *)p;
    HeapFree(GetProcessHeap(), 0, (void *)p);
    a.fn(a.ctx, (struct _IO_STATUS_BLOCK *)&a.iosb, 0);
}

static DWORD WINAPI worker(LPVOID p)
{
    Request *r = p;
    run(r);
    if (r->event) SetEvent(r->event);
    else {
        Apc *a = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*a));
        if (a) {
            a->fn = r->apc;
            a->ctx = r->ctx;
            if (!QueueUserAPC(call_apc, r->thread, (ULONG_PTR)a)) HeapFree(GetProcessHeap(), 0, a);
        }
        CloseHandle(r->thread);
    }
    HeapFree(GetProcessHeap(), 0, r);
    return 0;
}

static DWORD send_echo(HANDLE h, HANDLE event, PIO_APC_ROUTINE_ICMP apc, PVOID ctx, BOOL v6, const void *to,
                       LPVOID data, WORD size, PIP_OPTION_INFORMATION opt, LPVOID reply, DWORD reply_size, DWORD timeout)
{
    if (!h || h == INVALID_HANDLE_VALUE) { SetLastError(ERROR_INVALID_HANDLE); return 0; }
    if (!reply || (size && !data)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if (reply_size < (v6 ? sizeof(ICMPV6_ECHO_REPLY) : sizeof(ICMP_ECHO_REPLY)) + size) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    if (size > NOVA_ECHO_MAX) { SetLastError(IP_PACKET_TOO_BIG); return 0; }
    Request *r = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*r));
    if (!r) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return 0; }
    r->echo.v6 = v6;
    memcpy(r->echo.addr, to, v6 ? 16 : 4);
    r->echo.timeout_ms = timeout;
    r->echo.ttl = opt ? opt->Ttl : 0;
    r->echo.len = size;
    memcpy(r->echo.data, data, size);
    r->reply = reply;
    r->reply_size = reply_size;
    if (!event && !apc) {
        DWORD n = run(r);
        DWORD e = GetLastError();
        HeapFree(GetProcessHeap(), 0, r);
        SetLastError(e);
        return n;
    }
    r->event = event;
    r->apc = apc;
    r->ctx = ctx;
    if (event) ResetEvent(event);
    else if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &r->thread, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        HeapFree(GetProcessHeap(), 0, r);
        return 0;
    }
    HANDLE t = CreateThread(NULL, 0, worker, r, 0, NULL);
    if (!t) {
        if (r->thread) CloseHandle(r->thread);
        HeapFree(GetProcessHeap(), 0, r);
        return 0;
    }
    CloseHandle(t);
    SetLastError(ERROR_IO_PENDING);
    return 0;
}

ICMPAPI DWORD WINAPI IcmpSendEcho(HANDLE h, IPAddr to, LPVOID data, WORD size, PIP_OPTION_INFORMATION opt,
                                   LPVOID reply, DWORD reply_size, DWORD timeout)
{
    return send_echo(h, NULL, NULL, NULL, FALSE, &to, data, size, opt, reply, reply_size, timeout);
}

ICMPAPI DWORD WINAPI IcmpSendEcho2(HANDLE h, HANDLE event, PIO_APC_ROUTINE_ICMP apc, PVOID ctx, IPAddr to, LPVOID data,
                                    WORD size, PIP_OPTION_INFORMATION opt, LPVOID reply, DWORD reply_size, DWORD timeout)
{
    return send_echo(h, event, apc, ctx, FALSE, &to, data, size, opt, reply, reply_size, timeout);
}

/* (one adapter: the source address picks nothing) */
ICMPAPI DWORD WINAPI IcmpSendEcho2Ex(HANDLE h, HANDLE event, PIO_APC_ROUTINE_ICMP apc, PVOID ctx, IPAddr from, IPAddr to,
                                      LPVOID data, WORD size, PIP_OPTION_INFORMATION opt, LPVOID reply, DWORD reply_size,
                                      DWORD timeout)
{
    (void)from;
    return send_echo(h, event, apc, ctx, FALSE, &to, data, size, opt, reply, reply_size, timeout);
}

ICMPAPI DWORD WINAPI Icmp6SendEcho2(HANDLE h, HANDLE event, PIO_APC_ROUTINE_ICMP apc, PVOID ctx, struct sockaddr_in6 *from,
                                     struct sockaddr_in6 *to, LPVOID data, WORD size, PIP_OPTION_INFORMATION opt,
                                     LPVOID reply, DWORD reply_size, DWORD timeout)
{
    (void)from;
    if (!to) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    return send_echo(h, event, apc, ctx, TRUE, &to->sin6_addr, data, size, opt, reply, reply_size, timeout);
}

/* How many replies the buffer of a request that ended holds */
static DWORD parsed(ULONG status)
{
    if (!status || (status >= IP_DEST_NET_UNREACHABLE && status <= IP_DEST_PORT_UNREACHABLE) || status == IP_TTL_EXPIRED_TRANSIT) return 1;
    SetLastError(status);
    return 0;
}
ICMPAPI DWORD WINAPI IcmpParseReplies(LPVOID reply, DWORD size)
{
    if (!reply || size < sizeof(ICMP_ECHO_REPLY)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    return parsed(((ICMP_ECHO_REPLY *)reply)->Status);
}
ICMPAPI DWORD WINAPI Icmp6ParseReplies(LPVOID reply, DWORD size)
{
    if (!reply || size < sizeof(ICMPV6_ECHO_REPLY)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    return parsed(((ICMPV6_ECHO_REPLY *)reply)->Status);
}
