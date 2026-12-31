/* icmptest.exe: iphlpapi's ICMP echo requests, as .NET's Ping and network
 * tools send them: IcmpSendEcho to the gateway of QEMU's user network and
 * to this computer, with its data back unchanged; the asynchronous forms
 * (an event, an APC); a request nobody answers (IP_REQ_TIMED_OUT, on
 * time); two programs' requests at once kept apart; and the calls Windows
 * refuses. */
#include <winsock2.h>
#include <windows.h>
#include <icmpapi.h>
#include <stdio.h>
#include <string.h>

WINBASEAPI DWORD WINAPI SleepEx(DWORD ms, BOOL alertable);

static int passed, failed;
#define CHECK(c, ...) do { if (c) passed++; else { failed++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static IPAddr ip(int a, int b, int c, int d) { return (IPAddr)a | (IPAddr)b << 8 | (IPAddr)c << 16 | (IPAddr)d << 24; }

static volatile LONG g_apcs;
static PVOID g_apc_ctx;
static VOID WINAPI on_apc(PVOID ctx, struct _IO_STATUS_BLOCK *iosb, ULONG reserved)
{
    (void)iosb; (void)reserved;
    g_apc_ctx = ctx;
    InterlockedIncrement(&g_apcs);
}

/* Eight requests with data of this thread's own: each gets its own back */
static DWORD WINAPI many(LPVOID p)
{
    int me = (int)(INT_PTR)p, good = 0;
    HANDLE h = IcmpCreateFile();
    for (int i = 0; i < 8; i++) {
        char out[64], in[sizeof(ICMP_ECHO_REPLY) + 64 + 8];
        memset(out, 'A' + me * 8 + i, sizeof(out));
        ICMP_ECHO_REPLY *r = (ICMP_ECHO_REPLY *)in;
        if (IcmpSendEcho(h, ip(10, 0, 2, 2), out, sizeof(out), NULL, in, sizeof(in), 3000) == 1 && !r->Status &&
            r->DataSize == sizeof(out) && !memcmp(r->Data, out, sizeof(out))) good++;
    }
    IcmpCloseHandle(h);
    return (DWORD)good;
}

