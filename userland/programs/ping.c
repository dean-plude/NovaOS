/*
 * ping.exe: asks a computer to answer, and says how long it took
 * (iphlpapi's IcmpSendEcho)
 *
 *   ping [-t] [-n count] [-l size] [-w timeout] [-i TTL] [-4 | -6] host
 *
 * The lines and the exit code are Windows' (0 when anything answered),
 * since scripts read them.  -t goes on until Ctrl+C.
 */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <icmpapi.h>
#include <novanet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int usage(void)
{
    puts("\nUsage: ping [-t] [-n count] [-l size] [-w timeout] [-i TTL] [-4] [-6] target_name\n\n"
         "Options:\n"
         "    -t             Ping the specified host until stopped (Ctrl+C).\n"
         "    -n count       Number of echo requests to send.\n"
         "    -l size        Send buffer size.\n"
         "    -i TTL         Time To Live.\n"
         "    -w timeout     Timeout in milliseconds to wait for each reply.\n"
         "    -4             Force using IPv4.\n"
         "    -6             Force using IPv6.");
    return 1;
}

static const char *status_text(ULONG s)
{
    switch (s) {
    case IP_DEST_NET_UNREACHABLE:  return "Destination net unreachable.";
    case IP_DEST_HOST_UNREACHABLE: return "Destination host unreachable.";
    case IP_DEST_PROT_UNREACHABLE: return "Destination protocol unreachable.";
    case IP_DEST_PORT_UNREACHABLE: return "Destination port unreachable.";
    case IP_TTL_EXPIRED_TRANSIT:   return "TTL expired in transit.";
    case IP_REQ_TIMED_OUT:         return "Request timed out.";
    default:                       return "General failure.";
    }
}

/* The number after option argv[*i], from @lo to @hi */
static int number(int argc, char **argv, int *i, long lo, long hi, long *out)
{
    const char *opt = argv[*i];
    if (*i + 1 >= argc) { printf("Value must be supplied for option %s.\n", opt); return 0; }
    char *end;
    long v = strtol(argv[++*i], &end, 10);
    if (*end || end == argv[*i] || v < lo || v > hi) {
        printf("Bad value for option %s, valid range is from %ld to %ld.\n", opt, lo, hi);
        return 0;
    }
    *out = v;
    return 1;
}

int main(int argc, char **argv)
{
    long count = 4, size = 32, timeout = 4000, ttl = 0;
    int family = AF_UNSPEC, forever = 0;
    const char *host = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' && a[0] != '/') {
            if (host) { printf("Bad parameter %s.\n", a); return 1; }
            host = a;
        }
        else if (!strcmp(a + 1, "t")) forever = 1;
        else if (!strcmp(a + 1, "4")) family = AF_INET;
        else if (!strcmp(a + 1, "6")) family = AF_INET6;
        else if (!strcmp(a + 1, "n")) { if (!number(argc, argv, &i, 1, 0x7FFFFFFF, &count)) return 1; }
        else if (!strcmp(a + 1, "l")) { if (!number(argc, argv, &i, 0, NOVA_ECHO_MAX, &size)) return 1; }
        else if (!strcmp(a + 1, "i")) { if (!number(argc, argv, &i, 1, 255, &ttl)) return 1; }
        else if (!strcmp(a + 1, "w")) { if (!number(argc, argv, &i, 0, 0x7FFFFFFF, &timeout)) return 1; }
        else {
            if (strcmp(a + 1, "?")) printf("Bad option %s.\n", a);
            return usage();
        }
    }
    if (!host) return usage();

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    struct addrinfo hints = { 0 }, *ai;
    hints.ai_family = family;
    if (getaddrinfo(host, NULL, &hints, &ai) || !ai) {
        printf("Ping request could not find host %s. Please check the name and try again.\n", host);
        return 1;
    }
    int v6 = ai->ai_family == AF_INET6;
    struct sockaddr_in6 to6 = { 0 };
    ULONG to4 = 0;
    char text[64];
    if (v6) memcpy(&to6, ai->ai_addr, sizeof(to6));
    else memcpy(&to4, &((struct sockaddr_in *)ai->ai_addr)->sin_addr, 4);
    getnameinfo(ai->ai_addr, (socklen_t)ai->ai_addrlen, text, sizeof(text), NULL, 0, NI_NUMERICHOST);
    freeaddrinfo(ai);

    HANDLE h = v6 ? Icmp6CreateFile() : IcmpCreateFile();
    static char data[NOVA_ECHO_MAX];
    static union { ICMP_ECHO_REPLY v4; ICMPV6_ECHO_REPLY v6; char room[NOVA_ECHO_MAX + 128]; } reply;
    for (int i = 0; i < size; i++) data[i] = (char)('a' + i % 23);
    IP_OPTION_INFORMATION opt = { 0 };
    opt.Ttl = (UCHAR)(ttl ? ttl : 128);

    if (strcmp(host, text)) printf("\nPinging %s [%s] with %ld bytes of data:\n", host, text, size);
    else printf("\nPinging %s with %ld bytes of data:\n", text, size);
    fflush(stdout);
    long sent = 0, got = 0, timed = 0;
    unsigned long lo = ~0ul, hi = 0;
    unsigned long long sum = 0;
    while (forever || sent < count) {
        if (sent) Sleep(1000);
        DWORD n = v6 ? Icmp6SendEcho2(h, NULL, NULL, NULL, NULL, &to6, data, (WORD)size, &opt, &reply, sizeof(reply), (DWORD)timeout)
                     : IcmpSendEcho(h, to4, data, (WORD)size, &opt, &reply, sizeof(reply), (DWORD)timeout);
        ULONG status = n ? v6 ? reply.v6.Status : reply.v4.Status : GetLastError();
        sent++;
        if (n && status) {                              /* someone on the way said why not */
            char from[64] = "";
            if (v6) inet_ntop(AF_INET6, reply.v6.Address.sin6_addr, from, sizeof(from));
            else inet_ntop(AF_INET, &reply.v4.Address, from, sizeof(from));
            printf("Reply from %s: %s\n", from, status_text(status));
            got++;                                      /* (an answer, as Windows counts it) */
        } else if (!n) puts(status_text(status));
        else {
            unsigned long ms = v6 ? reply.v6.RoundTripTime : reply.v4.RoundTripTime;
            char took[24];
            snprintf(took, sizeof(took), ms ? "time=%lums" : "time<1ms", ms);
            if (v6) printf("Reply from %s: %s\n", text, took);          /* (no size and TTL for IPv6) */
            else printf("Reply from %s: bytes=%u %s TTL=%u\n", text, reply.v4.DataSize, took, reply.v4.Options.Ttl);
            got++;
            sum += ms;
            timed++;
            if (ms < lo) lo = ms;
            if (ms > hi) hi = ms;
        }
        fflush(stdout);
    }
    printf("\nPing statistics for %s:\n    Packets: Sent = %ld, Received = %ld, Lost = %ld (%ld%% loss),\n",
           text, sent, got, sent - got, (sent - got) * 100 / sent);
    if (timed)
        printf("Approximate round trip times in milli-seconds:\n    Minimum = %lums, Maximum = %lums, Average = %lums\n",
               lo, hi, (unsigned long)(sum / timed));
    IcmpCloseHandle(h);
    WSACleanup();
    return got ? 0 : 1;
}
