/*
 * net.c — NovaOS networking: lwIP glue, the net thread, async operations
 *
 * Threading: lwIP is configured NO_SYS (see port/lwipopts.h).  Every call
 * into lwIP happens with g_lock held — from the net thread (receive path,
 * timers, timeouts) or from app threads (starting/releasing operations).
 * lwIP callbacks therefore also run under the lock and only record data.
 * The HTTP/HTTPS client lives in http.c; TLS (Mbed TLS, tls.c) runs from
 * the same callbacks, so handshake crypto happens on the net thread.
 */

#include "../ke/waitq.h"
#include "net_internal.h"
#include "tls.h"
#include "../drivers/e1000.h"
#include "../drivers/virtio_net.h"
#include "../drivers/netvsc.h"
#include "../fs/bootlog.h"
#include "../hal/pci.h"
#include "../ke/printf.h"
#include "../ke/scheduler.h"
#include "../mm/vmm.h"
#include "../lib/string.h"
#include "../arch/x86_64/cpu.h"
#include "../um/um.h"
#include "../um/um_internal.h"
#include "../nt/ntapi.h"
#include "../wm/consent.h"
#include "../wm/logon.h"
#include "../../include/nova_tcpip_config.h"
#include "mbedtls/sha1.h"

#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/timeouts.h"
#include "lwip/dhcp.h"
#include "lwip/dhcp6.h"
#include "lwip/dns.h"
#include "lwip/raw.h"
#include "lwip/ip6_addr.h"
#include "lwip/nd6.h"
#include "lwip/mld6.h"
#include "lwip/prot/icmp6.h"
#include "lwip/ethip6.h"
#include "lwip/ip.h"
#include "lwip/tcp.h"
#include "lwip/icmp.h"
#include "lwip/inet_chksum.h"
#include "lwip/prot/ip4.h"
#include "lwip/ip4_addr.h"
#include "netif/etharp.h"
#include "netif/ethernet.h"

#define NET_OPS         128
#define PING_ID         0x4E4F                 /* "NO" */
#define PING_TIMEOUT    200                    /* ticks (2 s) */
#define NET_STACK       (64 * 1024)            /* net thread: room for TLS crypto */

static struct netif     g_netif;
static bool             g_up;
static bool             g_link;
static volatile int     g_lock;
static NetOp            g_ops[NET_OPS];
static struct raw_pcb  *g_ping_pcb, *g_ping6_pcb;
static NetConfig        g_cfg;                 /* manual settings (zero: DHCP for everything) */

/* The adapter: an Intel e1000/e1000e or a virtio one, the first found (or
 * Hyper-V's, run as an external adapter: g_external) */
typedef struct {
    bool        (*present)(void);
    const char *(*name)(void);
    void        (*mac)(UINT8 mac[6]);
    bool        (*link_up)(void);
    bool        (*transmit)(const void *frame, UINT16 len);
    int         (*receive)(void *buf, int cap);
    void        (*resume)(void);
} Nic;
static const Nic g_e1000  = { E1000Present, E1000Name, E1000Mac, E1000LinkUp, E1000Transmit, E1000Receive, E1000Resume };
static const Nic g_virtio = { VirtioNetPresent, VirtioNetName, VirtioNetMac, VirtioNetLinkUp,
                              VirtioNetTransmit, VirtioNetReceive, VirtioNetResume };
/* No adapter: the stack still runs for 127.0.0.1 and ::1 (programs talk
 * to themselves over loopback: Audacity's plugin scanner, local servers) */
static bool        none_present(void) { return false; }
static const char *none_name(void) { return "none"; }
static void        none_mac(UINT8 mac[6]) { static const UINT8 m[6] = { 0x02, 0x4E, 0x4F, 0x56, 0x41, 0x00 }; memcpy(mac, m, 6); }
static bool        none_link_up(void) { return false; }
static bool        none_transmit(const void *frame, UINT16 len) { (void)frame; (void)len; return false; }
static int         none_receive(void *buf, int cap) { (void)buf; (void)cap; return 0; }
static void        none_resume(void) {}
static const Nic g_none = { none_present, none_name, none_mac, none_link_up, none_transmit, none_receive, none_resume };
static const Nic *g_nic = &g_e1000;

/* An adapter another driver runs (NetAttach) */
static const NetAdapter *g_ext;
static bool        ext_present(void) { return g_ext != NULL; }
static const char *ext_name(void) { return g_ext ? g_ext->name() : "none"; }
static void        ext_mac(UINT8 mac[6]) { if (g_ext) g_ext->mac(mac); }
static bool        ext_link_up(void) { return g_ext && g_ext->link_up(); }
static bool        ext_transmit(const void *frame, UINT16 len) { return g_ext && g_ext->transmit(frame, len); }
static int         ext_receive(void *buf, int cap) { return g_ext ? g_ext->receive(buf, cap) : 0; }
static const Nic g_external = { ext_present, ext_name, ext_mac, ext_link_up, ext_transmit, ext_receive, none_resume };
/* What the last NetAttach replaced, which NetDetach puts back (a Wi-Fi
 * connection over the Ethernet card: when it ends, the card again) */
static const Nic        *g_prev_nic;
static const NetAdapter *g_prev_ext;

/* -----------------------------------------------------------------------
 * Platform hooks for lwIP (port/arch/cc.h)
 * ----------------------------------------------------------------------- */
u32_t sys_now(void) { return (u32_t)(sched_ticks() * 10); }

unsigned int net_random(void)
{
    static UINT64 s;
    if (!s) s = rdtsc() | 1;
    s ^= s << 13; s ^= s >> 7; s ^= s << 17;
    return (unsigned int)s;
}

void net_assert_fail(const char *msg, const char *file, int line)
{
    kprintf("[NET] lwIP assertion failed: %s (%s:%d)\n", msg, file, line);
    for (;;) { cli(); hlt(); }
}

/* -----------------------------------------------------------------------
 * Lock
 * ----------------------------------------------------------------------- */
/* Yielding alone can starve the holder: waiters of higher priority hand
 * the CPU to each other round and round, never to a holder of lower
 * priority queued behind them (Firefox's processes asking for random
 * bytes as they start froze the whole desktop this way under KVM, run #52
 * of nightly.yml).  After a few yields a waiter sleeps briefly instead:
 * off the run queue, it lets the holder have the CPU. */
#define NET_LOCK_YIELDS     8
#define NET_LOCK_NAP_100NS  1000            /* 0.1 ms */
void net_lock(void)
{
    for (int tries = 0; __atomic_exchange_n(&g_lock, 1, __ATOMIC_ACQUIRE); tries++) {
        if (tries < NET_LOCK_YIELDS) sched_yield();
        else sched_sleep_until_tsc(NULL, sched_tsc_after(NET_LOCK_NAP_100NS));
    }
}

void net_unlock(void)
{
    __atomic_store_n(&g_lock, 0, __ATOMIC_RELEASE);
}

/* -----------------------------------------------------------------------
 * Network waits (net_internal.h)
 * ----------------------------------------------------------------------- */
static WaitQueue g_netq = WAITQ_INIT;

UINT32 net_gen(void)                              { return waitq_gen(&g_netq); }
void   net_wake(void)                             { waitq_wake_boost(&g_netq, BOOST_NETWORK, 0); }
void   net_wait_ticks(UINT32 gen, UINT64 max_ticks) { waitq_wait(&g_netq, gen, max_ticks); }
void   net_wait(UINT32 gen)                       { waitq_wait(&g_netq, gen, 10); }

/* -----------------------------------------------------------------------
 * Network interface ↔ the adapter
 * ----------------------------------------------------------------------- */
/* What the adapter moved (frames, as Windows counts an interface's
 * octets), under the network lock: NetGetStatus, Task Manager's graph */
static UINT64 g_in_octets, g_out_octets, g_in_frames, g_out_frames;

static err_t link_output(struct netif *n, struct pbuf *p)
{
    (void)n;
    static UINT8 frame[E1000_MTU_FRAME + 16];
    UINT16 len = pbuf_copy_partial(p, frame, sizeof(frame), 0);
    for (int i = 0; i < 1000; i++) {
        if (g_nic->transmit(frame, len)) {
            g_out_octets += len;
            g_out_frames++;
            return ERR_OK;
        }
        pause_cpu();
    }
    return ERR_IF;
}

/* The adapter's IP output, through the filtering engine's outbound
 * transport layer first (wfp.h) */
static err_t filtered_output(struct netif *n, struct pbuf *p, const ip4_addr_t *ip)
{
    if (!net_filter_outbound(p, false)) return ERR_OK;      /* (dropped, as a blocked packet is on Windows) */
    return etharp_output(n, p, ip);
}

