/* DeviceIoControl contract for the TCP/IP service's active Ethernet adapter.
 * Addresses are IPv4 in network byte order. Zero denotes an optional value
 * left blank. With Automatic selected, only the DNS fields are applied. */
#pragma once

#include <stdint.h>

#define NOVA_TCPIP_DEVICE L"\\\\.\\NovaTcpip"
#define NOVA_TCPIP_QUERY    0x00222000u
#define NOVA_TCPIP_VALIDATE 0x00222004u
#define NOVA_TCPIP_APPLY    0x00222008u
#define NOVA_TCPIP_DHCP6_QUERY   0x0022200cu
#define NOVA_TCPIP_DHCP6_RELEASE 0x00222010u
#define NOVA_TCPIP_DHCP6_RENEW   0x00222014u

typedef struct {
    uint32_t manual_ip, ip, mask, gateway, dns[2];
} NovaTcpipSettings;

typedef struct {
    NovaTcpipSettings saved;
    uint32_t live_ip, live_mask, live_gateway;
} NovaTcpipStatus;

typedef struct { char error[96]; } NovaTcpipValidation;

typedef struct {
    uint32_t bound, remaining, t1, t2;
} NovaTcpipDhcp6Lease;

/* DHCPv6 RELEASE returns int32_t -1 (no lease), 0 (unconfirmed) or 1
 * (confirmed). RENEW returns int32_t 0 (timeout) or 1 (completed). */
_Static_assert(sizeof(NovaTcpipSettings) == 24 && sizeof(NovaTcpipStatus) == 36 &&
               sizeof(NovaTcpipValidation) == 96 && sizeof(NovaTcpipDhcp6Lease) == 16, "NovaTcpip ABI");
