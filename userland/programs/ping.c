/* Native ping uses the ICMP APIs in IP Helper for both address families. */
#include <icmpapi.h>
#include <ws2tcpip.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int usage(void)
{
    puts("Usage: ping [-4 | -6] [-n count] <host>");
    return 2;
}

static DWORD echo4(HANDLE icmp, const SOCKADDR_IN *address, BYTE *payload, WORD size, ULONG *rtt, ULONG *ttl)
{
    struct {
        ICMP_ECHO_REPLY entry;
        BYTE extra[32 + 8];
    } reply;
    if (!IcmpSendEcho(icmp, address->sin_addr.s_addr, payload, size, NULL, &reply, sizeof(reply), 2000))
        return GetLastError();
    *rtt = reply.entry.RoundTripTime;
    *ttl = reply.entry.Options.Ttl;
    return reply.entry.Status;
}

static DWORD echo6(HANDLE icmp, SOCKADDR_IN6 *address, BYTE *payload, WORD size, ULONG *rtt)
{
    struct {
        ICMPV6_ECHO_REPLY entry;
        BYTE extra[32 + 8 + 2 * sizeof(ULONG_PTR)];
    } reply;
    SOCKADDR_IN6 source = { .sin6_family = AF_INET6 };
    if (!Icmp6SendEcho2(icmp, NULL, NULL, NULL, &source, address, payload, size,
                       NULL, &reply, sizeof(reply), 2000)) return GetLastError();
    *rtt = reply.entry.RoundTripTime;
    return reply.entry.Status;
}

static int ping(const char *host, int family, unsigned count)
{
    struct addrinfo hints = { .ai_family = family };
    struct addrinfo *addresses = NULL;
    if (getaddrinfo(host, NULL, &hints, &addresses) || !addresses) {
        printf("Ping request could not find host %s. Please check the name and try again.\n", host);
        return 1;
    }

    SOCKADDR *destination = addresses->ai_addr;
    bool ipv6 = destination->sa_family == AF_INET6;
    const void *address = ipv6 ? (const void *)&((SOCKADDR_IN6 *)destination)->sin6_addr :
                                 (const void *)&((SOCKADDR_IN *)destination)->sin_addr;
    char printable[INET6_ADDRSTRLEN];
    if (!inet_ntop(destination->sa_family, address, printable, sizeof(printable))) {
        puts("Could not format the destination address.");
        freeaddrinfo(addresses);
        return 1;
    }

    HANDLE icmp = ipv6 ? Icmp6CreateFile() : IcmpCreateFile();
    if (icmp == INVALID_HANDLE_VALUE) {
        puts("Network is not available.");
        freeaddrinfo(addresses);
        return 1;
    }
    BYTE payload[] = "abcdefghijklmnopqrstuvwabcdefghi";
    WORD size = (WORD)(sizeof(payload) - 1);
    printf("Pinging %s [%s] with %u bytes of data:\n", host, printable, size);

    unsigned received = 0;
    ULONG minimum = ~0u, maximum = 0, total = 0;
    for (unsigned i = 0; i < count; i++) {
        ULONG rtt = 0, ttl = 0;
        DWORD status = ipv6 ? echo6(icmp, (SOCKADDR_IN6 *)destination, payload, size, &rtt) :
                              echo4(icmp, (const SOCKADDR_IN *)destination, payload, size, &rtt, &ttl);
        if (status == IP_SUCCESS) {
            received++;
            total += rtt;
            if (rtt < minimum) minimum = rtt;
            if (rtt > maximum) maximum = rtt;
            const char *comparison = rtt < 10 ? "<" : "=";
            unsigned elapsed = rtt < 10 ? 10 : (unsigned)rtt;
            if (ipv6) printf("Reply from %s: time%s%ums\n", printable, comparison, elapsed);
            else printf("Reply from %s: bytes=%u time%s%ums TTL=%lu\n",
                        printable, size, comparison, elapsed, (unsigned long)ttl);
        } else if (status == IP_REQ_TIMED_OUT) {
            puts("Request timed out.");
        } else {
            printf("Send failed (error %lu).\n", (unsigned long)status);
        }
        fflush(stdout);
        if (i + 1 < count) Sleep(1000);
    }

    unsigned lost = count - received;
    printf("\nPing statistics for %s:\n", printable);
    printf("    Packets: Sent = %u, Received = %u, Lost = %u (%u%% loss)\n",
           count, received, lost, lost * 100 / count);
    if (received)
        printf("Approximate round trip times in milli-seconds:\n"
               "    Minimum = %lums, Maximum = %lums, Average = %lums\n",
               (unsigned long)minimum, (unsigned long)maximum, (unsigned long)(total / received));
    IcmpCloseHandle(icmp);
    freeaddrinfo(addresses);
    return received ? 0 : 1;
}

int main(int argc, char **argv)
{
    int family = AF_UNSPEC;
    unsigned count = 4;
    const char *host = NULL;
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (!strcmp(arg, "-4")) family = AF_INET;
        else if (!strcmp(arg, "-6")) family = AF_INET6;
        else if (!strcmp(arg, "-n") && i + 1 < argc) {
            char *end;
            const char *value = argv[++i];
            unsigned long number = strtoul(value, &end, 10);
            if (end == value || *end || !number || number > 100) return usage();
            count = (unsigned)number;
        } else if (!host && arg[0] != '-') host = arg;
        else return usage();
    }
    if (!host) return usage();
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data)) return 1;
    int result = ping(host, family, count);
    WSACleanup();
    return result;
}
