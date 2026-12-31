/*
 * ipconfig.exe: the network adapter's addresses
 *
 *   ipconfig            the addresses, gateway and DNS servers
 *   ipconfig /all       ... with the DHCPv6 client's identity, server and
 *                       lease and the DNS suffix search list
 *   ipconfig /release6  gives the DHCPv6 lease back (an administrator)
 *   ipconfig /renew6    asks for it again (an administrator)
 *
 * The adapter is the kernel's (novanet.h), as iphlpapi.dll reads it.
 */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winternl.h>
#include <novanet.h>
#include <stdio.h>
#include <string.h>

/* A DHCPv6 time: seconds, or "infinite" (0xFFFFFFFF) */
static const char *life(unsigned s, char *buf, size_t cap)
{
    if (s == 0xFFFFFFFFu) return "infinite";
    snprintf(buf, cap, "%u s", s);
    return buf;
}

static const char *address(int v6, const void *a, char buf[64])
{
    if (!inet_ntop(v6 ? AF_INET6 : AF_INET, a, buf, 64)) buf[0] = 0;
    return buf;
}

/* /release6 and /renew6: 0, or the exit code */
static int lease(int renew)
{
    LONG_PTR r = NtNovaSockCtl(0, NOVANET_DHCP6, renew, NULL);
    if (r < 0) { puts("The requested operation requires elevation."); return 1; }
    if (renew && r != NOVANET_DHCP6_DONE) {
        puts("An error occurred while renewing interface Ethernet : no DHCPv6 server answered.");
        return 1;
    }
    puts(renew ? "Renewed the DHCPv6 lease." :
         r == NOVANET_DHCP6_DONE   ? "Released the DHCPv6 lease (the server confirmed)." :
         r == NOVANET_DHCP6_SILENT ? "Released the DHCPv6 lease (no answer from the server)." :
                                     "The adapter Ethernet has no DHCPv6 lease to release.");
    return 0;
}

int main(int argc, char **argv)
{
    int all = 0, rc = 0;
    if (argc > 1) {
        const char *o = argv[1][0] == '/' || argv[1][0] == '-' ? argv[1] + 1 : "";
        if (argc == 2 && !_stricmp(o, "all")) all = 1;
        else if (argc == 2 && !_stricmp(o, "release6")) rc = lease(0);
        else if (argc == 2 && !_stricmp(o, "renew6")) rc = lease(1);
        else {
            puts("Usage: ipconfig [/all | /release6 | /renew6]");
            return strcmp(o, "?") ? 1 : 0;
        }
        if (rc) return rc;
    }
    NovaAdapter a;
    char s[64];
    memset(&a, 0, sizeof(a));
    if (NtNovaSockCtl(0, NOVANET_ADAPTER, 0, &a) != (LONG_PTR)sizeof(a)) { puts("The adapter could not be read."); return 1; }
    puts("\nWindows IP Configuration\n");
    puts(a.flags & 16 ? "Wireless LAN adapter Wi-Fi:\n" : "Ethernet adapter Ethernet:\n");
    if (a.dns_suffix[0])                                /* (the first name of the search list) */
        printf("   Connection-specific DNS Suffix  . : %.*s\n", (int)strcspn(a.dns_suffix, ","), a.dns_suffix);
    printf("   Description . . . . : %s\n", a.adapter);
    if (!(a.flags & 4)) return 0;
    printf("   Physical Address. . : %02X-%02X-%02X-%02X-%02X-%02X\n", a.mac[0], a.mac[1], a.mac[2], a.mac[3], a.mac[4], a.mac[5]);
    if (!(a.flags & 2)) { puts("   Media State . . . . : Media disconnected"); return 0; }
    for (int i = 0; i < a.ip6_count; i++) {             /* (as Windows: IPv6 first) */
        const char *t = a.ip6_preferred[i] ? "" : " (tentative)";
        address(1, a.ip6[i], s);
        if (a.ip6[i][0] == 0xFE && (a.ip6[i][1] & 0xC0) == 0x80) printf("   Link-local IPv6 Address : %s%%%u%s\n", s, a.if_index, t);
        else printf("   IPv6 Address. . . . : %s%s%s\n", s, t, all && a.ip6_dhcp[i] ? " (DHCPv6)" : "");
    }
    if (!(a.flags & 1)) puts("   IPv4 Address. . . . : (waiting for DHCP)");
    else {
        printf("   IPv4 Address. . . . : %s\n", address(0, &a.ip, s));
        printf("   Subnet Mask . . . . : %s\n", address(0, &a.mask, s));
        printf("   Default Gateway . . : %s\n", address(0, &a.gw, s));
    }
    for (int i = 0; i < a.dns_count; i++)
        printf(i ? "                         %s\n" : "   DNS Servers . . . . : %s\n", address(a.dns_v6[i], a.dns[i], s));
    if (!all) return 0;
    if (a.dhcp6_duid_len) {
        printf("   DHCPv6 IAID . . . . : %u\n   DHCPv6 Client DUID. : ", a.dhcp6_iaid);
        for (int i = 0; i < a.dhcp6_duid_len; i++) printf(i ? "-%02X" : "%02X", a.dhcp6_duid[i]);
        puts("");
    }
    static const unsigned char none[16];
    if (memcmp(a.dhcp6_server, none, 16)) {
        char v[16], t1[16], t2[16];
        printf("   DHCPv6 Server . . . : %s\n", address(1, a.dhcp6_server, s));
        unsigned left = a.dhcp6_valid == 0xFFFFFFFFu ? a.dhcp6_valid : a.dhcp6_valid > a.dhcp6_age ? a.dhcp6_valid - a.dhcp6_age : 0;
        printf("   DHCPv6 Lease. . . . : %s left (renews at %s, rebinds at %s)\n",
               life(left, v, sizeof(v)), life(a.dhcp6_t1, t1, sizeof(t1)), life(a.dhcp6_t2, t2, sizeof(t2)));
    }
    const char *head = "   DNS Suffix Search List. : ";
    for (const char *n = a.dns_suffix; *n; ) {
        int len = (int)strcspn(n, ",");
        printf("%s%.*s\n", head, len, n);
        head = "                             ";
        n += len;
        if (*n) n++;
    }
    return 0;
}
