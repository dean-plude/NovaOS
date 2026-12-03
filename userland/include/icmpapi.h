#pragma once
#include <winsock2.h>

typedef ULONG IPAddr;
typedef struct ip_option_information {
    UCHAR Ttl, Tos, Flags, OptionsSize;
    PUCHAR OptionsData;
} IP_OPTION_INFORMATION, *PIP_OPTION_INFORMATION;

typedef struct icmp_echo_reply {
    IPAddr Address;
    ULONG Status, RoundTripTime;
    USHORT DataSize, Reserved;
    PVOID Data;
    IP_OPTION_INFORMATION Options;
} ICMP_ECHO_REPLY, *PICMP_ECHO_REPLY;

typedef struct _IPV6_ADDRESS_EX {
    USHORT sin6_port;
    ULONG sin6_flowinfo;
    USHORT sin6_addr[8];
    ULONG sin6_scope_id;
} IPV6_ADDRESS_EX;

typedef struct icmpv6_echo_reply {
    IPV6_ADDRESS_EX Address;
    ULONG Status;
    unsigned int RoundTripTime;
} ICMPV6_ECHO_REPLY, *PICMPV6_ECHO_REPLY;

#define IP_SUCCESS             0
#define IP_BUF_TOO_SMALL       11001
#define IP_REQ_TIMED_OUT       11010
#define IP_GENERAL_FAILURE     11050

#ifdef NOVA_BUILD_IPHLPAPI
#define ICMPAPI_DECL __declspec(dllexport)
#else
#define ICMPAPI_DECL __declspec(dllimport)
#endif

ICMPAPI_DECL HANDLE WINAPI IcmpCreateFile(void);
ICMPAPI_DECL HANDLE WINAPI Icmp6CreateFile(void);
ICMPAPI_DECL BOOL WINAPI IcmpCloseHandle(HANDLE icmp);
ICMPAPI_DECL DWORD WINAPI IcmpSendEcho(HANDLE icmp, IPAddr destination, LPVOID request, WORD request_size,
                                      PIP_OPTION_INFORMATION options, LPVOID reply, DWORD reply_size, DWORD timeout);
ICMPAPI_DECL DWORD WINAPI Icmp6SendEcho2(HANDLE icmp, HANDLE event, FARPROC apc, PVOID context,
                                        SOCKADDR_IN6 *source, SOCKADDR_IN6 *destination,
                                        LPVOID request, WORD request_size, PIP_OPTION_INFORMATION options,
                                        LPVOID reply, DWORD reply_size, DWORD timeout);
#undef ICMPAPI_DECL