static err_t filtered_output_ip6(struct netif *n, struct pbuf *p, const ip6_addr_t *ip)
{
    if (!net_filter_outbound(p, true)) return ERR_OK;
    return ethip6_output(n, p, ip);
}

static err_t netif_setup(struct netif *n)
{
    n->name[0] = 'e'; n->name[1] = 'n';
    n->hwaddr_len = 6;
    g_nic->mac(n->hwaddr);
    n->mtu = 1500;
    n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET | NETIF_FLAG_MLD6;
    n->output = filtered_output;
    n->output_ip6 = filtered_output_ip6;
    n->linkoutput = link_output;
    netif_set_hostname(n, "nova-pc");
    return ERR_OK;
}

/* Returns the number of frames taken in */
static int poll_input(void)
{
    static UINT8 buf[2048];
    int got = 0;
    for (int budget = 32; budget > 0; budget--) {
        int n = g_nic->receive(buf, sizeof(buf));
        if (n <= 0) break;
        got++;
        g_in_octets += (UINT64)n;
        g_in_frames++;
        UINT64 t = rdtsc();                       /* arrival timing: entropy */
        TlsStirEntropy(&t, sizeof(t));
        struct pbuf *p = pbuf_alloc(PBUF_RAW, (u16_t)n, PBUF_POOL);
        if (!p) continue;
        pbuf_take(p, buf, (u16_t)n);
        if (g_netif.input(p, &g_netif) != ERR_OK) pbuf_free(p);
    }
    return got;
}

/* -----------------------------------------------------------------------
 * Operation pool
 * ----------------------------------------------------------------------- */
NetOp *net_op_alloc(NetOpKind kind)
{
    for (int i = 0; i < NET_OPS; i++) {
        NetOp *op = &g_ops[i];
        if (op->in_use) continue;
        memset(op, 0, sizeof(*op));
        op->in_use  = true;
        op->kind    = kind;
        op->state   = NET_PENDING;
        op->started = sched_ticks();
        return op;
    }
    return NULL;
}

void net_op_free(NetOp *op)
{
    kfree(op->data);
    op->data = NULL;
    op->in_use = false;
}

void net_op_fail(NetOp *op, const char *why)
{
    ksnprintf(op->error, sizeof(op->error), "%s", why);
    __atomic_store_n(&op->state, NET_FAILED, __ATOMIC_RELEASE);
}

void net_op_done(NetOp *op)
{
    __atomic_store_n(&op->state, NET_DONE, __ATOMIC_RELEASE);
}

/* -----------------------------------------------------------------------
 * Addresses
 * ----------------------------------------------------------------------- */
void net_addr_to_lwip(const NetIp *a, void *out)
{
    ip_addr_t *o = out;
    if (!a->v6) {
        UINT32 v; memcpy(&v, a->a, 4);
        ip_addr_set_ip4_u32(o, v);
        return;
    }
    UINT32 w[4]; memcpy(w, a->a, 16);
    IP_ADDR6(o, w[0], w[1], w[2], w[3]);
    ip6_addr_assign_zone(ip_2_ip6(o), IP6_UNKNOWN, &g_netif);
}

void net_addr_from_lwip(const void *in, NetIp *out)
{
    const ip_addr_t *a = in;
    memset(out, 0, sizeof(*out));
    if (IP_IS_V6(a)) {
        out->v6 = true;
        memcpy(out->a, ip_2_ip6(a)->addr, 16);
    } else {
        UINT32 v = ip4_addr_get_u32(ip_2_ip4(a));
        memcpy(out->a, &v, 4);
    }
}

void NetFormatAddr(const NetIp *ip, char *buf, int cap)
{
    if (!ip->v6) { UINT32 v; memcpy(&v, ip->a, 4); NetFormatIp(v, buf, cap); return; }
    ip6_addr_t a;
    memcpy(a.addr, ip->a, 16);
    ip6_addr_clear_zone(&a);
    if (!ip6addr_ntoa_r(&a, buf, cap) && cap) buf[0] = '\0';
    for (char *p = buf; *p; p++)                  /* (lowercase, as Windows writes them) */
        if (*p >= 'A' && *p <= 'F') *p = (char)(*p - 'A' + 'a');
}

bool NetParseAddr(const char *s, NetIp *ip)
{
    memset(ip, 0, sizeof(*ip));
    UINT32 v4;
    if (NetParseIp(s, &v4)) { memcpy(ip->a, &v4, 4); return true; }
    ip6_addr_t a;
    if (!strchr(s, ':') || !ip6addr_aton(s, &a)) return false;
    ip->v6 = true;
    memcpy(ip->a, a.addr, 16);
    return true;
}

static bool has_global_ip6(void)
{
    for (int i = 1; i < LWIP_IPV6_NUM_ADDRESSES; i++)
        if (ip6_addr_isvalid(netif_ip6_addr_state(&g_netif, i)) &&
            !ip6_addr_islinklocal(netif_ip6_addr(&g_netif, i)))
            return true;
    return false;
}

bool NetHasIp6(void)
{
    net_lock();
    bool r = g_up && has_global_ip6();
    net_unlock();
    return r;
}

/* -----------------------------------------------------------------------
 * DNS
 * ----------------------------------------------------------------------- */
static void set_result(NetOp *op, const ip_addr_t *addr)
{
    net_addr_from_lwip(addr, &op->addr);
    op->ip = op->addr.v6 ? 0 : ip4_addr_get_u32(ip_2_ip4(addr));
}

static void dns_found(const char *name, const ip_addr_t *addr, void *arg)
{
    (void)name;
    NetOp *op = arg;
    if (op->released) { net_op_free(op); return; }
    if (addr) { set_result(op, addr); net_op_done(op); }
    else      net_op_fail(op, "Host not found");
}

NetOp *NetResolveEx(const char *host, int family)
{
    net_lock();
    NetOp *op = net_op_alloc(NETOP_DNS);
    if (!op) { net_unlock(); return NULL; }
    if (!g_up)      { net_op_fail(op, "Network is not available"); net_unlock(); return op; }
    NetIp lit;                                    /* an address literal: no lookup */
    if (NetParseAddr(host, &lit)) {
        if ((family == 4 && lit.v6) || (family == 6 && !lit.v6)) net_op_fail(op, "Wrong address family");
        else { op->addr = lit; if (!lit.v6) memcpy(&op->ip, lit.a, 4); net_op_done(op); }
        net_unlock();
        return op;
    }
    u8_t type = family == 4 ? LWIP_DNS_ADDRTYPE_IPV4 : family == 6 ? LWIP_DNS_ADDRTYPE_IPV6
              : has_global_ip6() ? LWIP_DNS_ADDRTYPE_IPV6_IPV4 : LWIP_DNS_ADDRTYPE_IPV4_IPV6;
    ip_addr_t addr;
    err_t e = dns_gethostbyname_addrtype(host, &addr, dns_found, op, type);
    if (e == ERR_OK)               { set_result(op, &addr); net_op_done(op); }
    else if (e != ERR_INPROGRESS)  net_op_fail(op, e == ERR_ARG ? "Invalid host name" : "DNS lookup failed");
    net_unlock();
    return op;
}

NetOp *NetResolve(const char *host) { return NetResolveEx(host, 0); }

/* -----------------------------------------------------------------------
 * Ping (ICMP echo over a raw PCB)
 * ----------------------------------------------------------------------- */
static UINT16 next_echo_sequence(void)
{
    static UINT16 previous;
    for (;;) {
        UINT16 seq = ++previous;
        bool used = false;
        for (int i = 0; i < NET_OPS && !used; i++)
            used = g_ops[i].in_use && g_ops[i].kind == NETOP_PING && g_ops[i].seq == seq;
        if (!used) return seq;
    }
}

static u8_t echo_received(struct pbuf *p, const ip_addr_t *address, u16_t offset, u8_t type, int ttl)
{
    struct icmp_echo_hdr header;
    if (pbuf_copy_partial(p, &header, sizeof(header), offset) != sizeof(header) ||
        header.type != type || header.code || header.id != lwip_htons(PING_ID)) return 0;
    NetIp from;
    net_addr_from_lwip(address, &from);
    UINT16 seq = lwip_ntohs(header.seqno);
    offset += sizeof(header);
    for (int i = 0; i < NET_OPS; i++) {
        NetOp *op = &g_ops[i];
        if (!op->in_use || op->kind != NETOP_PING || op->state != NET_PENDING || op->seq != seq ||
            op->addr.v6 != from.v6 || memcmp(op->addr.a, from.a, from.v6 ? 16 : 4) ||
            p->tot_len != offset + op->len) continue;

        if (op->data && pbuf_copy_partial(p, op->data, (u16_t)op->len, offset) != op->len) return 0;
        op->rtt_ms = (int)((sched_ticks() - op->started) * 10);
        op->ttl = ttl;
        net_op_done(op);
        net_wake();
        pbuf_free(p);
        return 1;
    }
    return 0;
}

