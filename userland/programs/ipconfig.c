/* Print the Win32 IP Helper snapshot. NovaTcpip supplies DHCPv6 lease
 * timers and the two operations serviced by NovaOS's DHCPv6 client. */
#include <iphlpapi.h>
#include <ws2tcpip.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../include/nova_tcpip_config.h"

static DWORD dhcp6_control(DWORD code, void *result, DWORD bytes)
{
    HANDLE device = CreateFileW(NOVA_TCPIP_DEVICE, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                NULL, OPEN_EXISTING, 0, NULL);
    if (device == INVALID_HANDLE_VALUE) return GetLastError();
    DWORD done;
    BOOL ok = DeviceIoControl(device, code, NULL, 0, result, bytes, &done, NULL);
    DWORD error = ok ? done == bytes ? ERROR_SUCCESS : ERROR_INVALID_DATA : GetLastError();
    CloseHandle(device);
    return error;
}

static DWORD adapter_table(IP_ADAPTER_ADDRESSES **out)
{
    ULONG bytes = 0;
    for (unsigned attempt = 0; attempt < 4; attempt++) {
        ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST;
        DWORD status = GetAdaptersAddresses(AF_UNSPEC, flags, NULL, *out, &bytes);
        if (status != ERROR_BUFFER_OVERFLOW) return status;
        free(*out);
        *out = malloc(bytes);
        if (!*out) return ERROR_NOT_ENOUGH_MEMORY;
    }
    return ERROR_BUFFER_OVERFLOW;
}

static bool socket_text(const SOCKET_ADDRESS *address, char text[INET6_ADDRSTRLEN])
{
    if (!address->lpSockaddr || address->iSockaddrLength < (int)sizeof(SOCKADDR)) return false;
    if (address->lpSockaddr->sa_family == AF_INET) {
        const SOCKADDR_IN *ip = (const SOCKADDR_IN *)address->lpSockaddr;
        return inet_ntop(AF_INET, &ip->sin_addr, text, INET6_ADDRSTRLEN) != NULL;
    }
    if (address->lpSockaddr->sa_family == AF_INET6 && address->iSockaddrLength >= (int)sizeof(SOCKADDR_IN6)) {
        const SOCKADDR_IN6 *ip = (const SOCKADDR_IN6 *)address->lpSockaddr;
        return inet_ntop(AF_INET6, &ip->sin6_addr, text, INET6_ADDRSTRLEN) != NULL;
    }
    return false;
}

static void print_ipv4(const IP_ADAPTER_ADDRESSES *adapter, const IP_ADAPTER_UNICAST_ADDRESS *entry)
{
    char address[INET6_ADDRSTRLEN];
    if (!entry || !socket_text(&entry->Address, address)) {
        puts("   IPv4 Address. . . . : (waiting for DHCP)");
        return;
    }
    printf("   IPv4 Address. . . . : %s\n", address);
    unsigned length = entry->OnLinkPrefixLength;
    if (length <= 32) {
        ULONG mask = length ? 0xFFFFFFFFu << (32 - length) : 0;
        printf("   Subnet Mask . . . . : %u.%u.%u.%u\n",
               (unsigned)(mask >> 24), (unsigned)(mask >> 16 & 255),
               (unsigned)(mask >> 8 & 255), (unsigned)(mask & 255));
    }
    for (const IP_ADAPTER_GATEWAY_ADDRESS *gateway = adapter->FirstGatewayAddress; gateway; gateway = gateway->Next) {
        if (gateway->Address.lpSockaddr && gateway->Address.lpSockaddr->sa_family == AF_INET &&
            socket_text(&gateway->Address, address)) {
            printf("   Default Gateway . . : %s\n", address);
            return;
        }
    }
    puts("   Default Gateway . . : 0.0.0.0");
}

static const char *lifetime(uint32_t seconds, char text[20])
{
    if (seconds == UINT32_MAX) return "infinite";
    snprintf(text, 20, "%u s", (unsigned)seconds);
    return text;
}

static void print_dhcp6(const IP_ADAPTER_ADDRESSES *adapter)
{
    if (adapter->Dhcpv6ClientDuidLength) {
        printf("   DHCPv6 IAID . . . . : %lu\n", (unsigned long)adapter->Dhcpv6Iaid);
        printf("   DHCPv6 Client DUID. : ");
        unsigned count = adapter->Dhcpv6ClientDuidLength;
        if (count > sizeof(adapter->Dhcpv6ClientDuid)) count = sizeof(adapter->Dhcpv6ClientDuid);
        for (unsigned i = 0; i < count; i++) printf(i ? "-%02X" : "%02X", adapter->Dhcpv6ClientDuid[i]);
        putchar('\n');
    }
    char server[INET6_ADDRSTRLEN];
    if (socket_text(&adapter->Dhcpv6Server, server)) {
        printf("   DHCPv6 Server . . . : %s\n", server);
        NovaTcpipDhcp6Lease lease;
        if (!dhcp6_control(NOVA_TCPIP_DHCP6_QUERY, &lease, sizeof(lease)) && lease.bound) {
            char remaining[20], t1[20], t2[20];
            printf("   DHCPv6 Lease. . . . : %s left (renews at %s, rebinds at %s)\n",
                   lifetime(lease.remaining, remaining), lifetime(lease.t1, t1), lifetime(lease.t2, t2));
        }
    }
    bool first = true;
    for (const IP_ADAPTER_DNS_SUFFIX *suffix = adapter->FirstDnsSuffix; suffix; suffix = suffix->Next) {
        printf(first ? "   DNS Suffix Search List. : %ls\n" : "                             %ls\n", suffix->String);
        first = false;
    }
}

