#pragma once
#include <winsock2.h>

typedef struct _IP_ADAPTER_UNICAST_ADDRESS_LH {
    union { ULONGLONG Alignment; struct { ULONG Length; DWORD Flags; }; };
    struct _IP_ADAPTER_UNICAST_ADDRESS_LH *Next;
    SOCKET_ADDRESS Address;
    INT PrefixOrigin, SuffixOrigin, DadState;
    ULONG ValidLifetime, PreferredLifetime, LeaseLifetime;
    UINT8 OnLinkPrefixLength;
} IP_ADAPTER_UNICAST_ADDRESS_LH, IP_ADAPTER_UNICAST_ADDRESS;

typedef struct _IP_ADAPTER_DNS_SERVER_ADDRESS_XP {
    union { ULONGLONG Alignment; struct { ULONG Length; DWORD Reserved; }; };
    struct _IP_ADAPTER_DNS_SERVER_ADDRESS_XP *Next;
    SOCKET_ADDRESS Address;
} IP_ADAPTER_DNS_SERVER_ADDRESS_XP, IP_ADAPTER_DNS_SERVER_ADDRESS;

typedef struct _IP_ADAPTER_GATEWAY_ADDRESS_LH {
    union { ULONGLONG Alignment; struct { ULONG Length; DWORD Reserved; }; };
    struct _IP_ADAPTER_GATEWAY_ADDRESS_LH *Next;
    SOCKET_ADDRESS Address;
} IP_ADAPTER_GATEWAY_ADDRESS_LH, IP_ADAPTER_GATEWAY_ADDRESS;

typedef struct _IP_ADAPTER_PREFIX_XP {
    union { ULONGLONG Alignment; struct { ULONG Length; DWORD Flags; }; };
    struct _IP_ADAPTER_PREFIX_XP *Next;
    SOCKET_ADDRESS Address;
    ULONG PrefixLength;
} IP_ADAPTER_PREFIX_XP, IP_ADAPTER_PREFIX;

typedef struct _IP_ADAPTER_DNS_SUFFIX {
    struct _IP_ADAPTER_DNS_SUFFIX *Next;
    WCHAR String[256];
} IP_ADAPTER_DNS_SUFFIX;

typedef struct _IP_ADAPTER_ADDRESSES_LH {
    union { ULONGLONG Alignment; struct { ULONG Length; DWORD IfIndex; }; };
    struct _IP_ADAPTER_ADDRESSES_LH *Next;
    CHAR *AdapterName;
    IP_ADAPTER_UNICAST_ADDRESS *FirstUnicastAddress;
    struct _IP_ADAPTER_ANYCAST_ADDRESS_XP *FirstAnycastAddress;
    struct _IP_ADAPTER_MULTICAST_ADDRESS_XP *FirstMulticastAddress;
    IP_ADAPTER_DNS_SERVER_ADDRESS *FirstDnsServerAddress;
    PWCHAR DnsSuffix, Description, FriendlyName;
    BYTE PhysicalAddress[8];
    ULONG PhysicalAddressLength, Flags, Mtu, IfType;
    INT OperStatus;
    DWORD Ipv6IfIndex;
    ULONG ZoneIndices[16];
    IP_ADAPTER_PREFIX *FirstPrefix;
    ULONG64 TransmitLinkSpeed, ReceiveLinkSpeed;
    struct _IP_ADAPTER_WINS_SERVER_ADDRESS_LH *FirstWinsServerAddress;
    IP_ADAPTER_GATEWAY_ADDRESS *FirstGatewayAddress;
    ULONG Ipv4Metric, Ipv6Metric;
    union { ULONG64 Value; } Luid;
    SOCKET_ADDRESS Dhcpv4Server;
    ULONG CompartmentId;
    GUID NetworkGuid;
    INT ConnectionType, TunnelType;
    SOCKET_ADDRESS Dhcpv6Server;
    BYTE Dhcpv6ClientDuid[130];
    ULONG Dhcpv6ClientDuidLength, Dhcpv6Iaid;
    IP_ADAPTER_DNS_SUFFIX *FirstDnsSuffix;
} IP_ADAPTER_ADDRESSES_LH, IP_ADAPTER_ADDRESSES, *PIP_ADAPTER_ADDRESSES;

#define GAA_FLAG_SKIP_UNICAST       0x01
#define GAA_FLAG_SKIP_ANYCAST       0x02
#define GAA_FLAG_SKIP_MULTICAST     0x04
#define GAA_FLAG_SKIP_DNS_SERVER    0x08
#define GAA_FLAG_INCLUDE_PREFIX     0x10
#define GAA_FLAG_SKIP_FRIENDLY_NAME 0x20
#define GAA_FLAG_INCLUDE_GATEWAYS   0x80

#define IF_TYPE_ETHERNET_CSMACD 6u
#define IF_TYPE_IEEE80211       71u
#define IfOperStatusUp          1
#define IpPrefixOriginDhcp      3
#define IpDadStateTentative     1

#ifdef NOVA_BUILD_IPHLPAPI
__declspec(dllexport)
#else
__declspec(dllimport)
#endif
ULONG WINAPI GetAdaptersAddresses(ULONG family, ULONG flags, PVOID reserved, PIP_ADAPTER_ADDRESSES addresses, PULONG size);