static u8_t ping_recv(void *arg, struct raw_pcb *pcb, struct pbuf *p, const ip_addr_t *address)
{
    (void)arg; (void)pcb;
    if (p->len < IP_HLEN) return 0;
    struct ip_hdr *ip = p->payload;
    return echo_received(p, address, IPH_HL_BYTES(ip), ICMP_ER, IPH_TTL(ip));
}

static u8_t ping6_recv(void *arg, struct raw_pcb *pcb, struct pbuf *p, const ip_addr_t *address)
{
    (void)arg; (void)pcb;
    if (p->len < IP6_HLEN) return 0;
    return echo_received(p, address, (u16_t)ip_current_header_tot_len(), ICMP6_TYPE_EREP,
                         IP6H_HOPLIM((struct ip6_hdr *)p->payload));
}

/* One echo engine serves the legacy developer console and the native
 * ICMP APIs. Wire sequence values are shared by all requests. */
static NetOp *send_echo(const NetIp *ip, const UINT8 *payload, UINT32 size, UINT32 timeout_ms,
                        UINT8 ttl, UINT8 tos, bool return_payload)
{
    net_lock();
    NetOp *op = net_op_alloc(NETOP_PING);
    if (!op) { net_unlock(); return NULL; }
    op->addr = *ip;
    if (!ip->v6) memcpy(&op->ip, ip->a, 4);
    op->seq = next_echo_sequence();
    op->len = size;
    struct raw_pcb *pcb = ip->v6 ? g_ping6_pcb : g_ping_pcb;
    if (!g_up || !pcb) { net_op_fail(op, "Network is not available"); net_unlock(); return op; }

    struct pbuf *packet = pbuf_alloc(PBUF_IP, (u16_t)(sizeof(struct icmp_echo_hdr) + size), PBUF_RAM);
    if (return_payload && size) op->data = kmalloc(size);
    if (!packet || (return_payload && size && !op->data)) {
        if (packet) pbuf_free(packet);
        net_op_fail(op, "Out of memory");
        net_unlock();
        return op;
    }

    struct icmp_echo_hdr *header = packet->payload;
    header->type = ip->v6 ? ICMP6_TYPE_EREQ : ICMP_ECHO;
    header->code = 0;
    header->id = lwip_htons(PING_ID);
    header->seqno = lwip_htons(op->seq);
    header->chksum = 0;
    if (size) memcpy(header + 1, payload, size);
    if (!ip->v6) header->chksum = inet_chksum(header, packet->len);

    ip_addr_t dst;
    net_addr_to_lwip(ip, &dst);
    op->started = sched_ticks();
    op->deadline = op->started + (timeout_ms + 9) / 10;
    u8_t previous_ttl = pcb->ttl, previous_tos = pcb->tos;
    if (ttl) pcb->ttl = ttl;
    pcb->tos = tos;
    if (raw_sendto(pcb, packet, &dst) != ERR_OK) net_op_fail(op, "Send failed");
    pcb->ttl = previous_ttl;
    pcb->tos = previous_tos;
    pbuf_free(packet);
    net_unlock();
    return op;
}

NetOp *NetPingAddr(const NetIp *ip, UINT16 seq)
{
    (void)seq;  /* wire values are allocated by the kernel for every client */
    static const UINT8 data[] = "abcdefghijklmnopqrstuvwabcdefghi";
    return send_echo(ip, data, sizeof(data) - 1, PING_TIMEOUT * 10, 0, 0, false);
}

void NetRelease(NetOp *op)
{
    if (!op) return;
    net_lock();
    if (op->state == NET_PENDING && op->kind == NETOP_DNS) {
        op->released = true;                      /* dns_found frees it */
    } else {
        if (op->kind == NETOP_HTTP) http_release(op);
        net_op_free(op);
    }
    net_unlock();
}

/* -----------------------------------------------------------------------
 * Trusted roots (tls.c; the store is shared with connections, so lock)
 * ----------------------------------------------------------------------- */
int NetRootCount(int *imported)
{
    net_lock();
    int n = TlsRootCount();
    if (imported) *imported = TlsUserRootCount();
    net_unlock();
    return n;
}

bool NetRootName(int i, char *buf, int cap, bool *imported)
{
    net_lock();
    bool ok = TlsRootName(i, buf, cap, imported);
    net_unlock();
    return ok;
}

/* -----------------------------------------------------------------------
 * Certificates kept across restarts, in the registry
 *
 * Imported roots are where Windows keeps the machine's: HKLM\SOFTWARE\
 * Microsoft\SystemCertificates\ROOT\Certificates\<SHA-1 thumbprint>,
 * value Blob in Windows' serialized form (one CERT_CERT_PROP_ID property:
 * the certificate's DER).  The personal store's certificates and private
 * keys are under HKLM\SECURITY\NovaOS\Personal\<00..07, in import
 * order>, values Certificates (the chain's DER, the certificate first) and
 * Key (the private key's DER): HKLM\SECURITY is a key no program may open
 * (um_registry.c), as on Windows, where only SYSTEM may.  certutil
 * -delstore takes a root's key away, and writes the personal store's keys
 * again without the certificate removed (00 onwards, as the restore reads
 * them).
 * ----------------------------------------------------------------------- */
#define ROOTS_KEY      "Machine\\SOFTWARE\\Microsoft\\SystemCertificates\\ROOT\\Certificates"
#define PERSONAL_KEY   "Machine\\SECURITY\\NovaOS\\Personal"
#define CERT_PROP_DER  0x20u                /* CERT_CERT_PROP_ID */
#define CERT_ROOM      16384u               /* (a chain and its key, or one root's blob) */

static void put32(UINT8 *p, UINT32 v) { p[0] = (UINT8)v; p[1] = (UINT8)(v >> 8); p[2] = (UINT8)(v >> 16); p[3] = (UINT8)(v >> 24); }
static UINT32 get32(const UINT8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (UINT32)p[3] << 24; }

static void save_root(const UINT8 *der, UINT32 len)
{
    UINT8 h[20];
    mbedtls_sha1(der, len, h);
    char path[sizeof(ROOTS_KEY) + 48];
    int o = ksnprintf(path, sizeof(path), "%s\\", ROOTS_KEY);
    for (int i = 0; i < 20; i++) o += ksnprintf(path + o, sizeof(path) - o, "%02X", h[i]);
    UINT8 *blob = kmalloc(len + 12);
    if (!blob) return;
    put32(blob, CERT_PROP_DER);
    put32(blob + 4, 1);
    put32(blob + 8, len);
    memcpy(blob + 12, der, len);
    um_registry_set_bin(path, "Blob", blob, len + 12);
    kfree(blob);
}

int NetImportRoots(const void *data, UINT32 len, char *err, int err_cap)
{
    net_lock();
    int first = TlsRootCount(), n = TlsImportRoots(data, len, err, err_cap);
    net_unlock();
    /* (the new ones are at the end; roots are never removed, so their DER stays put) */
    for (int i = first; i < first + n; i++) {
        const UINT8 *der;
        UINT32 dl;
        net_lock();
        bool ok = TlsRootCert(i, &der, &dl);
        net_unlock();
        if (ok) save_root(der, dl);
    }
    return n;
}

/* The personal store's certificates and keys into the registry again, in
 * order (00 onwards): false if one could not be written */
static bool save_personal(void)
{
    UINT8 *buf = kmalloc(CERT_ROOM);
    if (!buf) return false;
    um_registry_delete_tree(PERSONAL_KEY);
    bool all = true;
    net_lock();
    int slots = TlsPersonalSlots();
    net_unlock();
    for (int i = 0, k = 0; i < slots; i++) {
        UINT32 cl = 0, kl = 0;
        net_lock();
        bool live = TlsPersonalName(i, NULL, 0, NULL, 0), ok = live && TlsPersonalExport(i, buf, CERT_ROOM, &cl, &kl);
        net_unlock();
        if (!live) continue;
        if (!ok) { all = false; continue; }
        char path[sizeof(PERSONAL_KEY) + 8];
        ksnprintf(path, sizeof(path), "%s\\%02d", PERSONAL_KEY, k++);
        um_registry_set_bin(path, "Certificates", buf, cl);
        um_registry_set_bin(path, "Key", buf + cl, kl);
    }
    memset(buf, 0, CERT_ROOM);
    kfree(buf);
    return all;
}

int NetImportPfx(const void *data, UINT32 len, const char *password, char *name, int name_cap, char *err,
                 int err_cap)
{
    net_lock();
    int n = TlsImportPfx(data, len, password, name, name_cap, err, err_cap);
    net_unlock();
    if (n && !save_personal())
        kprintf("[TLS] The certificate \"%s\" could not be saved: it lasts until NovaOS restarts\n", name_cap ? name : "?");
    return n;
}