int main(void)
{
    static char data[1400], room[2048];
    ICMP_ECHO_REPLY *r = (ICMP_ECHO_REPLY *)room;
    for (int i = 0; i < (int)sizeof(data); i++) data[i] = (char)(i * 7 + 3);
    CHECK(sizeof(ICMP_ECHO_REPLY) == (sizeof(void *) == 8 ? 40 : 28), "ICMP_ECHO_REPLY is %d bytes", (int)sizeof(ICMP_ECHO_REPLY));
    CHECK(sizeof(ICMPV6_ECHO_REPLY) == 36, "ICMPV6_ECHO_REPLY is %d bytes", (int)sizeof(ICMPV6_ECHO_REPLY));

    HANDLE h = IcmpCreateFile();
    CHECK(h && h != INVALID_HANDLE_VALUE, "IcmpCreateFile: %lu", GetLastError());

    /* the gateway, and this computer */
    IPAddr who[2] = { ip(10, 0, 2, 2), ip(127, 0, 0, 1) };
    for (int k = 0; k < 2; k++) {
        memset(room, 0xCC, sizeof(room));
        DWORD n = IcmpSendEcho(h, who[k], data, 32, NULL, room, sizeof(room), 3000);
        CHECK(n == 1 && r->Status == IP_SUCCESS, "echo %d: %lu replies, status %lu, error %lu", k, n, r->Status, GetLastError());
        CHECK(r->Address == who[k], "echo %d: answered by %08lx", k, r->Address);
        CHECK(r->DataSize == 32 && !memcmp(r->Data, data, 32), "echo %d: %u bytes back", k, r->DataSize);
        CHECK(r->Options.Ttl > 0 && r->RoundTripTime < 3000, "echo %d: TTL %u, %lu ms", k, r->Options.Ttl, r->RoundTripTime);
    }
    DWORD n = IcmpSendEcho(h, who[0], data, sizeof(data), NULL, room, sizeof(room), 3000);
    CHECK(n == 1 && r->DataSize == sizeof(data) && !memcmp(r->Data, data, sizeof(data)), "1400 bytes: %lu, %u back", n, r->DataSize);
    n = IcmpSendEcho(h, who[0], NULL, 0, NULL, room, sizeof(room), 3000);
    CHECK(n == 1 && !r->Status && r->DataSize == 0, "no data: %lu, status %lu", n, r->Status);

    /* nobody there */
    DWORD t0 = GetTickCount();
    n = IcmpSendEcho(h, ip(10, 0, 2, 77), data, 32, NULL, room, sizeof(room), 500);
    DWORD e = GetLastError(), took = GetTickCount() - t0;
    CHECK(n == 0 && e == IP_REQ_TIMED_OUT, "nobody: %lu replies, error %lu", n, e);
    CHECK(took >= 480 && took < 3000, "nobody: %lu ms for a timeout of 500", took);

    /* an event, as .NET waits; and an APC */
    HANDLE ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    memset(room, 0, sizeof(room));
    n = IcmpSendEcho2(h, ev, NULL, NULL, who[0], data, 32, NULL, room, sizeof(room), 3000);
    CHECK(n == 0 && GetLastError() == ERROR_IO_PENDING, "event: %lu, error %lu", n, GetLastError());
    CHECK(WaitForSingleObject(ev, 10000) == WAIT_OBJECT_0, "event: never set");
    CHECK(IcmpParseReplies(room, sizeof(room)) == 1 && !r->Status && r->DataSize == 32, "event: status %lu", r->Status);
    n = IcmpSendEcho2(h, ev, NULL, NULL, ip(10, 0, 2, 77), data, 32, NULL, room, sizeof(room), 300);
    CHECK(WaitForSingleObject(ev, 10000) == WAIT_OBJECT_0 && r->Status == IP_REQ_TIMED_OUT, "event, nobody: status %lu", r->Status);
    CHECK(IcmpParseReplies(room, sizeof(room)) == 0 && GetLastError() == IP_REQ_TIMED_OUT, "event, nobody: replies");
    int mark;
    n = IcmpSendEcho2(h, NULL, on_apc, &mark, who[0], data, 32, NULL, room, sizeof(room), 3000);
    CHECK(n == 0 && GetLastError() == ERROR_IO_PENDING, "APC: %lu, error %lu", n, GetLastError());
    for (int i = 0; i < 100 && !g_apcs; i++) SleepEx(100, TRUE);
    CHECK(g_apcs == 1 && g_apc_ctx == &mark && !r->Status, "APC: ran %ld times, status %lu", g_apcs, r->Status);

    /* several at once */
    HANDLE t[3];
    for (int i = 0; i < 3; i++) t[i] = CreateThread(NULL, 0, many, (LPVOID)(INT_PTR)i, 0, NULL);
    WaitForMultipleObjects(3, t, TRUE, 60000);
    for (int i = 0; i < 3; i++) {
        DWORD good = 0;
        GetExitCodeThread(t[i], &good);
        CHECK(good == 8, "thread %d: %lu of 8 answers were its own", i, good);
    }

    /* what Windows refuses */
    n = IcmpSendEcho(INVALID_HANDLE_VALUE, who[0], data, 32, NULL, room, sizeof(room), 1000);
    CHECK(n == 0 && GetLastError() == ERROR_INVALID_HANDLE, "no handle: error %lu", GetLastError());
    n = IcmpSendEcho(h, who[0], data, 32, NULL, room, sizeof(ICMP_ECHO_REPLY), 1000);
    CHECK(n == 0 && GetLastError() == ERROR_INSUFFICIENT_BUFFER, "small buffer: error %lu", GetLastError());
    CHECK(IcmpCloseHandle(h), "IcmpCloseHandle: %lu", GetLastError());
    printf("icmptest: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