static void print_adapter(const IP_ADAPTER_ADDRESSES *adapter, bool all)
{
    printf("%s adapter %ls:\n\n", adapter->IfType == IF_TYPE_IEEE80211 ? "Wireless LAN" : "Ethernet",
           adapter->FriendlyName);
    if (adapter->DnsSuffix && adapter->DnsSuffix[0])
        printf("   Connection-specific DNS Suffix  . : %ls\n", adapter->DnsSuffix);
    printf("   Description . . . . : %ls\n", adapter->Description);
    if (adapter->PhysicalAddressLength) {
        printf("   Physical Address. . : ");
        unsigned count = adapter->PhysicalAddressLength;
        if (count > sizeof(adapter->PhysicalAddress)) count = sizeof(adapter->PhysicalAddress);
        for (unsigned i = 0; i < count; i++) printf(i ? "-%02x" : "%02x", adapter->PhysicalAddress[i]);
        putchar('\n');
    }
    if (adapter->OperStatus != IfOperStatusUp) {
        puts("   Media State . . . . : Media disconnected");
        return;
    }

    const IP_ADAPTER_UNICAST_ADDRESS *ipv4 = NULL;
    for (const IP_ADAPTER_UNICAST_ADDRESS *entry = adapter->FirstUnicastAddress; entry; entry = entry->Next) {
        char address[INET6_ADDRSTRLEN];
        if (!socket_text(&entry->Address, address)) continue;
        if (entry->Address.lpSockaddr->sa_family == AF_INET) {
            if (!ipv4) ipv4 = entry;
            continue;
        }
        const SOCKADDR_IN6 *ip = (const SOCKADDR_IN6 *)entry->Address.lpSockaddr;
        const char *tentative = entry->DadState == IpDadStateTentative ? " (tentative)" : "";
        if (IN6_IS_ADDR_LINKLOCAL(&ip->sin6_addr))
            printf("   Link-local IPv6 Address : %s%%%lu%s\n", address, (unsigned long)ip->sin6_scope_id, tentative);
        else
            printf("   IPv6 Address. . . . : %s%s%s\n", address, tentative,
                   all && entry->PrefixOrigin == IpPrefixOriginDhcp ? " (DHCPv6)" : "");
    }
    print_ipv4(adapter, ipv4);

    bool first = true;
    for (const IP_ADAPTER_DNS_SERVER_ADDRESS *dns = adapter->FirstDnsServerAddress; dns; dns = dns->Next) {
        char address[INET6_ADDRSTRLEN];
        if (!socket_text(&dns->Address, address)) continue;
        printf(first ? "   DNS Servers . . . . : %s\n" : "                         %s\n", address);
        first = false;
    }
    if (all) print_dhcp6(adapter);
}

int main(int argc, char **argv)
{
    bool all = false;
    DWORD operation = 0;
    if (argc == 2 && (argv[1][0] == '/' || argv[1][0] == '-')) {
        const char *option = argv[1] + 1;
        all = !_stricmp(option, "all");
        if (!_stricmp(option, "release6")) operation = NOVA_TCPIP_DHCP6_RELEASE;
        if (!_stricmp(option, "renew6")) operation = NOVA_TCPIP_DHCP6_RENEW;
    }
    if (argc > 1 && !all && !operation) {
        puts("Usage: ipconfig [/all | /release6 | /renew6]");
        return 2;
    }
    int result = 0;
    if (operation) {
        int32_t state;
        DWORD error = dhcp6_control(operation, &state, sizeof(state));
        if (error) {
            printf("DHCPv6 operation failed (error %lu).\n", (unsigned long)error);
            result = 1;
        } else if (operation == NOVA_TCPIP_DHCP6_RELEASE) {
            puts(state > 0 ? "Released the DHCPv6 lease (the server confirmed)." :
                 state == 0 ? "Released the DHCPv6 lease (no answer from the server)." :
                              "The adapter Ethernet has no DHCPv6 lease to release.");
        } else if (state) puts("Renewed the DHCPv6 lease.");
        else {
            puts("An error occurred while renewing interface Ethernet : no DHCPv6 server answered.");
            result = 1;
        }
    }
    IP_ADAPTER_ADDRESSES *adapters = NULL;
    DWORD status = adapter_table(&adapters);
    if (status == ERROR_NO_DATA)
        puts("Ethernet adapter Ethernet:\n\n   Description . . . . : No network adapter");
    else if (status) {
        printf("Could not read adapter status (error %lu).\n", (unsigned long)status);
        result = 1;
    } else {
        for (const IP_ADAPTER_ADDRESSES *adapter = adapters; adapter; adapter = adapter->Next)
            print_adapter(adapter, all);
    }
    free(adapters);
    return result;
}