/* Does certutil's @id (a certificate's name, or its SHA-1 thumbprint in
 * hex, spaces and colons allowed) name the certificate @der, called @cn? */
static bool cert_is(const char *id, const char *cn, const UINT8 *der, UINT32 len)
{
    bool same = true;
    for (UINT32 i = 0; same; i++) {
        char x = id[i], y = cn[i];
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        same = x == y;
        if (!x) break;
    }
    if (same && cn[0]) return true;
    UINT8 h[20];
    mbedtls_sha1(der, len, h);
    int n = 0;
    for (const char *s = id; *s; s++) {
        if (*s == ' ' || *s == ':') continue;
        int v = *s >= '0' && *s <= '9' ? *s - '0' : *s >= 'a' && *s <= 'f' ? *s - 'a' + 10 :
                *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : -1;
        if (v < 0 || n >= 40 || v != ((h[n / 2] >> (n & 1 ? 0 : 4)) & 15)) return false;
        n++;
    }
    return n == 40;
}

int NetDeleteRoots(const char *id, char *name, int name_cap, char *err, int err_cap)
{
    int removed = 0, builtin = 0;
    if (name_cap) name[0] = '\0';
    err[0] = '\0';
    net_lock();
    int n = TlsRootCount(), first = n - TlsUserRootCount();
    net_unlock();
    for (int i = n - 1; i >= 0; i--) {                       /* (from the end: removing renumbers the rest) */
        char cn[72];
        const UINT8 *der;
        UINT32 dl;
        bool imported = false;
        net_lock();
        bool hit = TlsRootName(i, cn, sizeof(cn), &imported) && TlsRootCert(i, &der, &dl) && cert_is(id, cn, der, dl);
        UINT8 h[20];
        if (hit) mbedtls_sha1(der, dl, h);
        bool gone = hit && i >= first && TlsRemoveRoot(i);
        net_unlock();
        if (hit && i < first) builtin++;
        if (!gone) continue;
        removed++;
        if (name_cap) ksnprintf(name, name_cap, "%s", cn);
        char path[sizeof(ROOTS_KEY) + 48];
        int o = ksnprintf(path, sizeof(path), "%s\\", ROOTS_KEY);
        for (int k = 0; k < 20; k++) o += ksnprintf(path + o, sizeof(path) - o, "%02X", h[k]);
        um_registry_delete_tree(path);
    }
    if (!removed)
        ksnprintf(err, err_cap, "%s", builtin ? "A built-in root (from the Mozilla CA list) cannot be removed"
                                              : "Cannot find object or property.");
    return removed;
}

int NetDeletePersonal(const char *id, char *name, int name_cap, char *err, int err_cap)
{
    int removed = 0;
    if (name_cap) name[0] = '\0';
    err[0] = '\0';
    net_lock();
    int slots = TlsPersonalSlots();
    net_unlock();
    for (int i = 0; i < slots; i++) {
        char cn[64];
        const UINT8 *der;
        UINT32 dl;
        net_lock();
        bool gone = TlsPersonalName(i, cn, sizeof(cn), NULL, 0) && TlsPersonalCert(i, &der, &dl) &&
                    cert_is(id, cn, der, dl) && TlsPersonalRemove(i);
        net_unlock();
        if (!gone) continue;
        removed++;
        if (name_cap) ksnprintf(name, name_cap, "%s", cn);
    }
    if (!removed) ksnprintf(err, err_cap, "Cannot find object or property.");
    else if (!save_personal()) kprintf("[TLS] The personal store could not be saved again\n");
    return removed;
}

int NetPersonalSlots(void)
{
    net_lock();
    int n = TlsPersonalSlots();
    net_unlock();
    return n;
}

void NetRestoreCertificates(void)
{
    UINT8 *buf = kmalloc(CERT_ROOM);
    if (!buf) return;
    int roots = 0, mine = 0;
    UINT16 w[64];
    for (UINT32 k = 0; ; k++) {                              /* the roots */
        int wl = um_registry_enum_key(ROOTS_KEY, k, w, 63, NULL);
        if (wl <= 0) break;
        char path[sizeof(ROOTS_KEY) + 72];
        int o = ksnprintf(path, sizeof(path), "%s\\", ROOTS_KEY);
        for (int c = 0; c < wl && o < (int)sizeof(path) - 1; c++) path[o++] = w[c] < 0x80 ? (char)w[c] : '?';
        path[o] = '\0';
        int bl = um_registry_get_bin(path, "Blob", buf, CERT_ROOM);
        for (int p = 0; bl > 0 && p + 12 <= bl; ) {        /* (its properties: id, 1, length, data) */
            UINT32 id = get32(buf + p), pl = get32(buf + p + 8);
            if (pl > (UINT32)bl - p - 12) break;
            char err[80];
            if (id == CERT_PROP_DER) {
                net_lock();
                roots += TlsImportRoots(buf + p + 12, pl, err, sizeof(err));
                net_unlock();
                break;
            }
            p += 12 + (int)pl;
        }
    }
    for (int i = 0; i < 8; i++) {                            /* the personal store, in import order */
        char path[sizeof(PERSONAL_KEY) + 8], name[64], err[80];
        ksnprintf(path, sizeof(path), "%s\\%02d", PERSONAL_KEY, i);
        int cl = um_registry_get_bin(path, "Certificates", buf, CERT_ROOM / 2);
        int kl = cl > 0 ? um_registry_get_bin(path, "Key", buf + cl, CERT_ROOM - cl) : -1;
        if (cl <= 0) break;
        net_lock();
        int ok = kl > 0 && TlsPersonalAdd(buf, (UINT32)cl, buf + cl, (UINT32)kl, name, sizeof(name), err, sizeof(err));
        net_unlock();
        if (ok) mine++;
        else kprintf("[TLS] Personal certificate %d not restored: %s\n", i, kl > 0 ? err : "its key is missing");
    }
    memset(buf, 0, CERT_ROOM);
    kfree(buf);
    if (roots || mine)
        kprintf("[TLS] Restored %d imported root%s and %d personal certificate%s from the registry\n",
                roots, roots == 1 ? "" : "s", mine, mine == 1 ? "" : "s");
}

int NetPersonalCount(void)
{
    net_lock();
    int n = TlsPersonalCount();
    net_unlock();
    return n;
}

bool NetPersonalName(int i, char *name, int name_cap, char *issuer, int issuer_cap)
{
    net_lock();
    bool ok = TlsPersonalName(i, name, name_cap, issuer, issuer_cap);
    net_unlock();
    return ok;
}

int NetPersonalFind(const char *user)
{
    net_lock();
    int i = TlsPersonalFind(user);
    net_unlock();
    return i;
}

/* -----------------------------------------------------------------------
 * Status helpers
 * ----------------------------------------------------------------------- */
void NetFormatIp(UINT32 ip_be, char *buf, int cap)
{
    ip4_addr_t a;
    ip4_addr_set_u32(&a, ip_be);
    if (!ip4addr_ntoa_r(&a, buf, cap) && cap) buf[0] = '\0';
}

bool NetParseIp(const char *s, UINT32 *ip_be)
{
    ip4_addr_t a;
    if (!ip4addr_aton(s, &a)) return false;
    *ip_be = ip4_addr_get_u32(&a);
    return true;
}

bool NetAvailable(void) { return g_up; }
bool net_up(void)       { return g_up; }

bool NetGatewayMac(UINT8 mac[6])
{
    bool ok = false;
    net_lock();
    const ip4_addr_t *gw = netif_ip4_gw(&g_netif);
    struct eth_addr *eth = NULL;
    const ip4_addr_t *ip = NULL;
    if (gw && !ip4_addr_isany(gw) && etharp_find_addr(&g_netif, gw, &eth, &ip) >= 0 && eth) {
        memcpy(mac, eth->addr, 6);
        ok = true;
    } else if (gw && !ip4_addr_isany(gw) && netif_is_link_up(&g_netif)) {
        etharp_request(&g_netif, gw);           /* (not asked yet: the next call finds it) */
    }
    net_unlock();
    return ok;
}

