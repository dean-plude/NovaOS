/*
 * firewall.c — the firewall's part of the filtering engine: the sublayer
 * MPSSVC_WF, decided from the policy the firewall service gives
 *
 * The profiles, the rules and the list of networks are the service's
 * (mpssvc.exe, userland/programs/mpssvc/).  It gives what is in force on
 * the network the PC is on as one list of filters (novafw.h's
 * NovaFwPolicy), and gives it again when anything changes.  That list
 * stays in force while the service is away.  Until it comes the first
 * time, the policy is a Public network's with no rules: what this PC
 * starts passes, what others start does not.
 *
 * The decision is made at the ALE layers (a connection or a first datagram,
 * either way), as Windows' is; the replies of an allowed flow pass on
 * their own (sock.c keeps the flows).  Loopback traffic is never decided
 * here.
 */

#include "wfp.h"
#include "net_internal.h"
#include "../ke/probe.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../um/um_internal.h"

typedef struct { NovaFwPolicy p; NovaFwFilter f[]; } Policy;

static Policy  g_boot = { .p = { .enabled = 1, .allow_out = 1 } };
static Policy *g_policy = &g_boot;              /* (the network lock) */

static bool port_in(const NovaFwPorts *r, int n, UINT16 port)
{
    for (int i = 0; i < n; i++) if (port >= r[i].lo && port <= r[i].hi) return true;
    return !n;
}

static bool addr_in(const NovaFwAddrs *r, int n, bool v6, const UINT8 *a)
{
    size_t len = v6 ? 16 : 4;
    for (int i = 0; i < n; i++)
        if ((r[i].v6 != 0) == v6 && memcmp(a, r[i].lo, len) >= 0 && memcmp(a, r[i].hi, len) <= 0) return true;
    return !n;
}

int FwDecide(const WfpValues *v)
{
    const NovaFwPolicy *p = &g_policy->p;
    bool in = v->layer == NOVAWFP_L_RECV_ACCEPT_V4 || v->layer == NOVAWFP_L_RECV_ACCEPT_V6;
    if (!in && v->layer != NOVAWFP_L_CONNECT_V4 && v->layer != NOVAWFP_L_CONNECT_V6) return -1;
    if (!p->enabled || (v->flags & NOVAWFP_FLAG_IS_LOOPBACK)) return -1;
    if (in && p->block_in) return 0;
    for (UINT32 i = 0; i < p->count; i++) {
        const NovaFwFilter *f = &g_policy->f[i];
        if ((f->in != 0) != in || (f->protocol != 256 && f->protocol != v->protocol)) continue;
        if (!port_in(f->lport, f->nlport, v->lport) || !port_in(f->rport, f->nrport, v->rport)) continue;
        if (!addr_in(f->laddr, f->nladdr, v->v6, v->local) || !addr_in(f->raddr, f->nraddr, v->v6, v->remote)) continue;
        if (f->app[0] && (!v->app || strcmp(f->app, v->app))) continue;
        return f->block ? 0 : 1;
    }
    return (in ? p->allow_in : p->allow_out) ? 1 : 0;
}

UINT32 FwSetPolicy(UINT64 from, UINT64 bytes)
{
    if (!um_caller_is_admin()) return NOVAWFP_E_ACCESS_DENIED;               /* (the services run as one) */
    if (bytes < sizeof(NovaFwPolicy) || bytes > sizeof(Policy) + NOVAFW_MAX_FILTERS * sizeof(NovaFwFilter))
        return NOVAWFP_E_INVALID_PARAMETER;
    Policy *n = kmalloc(bytes);
    if (!n) return NOVAWFP_E_OUTOFMEMORY;
    bool ok = NT_SUCCESS(CopyFromUser(n, (const void *)(uintptr_t)from, bytes)) &&
              bytes == sizeof(Policy) + (UINT64)n->p.count * sizeof(NovaFwFilter);
    for (UINT32 i = 0; ok && i < n->p.count; i++) {
        NovaFwFilter *f = &n->f[i];
        char app[NOVAWFP_APP_MAX];
        ok = f->nlport <= NOVAFW_LIST * 2 && f->nrport <= NOVAFW_LIST * 2 && f->nladdr <= NOVAFW_LIST && f->nraddr <= NOVAFW_LIST;
        f->app[sizeof(f->app) - 1] = 0;
        WfpAppNormalize(f->app, app, sizeof(app));
        strcpy(f->app, app);
    }
    if (!ok) { kfree(n); return NOVAWFP_E_INVALID_PARAMETER; }
    net_lock();
    Policy *old = g_policy;
    g_policy = n;
    net_unlock();
    if (old != &g_boot) kfree(old);
    return 0;
}
