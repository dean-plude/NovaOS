/*
 * novanet.h: what NovaOS's network stack (kernel/net/net.c, through
 * kernel/um/um_socket.c) and iphlpapi.dll say to each other, beyond the
 * sockets themselves (NtNovaSockCtl with no handle).
 *
 *   op 16  the adapter: out gets a NovaAdapter; returns its size;
 *   op 25  the DHCPv6 lease (an administrator's): arg 0 releases it, 1 asks
 *          again; returns NOVANET_DHCP6_* or a negative Winsock error;
 *   op 26  the IPv4 settings made by hand (NovaNetConfig into out, arg 0),
 *          or new ones from it (arg 1: an administrator's); returns 0, 1
 *          with why in err when they are not valid, or a negative Winsock
 *          error;
 *   op 24  one ICMP or ICMPv6 echo request: out is a NovaEcho, which gets
 *          the answer.  Returns 0 (its status says how it went), or a
 *          negative Winsock error when nothing could be sent.
 *
 * Everything here is plain C (no windows.h): the kernel includes it too.
 */
#pragma once

#define NOVANET_ADAPTER 16
#define NOVANET_ECHO    24
#define NOVANET_DHCP6   25
#define NOVANET_CONFIG  26

#define NOVANET_IP6_MAX 4

typedef struct {
    unsigned int   flags;                   /* bit 0 configured, 1 link, 2 present, 3 IPv4 by DHCP, 4 Wi-Fi carries the network */
    unsigned int   if_index;
    unsigned char  mac[6], ip6_count, dns_count;
    unsigned int   ip, mask, gw;            /* network byte order */
    unsigned char  ip6[NOVANET_IP6_MAX][16];
    unsigned char  ip6_preferred[NOVANET_IP6_MAX];
    unsigned char  dns_v6[3];               /* dns[i] is IPv6 (else IPv4 in its first 4 bytes) */
    unsigned char  dns[3][16];
    char           adapter[64];
    unsigned char  ip6_dhcp[NOVANET_IP6_MAX];   /* ip6[i] leased from a DHCPv6 server */
    unsigned int   ip6_valid[NOVANET_IP6_MAX], ip6_pref[NOVANET_IP6_MAX];   /* lifetimes left, s */
    unsigned int   dhcp6_iaid;
    unsigned char  dhcp6_server[16];        /* (zero: no lease) */
    unsigned char  dhcp6_duid_len, dhcp6_duid[20];
    char           dns_suffix[128];         /* the search list: "a.example,b.example" */
    unsigned int   dhcp6_valid, dhcp6_age, dhcp6_t1, dhcp6_t2;   /* the lease's times, s */
    unsigned char  gw_known, gw_mac[6];     /* the gateway's address on the wire, once it has answered */
} NovaAdapter;

/* op 25's answers */
#define NOVANET_DHCP6_NONE    0             /* no lease to release; no server answered */
#define NOVANET_DHCP6_DONE    1             /* released, or renewed */
#define NOVANET_DHCP6_SILENT  2             /* released, though the server did not confirm */

#define NOVA_ECHO_MAX 1452                  /* the most data one unfragmented packet carries (either family) */

typedef struct {
    unsigned int   v6;
    unsigned char  addr[16];                /* in: whom to ask; out: who answered (network order; IPv4 in the first 4 bytes) */
    unsigned int   timeout_ms;
    unsigned int   ttl;                     /* in: the request's (0: the usual); out: the answer's */
    unsigned int   status;                  /* out: 0, or iphlpapi's IP_* status (11010: no answer in time) */
    unsigned int   rtt_us;                  /* out */
    unsigned int   len;                     /* in and out: bytes of data */
    unsigned char  data[NOVA_ECHO_MAX];
} NovaEcho;

typedef struct {                            /* addresses in network byte order */
    unsigned int   manual_ip;               /* else they come from DHCP */
    unsigned int   ip, mask, gw;            /* (gw 0: none) */
    unsigned int   manual_dns;              /* else DHCP's */
    unsigned int   dns[2];                  /* preferred, alternate (0: none) */
    char           err[96];
} NovaNetConfig;