void NetGetStatus(NetStatus *st)
{
    memset(st, 0, sizeof(*st));
    st->present = g_nic->present();
    st->adapter = g_nic->name();
    if (!st->present) return;
    net_lock();
    st->in_octets = g_in_octets;
    st->out_octets = g_out_octets;
    st->in_frames = g_in_frames;
    st->out_frames = g_out_frames;
    g_nic->mac(st->mac);
    st->link = g_link;
    st->configured = g_up && (g_cfg.manual_ip ? g_link : dhcp_supplied_address(&g_netif));
    st->manual_ip  = g_cfg.manual_ip;
    st->manual_dns = g_cfg.manual_dns;
    st->ip   = ip4_addr_get_u32(netif_ip4_addr(&g_netif));
    st->mask = ip4_addr_get_u32(netif_ip4_netmask(&g_netif));
    st->gw   = ip4_addr_get_u32(netif_ip4_gw(&g_netif));
    for (int i = 0; i < 2; i++) {
        const ip_addr_t *d = dns_getserver((u8_t)i);
        st->dns[i] = IP_IS_V4(d) ? ip4_addr_get_u32(ip_2_ip4(d)) : 0;
    }
    for (int i = 0; i < 3 && i < DNS_MAX_SERVERS; i++)
        if (!ip_addr_isany(dns_getserver((u8_t)i))) net_addr_from_lwip(dns_getserver((u8_t)i), &st->dns_all[i]);
    st->if_index = netif_get_index(&g_netif);
    for (int i = 0; i < LWIP_IPV6_NUM_ADDRESSES && st->ip6_count < NET_IP6_MAX; i++) {
        u8_t state = netif_ip6_addr_state(&g_netif, i);
        if (!ip6_addr_isvalid(state) && !ip6_addr_istentative(state)) continue;
        int k = st->ip6_count++;
        memcpy(st->ip6[k], netif_ip6_addr(&g_netif, i)->addr, 16);
        st->ip6_preferred[k] = ip6_addr_ispreferred(state);
        st->ip6_dhcp[k] = dhcp6_owns_address(&g_netif, (s8_t)i);
        bool fixed = netif_ip6_addr_isstatic(&g_netif, i);           /* (the link-local one) */
        st->ip6_valid[k] = fixed ? 0xFFFFFFFFu : netif_ip6_addr_valid_life(&g_netif, i);
        st->ip6_pref[k]  = fixed ? 0xFFFFFFFFu : netif_ip6_addr_pref_life(&g_netif, i);
    }
    const struct dhcp6 *d6 = netif_dhcp6_data(&g_netif);
    if (d6 && d6->stateful) {
        st->dhcp6 = dhcp6_bound(d6);
        st->dhcp6_iaid = d6->iaid;
        st->dhcp6_duid_len = d6->duid_len;
        memcpy(st->dhcp6_duid, d6->duid, sizeof(st->dhcp6_duid));
        if (st->dhcp6) {
            memcpy(st->dhcp6_server, d6->server_addr.addr, 16);
            st->dhcp6_t1 = d6->t1;
            st->dhcp6_t2 = d6->t2;
            st->dhcp6_valid = d6->valid_life;
            st->dhcp6_age = d6->lease_ticks / (1000 / DHCP6_TIMER_MSECS);
            strncpy(st->dns_suffix, d6->domains, sizeof(st->dns_suffix) - 1);
        }
    }
    net_unlock();
}

static void keep_manual_dns(void);

/* -----------------------------------------------------------------------
 * Stateful DHCPv6 (lwIP's dhcp6.c, RFC 8415): what happens to the lease
 * goes in the log; ipconfig /release6 and /renew6, and a Release before
 * the machine shuts down or restarts
 * ----------------------------------------------------------------------- */
static void dhcp6_announce(void)                     /* (lock held) */
{
    static UINT16 seen[6];
    const struct dhcp6 *d = netif_dhcp6_data(&g_netif);
    if (!d) return;
    UINT16 now[6] = { d->binds, d->renews, d->rebinds, d->releases, d->declines, d->expiries };
    if (!memcmp(now, seen, sizeof(now))) return;
    char a[48] = "", sv[48] = "", dns[48] = "none";
    NetIp x = { .v6 = true };
    memcpy(x.a, d->addr.addr, 16);
    NetFormatAddr(&x, a, sizeof(a));
    memcpy(x.a, d->server_addr.addr, 16);
    NetFormatAddr(&x, sv, sizeof(sv));
    if (d->dns_count) { memcpy(x.a, d->dns[0].addr, 16); NetFormatAddr(&x, dns, sizeof(dns)); }
    if (now[0] != seen[0])
        kprintf("[NET] DHCPv6: address %s from server %s (T1 %u s, T2 %u s, valid %u s), DNS %s, search list %s\n",
                a, sv, (unsigned)d->t1, (unsigned)d->t2, (unsigned)d->valid_life, dns, d->domains[0] ? d->domains : "none");
    if (now[1] != seen[1]) kprintf("[NET] DHCPv6: lease on %s renewed (valid %u s)\n", a, (unsigned)d->valid_life);
    if (now[2] != seen[2]) kprintf("[NET] DHCPv6: lease on %s rebound by server %s (valid %u s)\n", a, sv, (unsigned)d->valid_life);
    if (now[3] != seen[3]) kprintf("[NET] DHCPv6: release confirmed by server %s\n", sv);
    if (now[4] != seen[4]) kprintf("[NET] DHCPv6: declined an address another machine uses\n");
    if (now[5] != seen[5]) kprintf("[NET] DHCPv6: lease ended; soliciting again\n");
    memcpy(seen, now, sizeof(now));
}

/* Wait (unlocked) up to @ms for @done; with the lock held when it returns */
static bool dhcp6_wait(bool (*done)(const struct dhcp6 *d, UINT32 arg), UINT32 arg, UINT32 ms)
{
    UINT64 end = sched_ticks() + ms / 10;
    for (;;) {
        const struct dhcp6 *d = netif_dhcp6_data(&g_netif);
        if (!d || done(d, arg)) return d != NULL;
        if (sched_ticks() >= end) return false;
        net_unlock();
        net_wake();
        sched_sleep_until(NULL, sched_ticks() + 2);
        net_lock();
    }
}

static bool released(const struct dhcp6 *d, UINT32 before) { return d->state != DHCP6_STATE_RELEASE || d->releases != before; }
static bool leased(const struct dhcp6 *d, UINT32 events)
{
    return dhcp6_bound(d) && d->state == DHCP6_STATE_BOUND && (UINT32)(d->binds + d->renews + d->rebinds) != events;
}

int NetDhcp6Release(void)
{
    if (!g_up) return -1;
    net_lock();
    const struct dhcp6 *d = netif_dhcp6_data(&g_netif);
    bool had = d && dhcp6_bound(d);
    UINT32 before = d ? d->releases : 0;
    dhcp6_release(&g_netif);
    bool reply = had && dhcp6_wait(released, before, 2000);
    d = netif_dhcp6_data(&g_netif);
    int r = !had ? -1 : (reply && d && d->releases != before) ? 1 : 0;
    dhcp6_announce();
    net_unlock();
    return r;
}

bool NetDhcp6Renew(void)
{
    if (!g_up) return false;
    net_lock();
    const struct dhcp6 *d = netif_dhcp6_data(&g_netif);
    UINT32 events = d ? (UINT32)(d->binds + d->renews + d->rebinds) : 0;
    dhcp6_renew(&g_netif);
    bool ok = dhcp6_wait(leased, events, 10000);
    dhcp6_announce();
    net_unlock();
    return ok;
}

void NetShutdown(void)
{
    if (NetDhcp6Release() == 0) kprintf("[NET] DHCPv6: released the lease (no answer from the server)\n");
}

/* -----------------------------------------------------------------------
 * Net thread
 * ----------------------------------------------------------------------- */
static void check_timeouts(void)
{
    UINT64 now = sched_ticks();
    for (int i = 0; i < NET_OPS; i++) {
        NetOp *op = &g_ops[i];
        if (!op->in_use || op->state != NET_PENDING) continue;
        if (op->kind == NETOP_PING && now >= op->deadline)
            net_op_fail(op, "Request timed out");
    }
}

#define NET_POLL_100NS 10000                /* 1 ms: a program waits for data */
#define NET_BUSY_100NS 2000                 /* 0.2 ms: busy, programs waiting for the CPU */

static bool g_announced;            /* the lease was logged (again for a new adapter's) */

