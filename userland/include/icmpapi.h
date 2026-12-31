/* icmpapi.h: ICMP echo requests (iphlpapi.dll), with the structures and
 * statuses of ipexport.h */
#ifndef _ICMPAPI_H_
#define _ICMPAPI_H_

#include <windows.h>

typedef ULONG IPAddr;
typedef ULONG IP_STATUS;

typedef struct ip_option_information {
    UCHAR  Ttl, Tos, Flags, OptionsSize;
    PUCHAR OptionsData;
} IP_OPTION_INFORMATION, *PIP_OPTION_INFORMATION;

typedef struct icmp_echo_reply {
    IPAddr  Address;
    ULONG   Status, RoundTripTime;
    USHORT  DataSize, Reserved;
    PVOID   Data;
    IP_OPTION_INFORMATION Options;
} ICMP_ECHO_REPLY, *PICMP_ECHO_REPLY;


#pragma pack(push, 1)
typedef struct _IPV6_ADDRESS_EX {
    USHORT sin6_port;
    ULONG  sin6_flowinfo;
    USHORT sin6_addr[8];
    ULONG  sin6_scope_id;
} IPV6_ADDRESS_EX, *PIPV6_ADDRESS_EX;
#pragma pack(pop)

typedef struct icmpv6_echo_reply_lh {
    IPV6_ADDRESS_EX Address;
    ULONG           Status;
    unsigned int    RoundTripTime;
} ICMPV6_ECHO_REPLY, *PICMPV6_ECHO_REPLY;

#define IP_SUCCESS               0
#define IP_BUF_TOO_SMALL         11001
#define IP_DEST_NET_UNREACHABLE  11002
#define IP_DEST_HOST_UNREACHABLE 11003
#define IP_DEST_PROT_UNREACHABLE 11004
#define IP_DEST_PORT_UNREACHABLE 11005
#define IP_NO_RESOURCES          11006
#define IP_PACKET_TOO_BIG        11009
#define IP_REQ_TIMED_OUT         11010
#define IP_TTL_EXPIRED_TRANSIT   11013
#define IP_GENERAL_FAILURE       11050

struct sockaddr_in6;
struct _IO_STATUS_BLOCK;
typedef VOID (WINAPI *PIO_APC_ROUTINE_ICMP)(PVOID ctx, struct _IO_STATUS_BLOCK *iosb, ULONG reserved);

#ifndef ICMPAPI
#define ICMPAPI                                 /* (iphlpapi.dll itself: dllexport) */
#endif
ICMPAPI HANDLE WINAPI IcmpCreateFile(void);
ICMPAPI HANDLE WINAPI Icmp6CreateFile(void);
ICMPAPI BOOL WINAPI IcmpCloseHandle(HANDLE h);
ICMPAPI DWORD WINAPI IcmpSendEcho(HANDLE h, IPAddr to, LPVOID data, WORD size, PIP_OPTION_INFORMATION opt,
                           LPVOID reply, DWORD reply_size, DWORD timeout);
ICMPAPI DWORD WINAPI IcmpSendEcho2(HANDLE h, HANDLE event, PIO_APC_ROUTINE_ICMP apc, PVOID ctx, IPAddr to, LPVOID data, WORD size,
                            PIP_OPTION_INFORMATION opt, LPVOID reply, DWORD reply_size, DWORD timeout);
ICMPAPI DWORD WINAPI IcmpSendEcho2Ex(HANDLE h, HANDLE event, PIO_APC_ROUTINE_ICMP apc, PVOID ctx, IPAddr from, IPAddr to,
                              LPVOID data, WORD size, PIP_OPTION_INFORMATION opt, LPVOID reply, DWORD reply_size, DWORD timeout);
ICMPAPI DWORD WINAPI Icmp6SendEcho2(HANDLE h, HANDLE event, PIO_APC_ROUTINE_ICMP apc, PVOID ctx, struct sockaddr_in6 *from,
                             struct sockaddr_in6 *to, LPVOID data, WORD size, PIP_OPTION_INFORMATION opt,
                             LPVOID reply, DWORD reply_size, DWORD timeout);
ICMPAPI DWORD WINAPI IcmpParseReplies(LPVOID reply, DWORD reply_size);
ICMPAPI DWORD WINAPI Icmp6ParseReplies(LPVOID reply, DWORD reply_size);

#endif