static void net_thread(void *arg)
{
    (void)arg;
    for (;;) {
        net_lock();
        bool link = g_nic->link_up();
        if (link != g_link) {
            g_link = link;
            kprintf("[NET] %s: link %s\n", g_nic->name(), link ? "up" : "down");
            if (link) netif_set_link_up(&g_netif); else netif_set_link_down(&g_netif);
            dhcp6_link_changed(&g_netif, link);           /* (link down: the DHCPv6 lease goes) */
        }
        bool got = poll_input() > 0;
        struct netif *nf;
        NETIF_FOREACH(nf) got |= nf->loop_first != NULL;    /* to 127.0.0.1, ::1 or ourselves */
        netif_poll_all();
        bool busy = got;
        for (int i = 0; i < NET_OPS && !busy; i++) busy = g_ops[i].in_use;
        sys_check_timeouts();
        check_timeouts();
        http_poll();
        if (!g_announced && dhcp_supplied_address(&g_netif)) {
            char ip[16], gw[16], dns[16];
            NetFormatIp(ip4_addr_get_u32(netif_ip4_addr(&g_netif)), ip, sizeof(ip));
            NetFormatIp(ip4_addr_get_u32(netif_ip4_gw(&g_netif)), gw, sizeof(gw));
            NetFormatIp(ip4_addr_get_u32(ip_2_ip4(dns_getserver(0))), dns, sizeof(dns));
            kprintf("[NET] DHCP: address %s, gateway %s, DNS %s\n", ip, gw, dns);
            g_announced = true;
            BootLogRequest();
        }
        for (int i = 1; i < LWIP_IPV6_NUM_ADDRESSES; i++) {     /* SLAAC addresses, once each */
            static UINT8 told[LWIP_IPV6_NUM_ADDRESSES][16];
            const ip6_addr_t *a = netif_ip6_addr(&g_netif, i);
            if (!ip6_addr_ispreferred(netif_ip6_addr_state(&g_netif, i)) || !memcmp(told[i], a->addr, 16)) continue;
            memcpy(told[i], a->addr, 16);
            char buf[48], dns[48] = "none";
            NetIp x; ip_addr_t ia; ip_addr_copy_from_ip6(ia, *a);
            net_addr_from_lwip(&ia, &x);
            NetFormatAddr(&x, buf, sizeof(buf));
            for (int k = 0; k < DNS_MAX_SERVERS; k++)
                if (IP_IS_V6(dns_getserver((u8_t)k)) && !ip_addr_isany(dns_getserver((u8_t)k))) {
                    net_addr_from_lwip(dns_getserver((u8_t)k), &x);
                    NetFormatAddr(&x, dns, sizeof(dns));
                    break;
                }
            if (dhcp6_owns_address(&g_netif, (s8_t)i)) continue;   /* (said below) */
            kprintf("[NET] IPv6: address %s (from a router advertisement), DNS %s\n", buf, dns);
        }
        dhcp6_announce();
        keep_manual_dns();
        net_unlock();
        if (busy) net_wake();               /* data, connections or operations moved on */
        /* Nothing arriving, no operation under way and nobody waiting for
         * the network: poll again at the next tick instead of keeping a CPU
         * busy.  (The adapter is polled, so replies to a waiting program
         * are picked up only as fast as this loop comes round.)  A program
         * waiting: poll every millisecond, not round and round giving way.
         * Busy: go round again at once, unless programs are waiting for
         * this CPU; then let them have it briefly (above programs, a yield
         * would hand it to one for its whole time slice, and a timed
         * wake-up preempts it). */
        if (busy && sched_yield_goes_lower()) sched_sleep_until_tsc(NULL, sched_tsc_after(NET_BUSY_100NS));
        else if (busy) sched_yield();
        else if (g_netq.sleepers) sched_sleep_until_tsc(NULL, sched_tsc_after(NET_POLL_100NS));
        else sched_sleep_tick();
    }
}

/* The adapter changes under the stack (called with the lock held): the
 * address goes, the link is looked at afresh, and DHCP asks again */
static void adapter_changed(void)
{
    g_announced = false;
    dhcp_release_and_stop(&g_netif);
    dhcp6_link_changed(&g_netif, 0);
    ip4_addr_t zero;
    ip4_addr_set_zero(&zero);
    netif_set_addr(&g_netif, &zero, &zero, &zero);
    g_nic->mac(g_netif.hwaddr);
    g_link = false;
    netif_set_link_down(&g_netif);
    if (g_nic != &g_none && !g_cfg.manual_ip) {
        err_t status = dhcp_start(&g_netif);
        if (status == ERR_OK) kprintf("[NET] %s: DHCP waiting for link\n", g_nic->name());
        else kprintf("[NET] %s: DHCP could not start (%d)\n", g_nic->name(), status);
    }
}

/* The built-in virtio driver steps aside for a Windows driver installed on
 * its device (PciSetAside, from kernel/nt/pnp.c) */
static bool virtio_set_aside(void)
{
    net_lock();
    if (g_nic == &g_virtio) {
        g_nic = &g_none;
        adapter_changed();
    }
    if (g_prev_nic == &g_virtio) g_prev_nic = &g_none;
    net_unlock();
    VirtioNetStop();
    return true;
}

void NetAttach(const NetAdapter *a)
{
    net_lock();
    if (g_ext != a) {
        g_prev_nic = g_nic;
        g_prev_ext = g_ext;
    }
    g_ext = a;
    g_nic = &g_external;
    UINT8 mac[6];
    a->mac(mac);
    kprintf("[NET] Adapter: %s, MAC %02x:%02x:%02x:%02x:%02x:%02x\n", a->name(), mac[0], mac[1], mac[2], mac[3],
            mac[4], mac[5]);
    adapter_changed();
    net_unlock();
}

void NetDetach(const NetAdapter *a)
{
    net_lock();
    if (g_ext == a) {
        const char *gone = a->name();
        g_ext = g_prev_ext;
        g_nic = g_prev_nic && (g_prev_nic != &g_external || g_prev_ext) ? g_prev_nic : &g_none;
        g_prev_nic = &g_none;
        g_prev_ext = NULL;
        adapter_changed();
        if (g_nic == &g_none) kprintf("[NET] Adapter %s gone: loopback only\n", gone);
        else kprintf("[NET] Adapter %s gone: back to %s\n", gone, g_nic->name());
    } else if (g_prev_ext == a) {               /* (the one a later NetAttach replaced) */
        g_prev_ext = NULL;
        if (g_prev_nic == &g_external) g_prev_nic = &g_none;
    }
    net_unlock();
}

bool NetInitialize(void)
{
    TlsInit();                          /* (root store works without a NIC) */
    if (E1000Init()) g_nic = &g_e1000;
    else if (VirtioNetInit()) {
        g_nic = &g_virtio;
        PciAllowSetAside(VirtioNetPci(), virtio_set_aside);
    } else if ((g_ext = NetvscAdapter())) g_nic = &g_external;   /* Hyper-V's (VmbusInit found it) */
    else g_nic = &g_none;                /* loopback only */

    UINT8 mac[6];
    g_nic->mac(mac);
    TlsStirEntropy(mac, sizeof(mac));
    lwip_init();
    if (!netif_add_noaddr(&g_netif, NULL, netif_setup, netif_input)) {
        kprintf("[NET] netif_add failed\n");
        return false;
    }
    netif_set_default(&g_netif);
    netif_set_up(&g_netif);
    g_link = g_nic->link_up();
    if (g_link) netif_set_link_up(&g_netif);

    g_ping_pcb = raw_new_ip_type(IPADDR_TYPE_V4, IP_PROTO_ICMP);
    if (g_ping_pcb) raw_recv(g_ping_pcb, ping_recv, NULL);
    g_ping6_pcb = raw_new_ip_type(IPADDR_TYPE_V6, IP6_NEXTH_ICMP6);
    if (g_ping6_pcb) {
        g_ping6_pcb->chksum_reqd = 1;               /* (ICMPv6's covers a pseudo-header) */
        g_ping6_pcb->chksum_offset = 2;
        raw_recv(g_ping6_pcb, ping6_recv, NULL);
    }

    /* IPv6: a link-local address now, global ones from router
     * advertisements (SLAAC), DNS servers from their RDNSS option; and
     * DHCPv6: an address (IA_NA), DNS servers and the search list from a
     * server when an RA has the M flag (stateful), only the DNS servers
     * when it has just the O flag (stateless) */
    netif_create_ip6_linklocal_address(&g_netif, 1);
    netif_set_ip6_autoconfig_enabled(&g_netif, 1);
    if (dhcp6_enable_stateful(&g_netif) != ERR_OK)
        kprintf("[NET] DHCPv6 could not start\n");

    if (g_nic != &g_none && dhcp_start(&g_netif) != ERR_OK) kprintf("[NET] DHCP could not start\n");
    g_up = true;

    sched_create_pinned_thread("net", net_thread, NULL, PRIO_DEVICE_IO, NET_STACK);   /* (above programs; it polls on the tick: CPU 0) */
    if (g_nic == &g_none) kprintf("[NET] lwIP %s ready; no network adapter, loopback only\n", LWIP_VERSION_STRING);
    else kprintf("[NET] lwIP %s ready; requesting an address via DHCP\n", LWIP_VERSION_STRING);
    return true;
}

/* After S3: set the adapter up again */
void NetResume(void)
{
    g_nic->resume();
}

/* -----------------------------------------------------------------------
 * Manual (static) settings: Settings > Network's Edit, or netsh
 *
 * Kept where Windows keeps them, in the Tcpip service's parameters
 * (EnableDHCP, IPAddress, SubnetMask, DefaultGateway, NameServer), and
 * put back by NetRestoreConfig once the registry has been loaded.
 * ----------------------------------------------------------------------- */
#define TCPIP_KEY "Machine\\SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters"

/* DHCP (and IPv6 router advertisements) write the DNS servers they are
 * given; manual ones win (called from the net thread, under the lock) */
static void keep_manual_dns(void)
{
    if (!g_cfg.manual_dns) return;
    for (int i = 0; i < 2; i++) {
        const ip_addr_t *cur = dns_getserver((u8_t)i);
        if (IP_IS_V4(cur) && ip4_addr_get_u32(ip_2_ip4(cur)) == g_cfg.dns[i]) continue;
        ip_addr_t a;
        ip_addr_set_ip4_u32(&a, g_cfg.dns[i]);
        dns_setserver((u8_t)i, &a);
    }
}

static bool mask_ok(UINT32 mask_be)
{
    UINT32 m = __builtin_bswap32(mask_be);
    return m && !(~m & (~m + 1));                  /* ones, then zeros */
}

void NetGetConfig(NetConfig *c)
{
    net_lock();
    *c = g_cfg;
    net_unlock();
}

static void apply_config(const NetConfig *old)
{
    ip4_addr_t a, m, g;
    if (g_cfg.manual_ip) {
        dhcp_release_and_stop(&g_netif);
        ip4_addr_set_u32(&a, g_cfg.ip);
        ip4_addr_set_u32(&m, g_cfg.mask);
        ip4_addr_set_u32(&g, g_cfg.gw);
        netif_set_addr(&g_netif, &a, &m, &g);
        kprintf("[NET] Manual address set\n");
    } else if (old->manual_ip) {
        ip4_addr_set_zero(&a);
        netif_set_addr(&g_netif, &a, &a, &a);
        if (g_nic != &g_none && dhcp_start(&g_netif) != ERR_OK) kprintf("[NET] DHCP could not start\n");
        kprintf("[NET] Address from DHCP again\n");
    } else if (old->manual_dns && !g_cfg.manual_dns && dhcp_supplied_address(&g_netif)) {
        dhcp_renew(&g_netif);                      /* the ACK brings DHCP's DNS servers back */
    }
    if (g_cfg.manual_dns) keep_manual_dns();
    else if (g_cfg.manual_ip || old->manual_dns) {  /* no DHCP to supply them: none */
        for (int i = 0; i < 2; i++) dns_setserver((u8_t)i, NULL);
    }
}

static void put_ip(const char *name, UINT32 ip_be)
{
    char s[16] = "";
    if (ip_be) NetFormatIp(ip_be, s, sizeof(s));
    um_registry_set_sz(TCPIP_KEY, name, s);
}

static const char *normalize_config(NetConfig *n)
{
    if (n->manual_ip) {
        if (!n->ip || (n->ip & 0xFF) == 127 || (n->ip & 0xF0) >= 0xE0) return "The IP address is not valid.";
        if (!mask_ok(n->mask)) return "The subnet mask is not valid.";
        if ((n->ip & ~n->mask) == 0 || (n->ip | n->mask) == 0xFFFFFFFFu)
            return "The IP address is the subnet's own address or its broadcast address.";
        if (n->gw && ((n->gw ^ n->ip) & n->mask)) return "The gateway is not in the address's subnet.";
        if (n->gw == n->ip) return "The gateway is the address itself.";
    } else {
        n->ip = n->mask = n->gw = 0;
    }
    if (n->manual_dns && !n->dns[0]) { n->dns[0] = n->dns[1]; n->dns[1] = 0; }
    if (!n->dns[0]) n->manual_dns = false;
    if (!n->manual_dns) n->dns[0] = n->dns[1] = 0;
    return NULL;
}

bool NetSetConfig(const NetConfig *c, char *err, int cap)
{
    NetConfig n = *c;
    const char *bad = normalize_config(&n);
    if (bad) {
        if (err && cap) ksnprintf(err, cap, "%s", bad);
        return false;
    }
    net_lock();
    NetConfig old = g_cfg;
    g_cfg = n;
    apply_config(&old);
    net_unlock();

    um_registry_set_dword(TCPIP_KEY, "EnableDHCP", n.manual_ip ? 0 : 1);
    put_ip("IPAddress", n.ip);
    put_ip("SubnetMask", n.mask);
    put_ip("DefaultGateway", n.gw);
    char d[40] = "";
    if (n.manual_dns) {
        NetFormatIp(n.dns[0], d, sizeof(d));
        if (n.dns[1]) {
            size_t k = strlen(d);
            d[k++] = ',';
            NetFormatIp(n.dns[1], d + k, (int)(sizeof(d) - k));
        }
    }
    um_registry_set_sz(TCPIP_KEY, "NameServer", d);
    if (err && cap) err[0] = '\0';
    return true;
}

static NT_DRIVER_OBJECT g_tcpip_driver;
static NtDriver g_tcpip_transport = { .obj = &g_tcpip_driver, .started = true };
static UINT32 g_dhcp6_command;

static bool tcpip_interactive_session(void)
{
    const UmProcess *caller = UmCurrent();
    return caller && caller->session && caller->session == um_session_rid() && !LogonActive() && !ConsentActive();
}

static NT_STATUS tcpip_echo(NT_IRP *irp, const NT_IO_STACK_LOCATION *stack)
{
    UINT32 input = stack->Parameters.DeviceIoControl.InputBufferLength;
    UINT32 header = offsetof(NovaTcpipEchoRequest, payload);
    NovaTcpipEchoRequest *request = irp->AssociatedIrp.SystemBuffer;
    if (!request || input < header || stack->Parameters.DeviceIoControl.OutputBufferLength != sizeof(NovaTcpipEchoReply))
        return STATUS_INVALID_PARAMETER;
    if ((request->family != 4 && request->family != 6) || request->size > NOVA_ICMP_PAYLOAD_MAX ||
        input != header + request->size || !request->timeout_ms || request->timeout_ms > NOVA_ICMP_TIMEOUT_MAX ||
        request->reserved[0] || request->reserved[1]) return STATUS_INVALID_PARAMETER;

    NetIp address = { .v6 = request->family == 6 };
    memcpy(address.a, request->address, sizeof(address.a));
    static const UINT8 zero[16];
    if (!memcmp(address.a, zero, address.v6 ? 16 : 4) || (address.v6 && address.a[0] == 0xff) ||
        (!address.v6 && address.a[0] >= 224)) return STATUS_INVALID_PARAMETER;
    if (request->scope) {
        NetStatus state;
        NetGetStatus(&state);
        if (!address.v6 || request->scope != state.if_index) return STATUS_INVALID_PARAMETER;
    }

    NetOp *op = send_echo(&address, request->payload, request->size, request->timeout_ms,
                          request->ttl, request->tos, true);
    if (!op) return NT_STATUS_DEVICE_BUSY;
    int state;
    for (;;) {
        UINT32 generation = net_gen();
        state = __atomic_load_n(&op->state, __ATOMIC_ACQUIRE);
        UINT64 now = sched_ticks();
        if (state != NET_PENDING || now >= op->deadline) break;
        net_wait_ticks(generation, op->deadline - now);
    }
    NovaTcpipEchoReply *reply = irp->AssociatedIrp.SystemBuffer;
    memset(reply, 0, sizeof(*reply));
    if (state == NET_DONE) {
        reply->status = NOVA_ICMP_SUCCESS;
        reply->round_trip_ms = (UINT32)op->rtt_ms;
        reply->ttl = (UINT32)op->ttl;
        reply->size = op->len;
        if (op->len) memcpy(reply->payload, op->data, op->len);
    } else {
        reply->status = state == NET_PENDING || !strcmp(op->error, "Request timed out.") ?
                        NOVA_ICMP_TIMED_OUT : NOVA_ICMP_FAILED;
    }
    NetRelease(op);
    irp->IoStatus.Information = sizeof(*reply);
    return STATUS_SUCCESS;
}

static NT_STATUS tcpip_dhcp6_control(NT_IRP *irp, const NT_IO_STACK_LOCATION *stack)
{
    UINT32 code = stack->Parameters.DeviceIoControl.IoControlCode;
    UINT32 output = stack->Parameters.DeviceIoControl.OutputBufferLength;
    void *buffer = irp->AssociatedIrp.SystemBuffer;
    if (stack->Parameters.DeviceIoControl.InputBufferLength || !buffer) return STATUS_INVALID_PARAMETER;

    DesktopLock();
    bool allowed = tcpip_interactive_session() && um_caller_rid() == um_session_rid();
    DesktopUnlock();
    if (!allowed) return STATUS_ACCESS_DENIED;

    if (code == NOVA_TCPIP_DHCP6_QUERY) {
        if (output != sizeof(NovaTcpipDhcp6Lease)) return STATUS_INVALID_PARAMETER;
        NetStatus state;
        NetGetStatus(&state);
        UINT32 remaining = state.dhcp6_valid;
        if (remaining != UINT32_MAX) remaining = remaining > state.dhcp6_age ? remaining - state.dhcp6_age : 0;
        *(NovaTcpipDhcp6Lease *)buffer = (NovaTcpipDhcp6Lease){
            .bound = state.dhcp6, .remaining = remaining, .t1 = state.dhcp6_t1, .t2 = state.dhcp6_t2,
        };
    } else {
        if (output != sizeof(INT32)) return STATUS_INVALID_PARAMETER;
        if (__atomic_exchange_n(&g_dhcp6_command, 1, __ATOMIC_ACQUIRE)) return NT_STATUS_DEVICE_BUSY;
        /* Network waits can take seconds. The desktop and other network
         * clients keep running while the existing DHCP client waits. */
        *(INT32 *)buffer = code == NOVA_TCPIP_DHCP6_RELEASE ? NetDhcp6Release() : NetDhcp6Renew();
        __atomic_store_n(&g_dhcp6_command, 0, __ATOMIC_RELEASE);
    }
    irp->IoStatus.Information = output;
    return STATUS_SUCCESS;
}

/* The network service owns config validation, live reconfiguration and
 * persistence. None of those operations depend on a desktop process. */
static NT_STATUS tcpip_control(NT_IRP *irp, const NT_IO_STACK_LOCATION *stack)
{
    if (!tcpip_interactive_session()) return STATUS_ACCESS_DENIED;

    UINT32 input = stack->Parameters.DeviceIoControl.InputBufferLength;
    UINT32 output = stack->Parameters.DeviceIoControl.OutputBufferLength;
    UINT32 code = stack->Parameters.DeviceIoControl.IoControlCode;
    void *buffer = irp->AssociatedIrp.SystemBuffer;
    if (code == NOVA_TCPIP_QUERY) {
        if (input || output != sizeof(NovaTcpipStatus) || !buffer) return STATUS_INVALID_PARAMETER;
        net_lock();
        if (g_nic == &g_none || !g_nic->present()) {
            net_unlock();
            return NT_STATUS_DEVICE_NOT_READY;
        }
        *(NovaTcpipStatus *)buffer = (NovaTcpipStatus){
            .saved = {
                .manual_ip = g_cfg.manual_ip, .ip = g_cfg.ip, .mask = g_cfg.mask,
                .gateway = g_cfg.gw, .dns = {g_cfg.dns[0], g_cfg.dns[1]},
            },
            .live_ip = ip4_addr_get_u32(netif_ip4_addr(&g_netif)),
            .live_mask = ip4_addr_get_u32(netif_ip4_netmask(&g_netif)),
            .live_gateway = ip4_addr_get_u32(netif_ip4_gw(&g_netif)),
        };
        net_unlock();
        irp->IoStatus.Information = sizeof(NovaTcpipStatus);
        return STATUS_SUCCESS;
    }
    if (code != NOVA_TCPIP_VALIDATE && code != NOVA_TCPIP_APPLY) return STATUS_INVALID_DEVICE_REQUEST;
    if (!buffer || input != sizeof(NovaTcpipSettings) ||
        output != (code == NOVA_TCPIP_VALIDATE ? sizeof(NovaTcpipValidation) : 0))
        return STATUS_INVALID_PARAMETER;
    const NovaTcpipSettings *requested = buffer;
    if (requested->manual_ip > 1) return STATUS_INVALID_PARAMETER;
    NetConfig config = {
        .manual_ip = requested->manual_ip, .ip = requested->ip, .mask = requested->mask,
        .gw = requested->gateway, .manual_dns = requested->dns[0] || requested->dns[1],
        .dns = {requested->dns[0], requested->dns[1]},
    };
    if (code == NOVA_TCPIP_VALIDATE) {
        const char *bad = normalize_config(&config);
        NovaTcpipValidation *result = buffer;
        *result = (NovaTcpipValidation){0};
        if (bad) ksnprintf(result->error, sizeof(result->error), "%s", bad);
        irp->IoStatus.Information = sizeof(*result);
        return STATUS_SUCCESS;
    }
    if (!um_caller_is_admin()) return STATUS_ACCESS_DENIED;
    if (g_nic == &g_none || !g_nic->present()) return NT_STATUS_DEVICE_NOT_READY;
    return NetSetConfig(&config, NULL, 0) ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
}

static NT_API NT_STATUS tcpip_dispatch(NT_DEVICE_OBJECT *device, NT_IRP *irp)
{
    (void)device;
    const NT_IO_STACK_LOCATION *stack = NtIrpCurrentStack(irp);
    NT_STATUS status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Information = 0;
    switch (stack->MajorFunction) {
    case NT_IRP_MJ_CREATE:
    case NT_IRP_MJ_CLEANUP:
    case NT_IRP_MJ_CLOSE:
        status = STATUS_SUCCESS;
        break;
    case NT_IRP_MJ_DEVICE_CONTROL: {
        UINT32 code = stack->Parameters.DeviceIoControl.IoControlCode;
        if (code == NOVA_TCPIP_ICMP_ECHO) status = tcpip_echo(irp, stack);
        else if (code == NOVA_TCPIP_DHCP6_QUERY || code == NOVA_TCPIP_DHCP6_RELEASE || code == NOVA_TCPIP_DHCP6_RENEW)
            status = tcpip_dhcp6_control(irp, stack);
        else {
            DesktopLock();
            status = tcpip_control(irp, stack);
            DesktopUnlock();
        }
        break;
    }
    }
    irp->IoStatus.Status = status;
    nt_IofCompleteRequest(irp, 0);
    return status;
}

void NetConfigDeviceInit(void)
{
    static NT_WCHAR nt_path[] = u"\\Device\\NovaTcpip";
    static NT_WCHAR dos_path[] = u"\\DosDevices\\NovaTcpip";
    NT_UNICODE_STRING name = { sizeof(nt_path) - sizeof(NT_WCHAR), sizeof(nt_path), nt_path };
    NT_UNICODE_STRING link = { sizeof(dos_path) - sizeof(NT_WCHAR), sizeof(dos_path), dos_path };
    NT_DEVICE_OBJECT *device;
    g_tcpip_driver.Type = 4;
    g_tcpip_driver.Size = sizeof(g_tcpip_driver);
    if (!NT_SUCCESS(nt_IoCreateDevice(&g_tcpip_driver, 0, &name, NT_FILE_DEVICE_UNKNOWN, 0, 0, &device))) {
        kprintf("[NET] Could not register the TCP/IP settings device\n");
        return;
    }
    if (!NT_SUCCESS(nt_IoCreateSymbolicLink(&link, &name))) {
        nt_IoDeleteDevice(device);
        kprintf("[NET] Could not publish the TCP/IP settings device name\n");
        return;
    }
    NtIoAddDriver(&g_tcpip_transport);
    g_tcpip_driver.MajorFunction[NT_IRP_MJ_CREATE] = tcpip_dispatch;
    g_tcpip_driver.MajorFunction[NT_IRP_MJ_CLEANUP] = tcpip_dispatch;
    g_tcpip_driver.MajorFunction[NT_IRP_MJ_CLOSE] = tcpip_dispatch;
    g_tcpip_driver.MajorFunction[NT_IRP_MJ_DEVICE_CONTROL] = tcpip_dispatch;
    device->Flags &= ~NT_DO_DEVICE_INITIALIZING;
}

static UINT32 get_ip(const char *name)
{
    char s[40];
    UINT32 ip = 0;
    if (!um_registry_get_sz(TCPIP_KEY, name, s, sizeof(s)) || !NetParseIp(s, &ip)) return 0;
    return ip;
}

void NetRestoreConfig(void)
{
    if (!g_up) return;
    NetConfig c = { 0 };
    UINT32 dhcp = 1;
    um_registry_get_dword(TCPIP_KEY, "EnableDHCP", &dhcp);
    c.manual_ip = !dhcp;
    if (c.manual_ip) {
        c.ip = get_ip("IPAddress");
        c.mask = get_ip("SubnetMask");
        c.gw = get_ip("DefaultGateway");
    }
    char s[40];
    if (um_registry_get_sz(TCPIP_KEY, "NameServer", s, sizeof(s)) && s[0]) {
        char *second = s;
        while (*second && *second != ',' && *second != ' ') second++;
        if (*second) *second++ = '\0';
        while (*second == ' ' || *second == ',') second++;
        c.manual_dns = NetParseIp(s, &c.dns[0]);
        if (c.manual_dns && *second) NetParseIp(second, &c.dns[1]);
    }
    if (!c.manual_ip && !c.manual_dns) return;
    char err[80];
    if (!NetSetConfig(&c, err, sizeof(err))) kprintf("[NET] Saved settings not used: %s\n", err);
}
