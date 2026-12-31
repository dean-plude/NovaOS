/*
 * rules.c — Windows Defender Firewall's profiles and rules
 *
 * Profiles: Domain, Private and Public, each on or off with its default
 * actions (inbound blocked, outbound allowed) and "block all incoming
 * connections".  The one in force is the category of the network the
 * adapter is on (networks.c).  Loopback traffic is never filtered by the
 * firewall.
 *
 * Rules: allow or block, inbound or outbound, for a program, protocol,
 * local and remote ports and addresses, on some profiles.  A block rule
 * wins over an allow rule, an allow rule over the profile's default.  The
 * kernel gets the rules in force as filters, the block rules' first
 * (RulesApply), and decides by them (kernel/net/firewall.c).
 *
 * Where it is kept (as Windows keeps it):
 *   HKLM\SYSTEM\CurrentControlSet\Services\SharedAccess\Parameters\FirewallPolicy
 *       {DomainProfile,StandardProfile,PublicProfile}  EnableFirewall,
 *           DefaultInboundAction, DefaultOutboundAction (1 block, 0 allow),
 *           DoNotAllowExceptions, DisableNotifications, DisableUnicastResponsesToMulticastBroadcast
 *       FirewallRules  one REG_SZ per rule, named by its id:
 *           "v2.31|Action=Allow|Active=TRUE|Dir=In|Protocol=6|Profile=Public|LPort=80|App=...|Name=...|"
 *
 * Not here yet: IPsec and connection security rules, the "allow this
 * app?" notification when a blocked program listens, ICMP rules (ICMP is
 * answered by the stack itself), service-restricted rules, interface-type
 * conditions, and Group Policy's separate store.
 */

#include "mpssvc.h"
#include <ws2tcpip.h>

#define POLICY_KEY "SYSTEM\\CurrentControlSet\\Services\\SharedAccess\\Parameters\\FirewallPolicy"
#define RULES_KEY  POLICY_KEY "\\FirewallRules"

#define MAX_RULES  512
#define MAX_PORTS  (NOVAFW_LIST * 2)
#define MAX_ADDRS  8

typedef struct {
    int         kw;                 /* 0 a range; 1 LocalSubnet; 2 DefaultGateway */
    NovaFwAddrs r;
} AddrRange;
typedef struct {
    int       n;                    /* -1 any */
    bool      bad;                  /* a keyword NovaOS cannot match (RPC, IPHTTPS...): matches nothing */
    NovaFwPorts r[MAX_PORTS];
} PortSet;
typedef struct {
    int       n;                    /* -1 any */
    bool      bad;
    AddrRange r[MAX_ADDRS];
} AddrSet;

typedef struct {
    NovaFwRule r;
    PortSet   lp, rp;
    AddrSet   la, ra;
} Rule;

static const char *const g_prof_keys[3] = { "DomainProfile", "StandardProfile", "PublicProfile" };
static NovaFwProfile g_prof[3];
static Rule   *g_rules[MAX_RULES];

static int prof_index(UINT32 bit) { return bit == NOVAFW_DOMAIN ? 0 : bit == NOVAFW_PRIVATE ? 1 : 2; }

/* ---------------------------------------------------------------------------
 * Parsing a rule's ports and addresses
 * ------------------------------------------------------------------------- */
static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static bool eq_ci(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) if (lower(*a) != lower(*b)) return false;
    return !*a && !*b;
}

/* The next comma-separated item of *s into @out, trimmed; false at the end */
static bool next_item(const char **s, char *out, int cap)
{
    const char *p = *s;
    while (*p == ' ' || *p == ',') p++;
    if (!*p) return false;
    int n = 0;
    while (*p && *p != ',') { if (n < cap - 1) out[n++] = *p; p++; }
    while (n > 0 && out[n - 1] == ' ') n--;
    out[n] = 0;
    *s = p;
    return true;
}

static bool any_text(const char *s) { return !s[0] || eq_ci(s, "*") || eq_ci(s, "any"); }

static bool parse_num(const char *s, UINT32 *v)
{
    UINT32 n = 0;
    if (!*s) return false;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') return false;
        n = n * 10 + (UINT32)(*s - '0');
        if (n > 0xFFFF) return false;
    }
    *v = n;
    return true;
}

/* "80,443,8000-8080" ("" or "*": any).  False: malformed */
static bool parse_ports(const char *text, PortSet *ps)
{
    memset(ps, 0, sizeof(*ps));
    if (any_text(text)) { ps->n = -1; return true; }
    char item[32];
    const char *s = text;
    while (next_item(&s, item, sizeof(item))) {
        char *dash = strchr(item, '-');
        UINT32 lo, hi;
        if (dash) {
            *dash = 0;
            if (!parse_num(item, &lo) || !parse_num(dash + 1, &hi) || lo > hi) return false;
        } else if (parse_num(item, &lo)) hi = lo;
        else {                                         /* RPC, RPC-EPMap, IPHTTPS, Teredo, Ply2Disc, mDNS... */
            ps->bad = true;
            continue;
        }
        if (ps->n == MAX_PORTS) return false;
        ps->r[ps->n].lo = (UINT16)lo;
        ps->r[ps->n].hi = (UINT16)hi;
        ps->n++;
    }
    return true;
}

static void prefix_range(const UINT8 *a, int bits, int len, UINT8 *lo, UINT8 *hi)
{
    for (int i = 0; i < len; i++, bits -= 8) {
        UINT8 m = bits >= 8 ? 0xFF : bits <= 0 ? 0 : (UINT8)(0xFF << (8 - bits));
        lo[i] = a[i] & m;
        hi[i] = (UINT8)(a[i] | (UINT8)~m);
    }
}

static int mask_bits(const UINT8 *m)
{
    int bits = 0;
    for (int i = 0; i < 4; i++) for (int b = 7; b >= 0; b--) { if (!(m[i] & (1 << b))) return bits; bits++; }
    return bits;
}

static bool parse_ip(bool v6, const char *s, UINT8 *a) { return inet_pton(v6 ? AF_INET6 : AF_INET, s, a) == 1; }

/* "10.0.0.0/255.0.0.0", "192.168.1.0/24", "a-b", "fd00::/8", "LocalSubnet" */
static bool parse_addrs(const char *text, AddrSet *as)
{
    memset(as, 0, sizeof(*as));
    if (any_text(text)) { as->n = -1; return true; }
    char item[96];
    const char *s = text;
    while (next_item(&s, item, sizeof(item))) {
        if (as->n == MAX_ADDRS) return false;
        AddrRange *r = &as->r[as->n];
        memset(r, 0, sizeof(*r));
        if (eq_ci(item, "LocalSubnet")) { r->kw = 1; as->n++; continue; }
        if (eq_ci(item, "DefaultGateway")) { r->kw = 2; as->n++; continue; }
        char *slash = strchr(item, '/'), *dash = strchr(item, '-');
        if (slash) *slash = 0;
        if (dash && !slash) *dash = 0;
        UINT8 a[16], b[16];
        bool v6 = strchr(item, ':') != NULL;
        if (!parse_ip(v6, item, a)) {                  /* DNS, DHCP, WINS, Intranet, PlayToDevice... */
            if (strchr(item, '.') || strchr(item, ':')) return false;
            as->bad = true;
            continue;
        }
        r->r.v6 = v6;
        int len = v6 ? 16 : 4;
        if (slash) {
            UINT32 bits;
            if (!v6 && strchr(slash + 1, '.') && parse_ip(false, slash + 1, b)) bits = (UINT32)mask_bits(b);
            else if (!parse_num(slash + 1, &bits) || bits > (UINT32)(len * 8)) return false;
            prefix_range(a, (int)bits, len, r->r.lo, r->r.hi);
        } else if (dash) {
            if (!parse_ip(v6, dash + 1, b)) return false;
            memcpy(r->r.lo, a, (size_t)len);
            memcpy(r->r.hi, b, (size_t)len);
        } else {
            memcpy(r->r.lo, a, (size_t)len);
            memcpy(r->r.hi, a, (size_t)len);
        }
        as->n++;
    }
    return true;
}

/* Checks a rule and makes its parsed form; false (with @err) if it is not valid */
static bool compile(const NovaFwRule *in, Rule *out, const char **err)
{
    memset(out, 0, sizeof(*out));
    out->r = *in;
    NovaFwRule *r = &out->r;
    r->name[sizeof(r->name) - 1] = r->desc[sizeof(r->desc) - 1] = r->group[sizeof(r->group) - 1] = 0;
    r->app[sizeof(r->app) - 1] = r->service[sizeof(r->service) - 1] = 0;
    r->lports[sizeof(r->lports) - 1] = r->rports[sizeof(r->rports) - 1] = 0;
    r->laddrs[sizeof(r->laddrs) - 1] = r->raddrs[sizeof(r->raddrs) - 1] = 0;
    if (!r->name[0]) { *err = "a rule needs a name"; return false; }
    if (r->dir != 1 && r->dir != 2) { *err = "dir must be in or out"; return false; }
    if (r->action != 0 && r->action != 1) { *err = "action must be allow or block"; return false; }
    if (r->protocol < 0 || r->protocol > 256) { *err = "the protocol must be 0-255 or any"; return false; }
    if (!r->profiles) r->profiles = NOVAFW_ALL;
    bool ports_ok = r->protocol == 6 || r->protocol == 17;
    if ((!any_text(r->lports) || !any_text(r->rports)) && !ports_ok) {
        *err = "ports need protocol TCP or UDP";
        return false;
    }
    if (!parse_ports(r->lports, &out->lp) || !parse_ports(r->rports, &out->rp)) { *err = "a port is not valid"; return false; }
    if (!parse_addrs(r->laddrs, &out->la) || !parse_addrs(r->raddrs, &out->ra)) { *err = "an address is not valid"; return false; }
    return true;
}

/* ---------------------------------------------------------------------------
 * What is in force, for the kernel
 * ------------------------------------------------------------------------- */
#define MAX_RANGES (MAX_ADDRS * (1 + NOVANET_IP6_MAX))

/* An address list's ranges, with the adapter's in place of the keywords:
 * how many, 0 any, -1 nothing could match it */
static int ranges(const AddrSet *as, const NovaAdapter *a, NovaFwAddrs *out)
{
    int n = 0;
    if (as->n < 0) return 0;
    for (int i = 0; i < as->n; i++) {
        const AddrRange *r = &as->r[i];
        if (!r->kw) out[n++] = r->r;
        if (r->kw == 1 && a->mask) {
            memset(&out[n], 0, sizeof(out[n]));
            prefix_range((const UINT8 *)&a->ip, mask_bits((const UINT8 *)&a->mask), 4, out[n].lo, out[n].hi);
            n++;
        }
        if (r->kw == 1) for (int k = 0; k < a->ip6_count && k < NOVANET_IP6_MAX; k++) {
            out[n].v6 = 1;
            prefix_range(a->ip6[k], 64, 16, out[n].lo, out[n].hi);
            n++;
        }
        if (r->kw == 2 && a->gw) {
            memset(&out[n], 0, sizeof(out[n]));
            memcpy(out[n].lo, &a->gw, 4);
            memcpy(out[n].hi, &a->gw, 4);
            n++;
        }
    }
    return n ? n : -1;
}

/* A rule's filters after the @n in @f (more than one when a list is longer
 * than a filter holds): how many there are then */
static int add_filters(const Rule *k, const NovaAdapter *a, NovaFwFilter *f, int n)
{
    static NovaFwAddrs la[MAX_RANGES], ra[MAX_RANGES];
    const NovaFwRule *r = &k->r;
    int nl = ranges(&k->la, a, la), nr = ranges(&k->ra, a, ra);
    if (nl < 0 || nr < 0 || !k->lp.n || !k->rp.n) return n;              /* (only a keyword NovaOS cannot match) */
    if (!any_text(r->service)) return n;                  /* (a service's own rule: NovaOS cannot tell services' sockets apart) */
    for (int i = 0; i == 0 || i < nl; i += NOVAFW_LIST)
        for (int j = 0; j == 0 || j < nr; j += NOVAFW_LIST) {
            if (n == NOVAFW_MAX_FILTERS) { Say("[FIREWALL] too many rules: \"%s\" is not in force", r->name); return n; }
            NovaFwFilter *o = &f[n++];
            memset(o, 0, sizeof(*o));
            o->in = r->dir == 1;
            o->block = r->action == 0;
            o->protocol = (unsigned short)r->protocol;
            o->nlport = (unsigned char)(k->lp.n > 0 ? k->lp.n : 0);
            o->nrport = (unsigned char)(k->rp.n > 0 ? k->rp.n : 0);
            memcpy(o->lport, k->lp.r, sizeof(o->lport));
            memcpy(o->rport, k->rp.r, sizeof(o->rport));
            o->nladdr = (unsigned char)(nl - i < NOVAFW_LIST ? nl - i : NOVAFW_LIST);
            o->nraddr = (unsigned char)(nr - j < NOVAFW_LIST ? nr - j : NOVAFW_LIST);
            memcpy(o->laddr, la + i, o->nladdr * sizeof(*la));
            memcpy(o->raddr, ra + j, o->nraddr * sizeof(*ra));
            if (!any_text(r->app)) snprintf(o->app, sizeof(o->app), "%s", r->app);
        }
    return n;
}

void RulesApply(unsigned profile, const NovaAdapter *a)
{
    static struct { NovaFwPolicy p; NovaFwFilter f[NOVAFW_MAX_FILTERS]; } v;
    const NovaFwProfile *p = &g_prof[prof_index(profile)];
    int n = 0;
    for (int action = 0; action < 2; action++)            /* (block rules first) */
        for (int i = 0; i < MAX_RULES; i++) {
            const Rule *k = g_rules[i];
            if (k && k->r.enabled && k->r.action == action && (k->r.profiles & profile)) n = add_filters(k, a, v.f, n);
        }
    v.p.enabled = p->enabled != 0;
    v.p.block_in = p->block_all != 0;
    v.p.allow_in = p->default_in != 0;
    v.p.allow_out = p->default_out != 0;
    v.p.count = (unsigned)n;
    UINT32 hr = (UINT32)(ULONG_PTR)NtNovaSockCtl(0, NOVAFW_POLICY, sizeof(v.p) + (ULONG_PTR)n * sizeof(v.f[0]), &v);
    if (hr) Say("[FIREWALL] the kernel did not take the policy: %08X", hr);
}

/* ---------------------------------------------------------------------------
 * The registry: rules in Windows' text form
 * ------------------------------------------------------------------------- */
static void add_field(char *s, int cap, const char *key, const char *val)
{
    int n = (int)strlen(s);
    if (n + (int)strlen(key) + (int)strlen(val) + 3 >= cap) return;
    strcat(s, key);
    strcat(s, "=");
    n = (int)strlen(s);
    for (; *val && n < cap - 2; val++) s[n++] = *val == '|' ? '/' : *val;
    s[n++] = '|';
    s[n] = 0;
}

/* Each comma-separated item as its own field (LPort=80|LPort=443|) */
static void add_list(char *s, int cap, const char *key, const char *list)
{
    if (any_text(list)) return;
    char item[96];
    const char *p = list;
    while (next_item(&p, item, sizeof(item))) add_field(s, cap, key, item);
}

static void rule_text(const NovaFwRule *r, char *s, int cap)
{
    char num[16];
    strcpy(s, "v2.31|");
    add_field(s, cap, "Action", r->action ? "Allow" : "Block");
    add_field(s, cap, "Active", r->enabled ? "TRUE" : "FALSE");
    add_field(s, cap, "Dir", r->dir == 1 ? "In" : "Out");
    if (r->protocol != 256) { snprintf(num, sizeof(num), "%d", r->protocol); add_field(s, cap, "Protocol", num); }
    if ((r->profiles & 7) != 7) {
        if (r->profiles & NOVAFW_DOMAIN)  add_field(s, cap, "Profile", "Domain");
        if (r->profiles & NOVAFW_PRIVATE) add_field(s, cap, "Profile", "Private");
        if (r->profiles & NOVAFW_PUBLIC)  add_field(s, cap, "Profile", "Public");
    }
    add_list(s, cap, "LPort", r->lports);
    add_list(s, cap, "RPort", r->rports);
    /* addresses: IPv4 ones as LA4/RA4, IPv6 ones as LA6/RA6 (keywords: both) */
    for (int side = 0; side < 2; side++) {
        const char *list = side ? r->raddrs : r->laddrs;
        if (any_text(list)) continue;
        char item[96];
        const char *p = list;
        while (next_item(&p, item, sizeof(item))) {
            bool six = strchr(item, ':') != NULL, kw = !strchr(item, '.') && !six;
            if (kw || !six) add_field(s, cap, side ? "RA4" : "LA4", item);
            if (kw || six)  add_field(s, cap, side ? "RA6" : "LA6", item);
        }
    }
    if (r->app[0] && !any_text(r->app)) add_field(s, cap, "App", r->app);
    if (r->service[0] && !any_text(r->service)) add_field(s, cap, "Svc", r->service);
    add_field(s, cap, "Name", r->name);
    if (r->desc[0]) add_field(s, cap, "Desc", r->desc);
    if (r->group[0]) add_field(s, cap, "EmbedCtxt", r->group);
    if (r->edge) add_field(s, cap, "Edge", "TRUE");
}

static void append_list(char *list, int cap, const char *item)
{
    if (list[0] && strlen(list) + 1 < (size_t)cap) strcat(list, ",");
    if (strlen(list) + strlen(item) < (size_t)cap) strcat(list, item);
}

/* A rule from its text; false if it is not one this firewall reads */
static bool rule_parse(const char *s, NovaFwRule *r)
{
    memset(r, 0, sizeof(*r));
    r->enabled = 1;
    r->protocol = 256;
    if (strncmp(s, "v2.", 3)) return false;
    s = strchr(s, '|');
    char f[300], la4[NOVAFW_TEXT] = "", la6[NOVAFW_TEXT] = "", ra4[NOVAFW_TEXT] = "", ra6[NOVAFW_TEXT] = "";
    while (s && *s == '|') {
        s++;
        int n = 0;
        while (*s && *s != '|') { if (n < (int)sizeof(f) - 1) f[n++] = *s; s++; }
        f[n] = 0;
        char *eq = strchr(f, '=');
        if (!eq) continue;
        *eq = 0;
        const char *v = eq + 1;
        if (eq_ci(f, "Action")) r->action = eq_ci(v, "Allow") ? 1 : 0;
        else if (eq_ci(f, "Active")) r->enabled = eq_ci(v, "TRUE");
        else if (eq_ci(f, "Dir")) r->dir = eq_ci(v, "In") ? 1 : 2;
        else if (eq_ci(f, "Protocol")) { UINT32 p; r->protocol = parse_num(v, &p) && p < 256 ? (int)p : 256; }
        else if (eq_ci(f, "Profile")) r->profiles |= eq_ci(v, "Domain") ? NOVAFW_DOMAIN : eq_ci(v, "Private") ? NOVAFW_PRIVATE : NOVAFW_PUBLIC;
        else if (eq_ci(f, "LPort") || eq_ci(f, "LPort2_10")) append_list(r->lports, sizeof(r->lports), v);
        else if (eq_ci(f, "RPort") || eq_ci(f, "RPort2_10")) append_list(r->rports, sizeof(r->rports), v);
        else if (eq_ci(f, "LA4")) append_list(la4, sizeof(la4), v);
        else if (eq_ci(f, "LA6")) append_list(la6, sizeof(la6), v);
        else if (eq_ci(f, "RA4")) append_list(ra4, sizeof(ra4), v);
        else if (eq_ci(f, "RA6")) append_list(ra6, sizeof(ra6), v);
        else if (eq_ci(f, "App")) strncpy(r->app, v, sizeof(r->app) - 1);
        else if (eq_ci(f, "Svc")) strncpy(r->service, v, sizeof(r->service) - 1);
        else if (eq_ci(f, "Name")) strncpy(r->name, v, sizeof(r->name) - 1);
        else if (eq_ci(f, "Desc")) strncpy(r->desc, v, sizeof(r->desc) - 1);
        else if (eq_ci(f, "EmbedCtxt")) strncpy(r->group, v, sizeof(r->group) - 1);
        else if (eq_ci(f, "Edge")) r->edge = eq_ci(v, "TRUE");
    }
    /* a keyword appears in both families' lists: keep it once */
    for (int side = 0; side < 2; side++) {
        char *dst = side ? r->raddrs : r->laddrs;
        const char *four = side ? ra4 : la4, *six = side ? ra6 : la6;
        strncpy(dst, four, NOVAFW_TEXT - 1);
        char item[96];
        const char *p = six;
        while (next_item(&p, item, sizeof(item)))
            if (strchr(item, ':')) append_list(dst, NOVAFW_TEXT, item);
            else if (!four[0]) append_list(dst, NOVAFW_TEXT, item);
    }
    if (!r->profiles) r->profiles = NOVAFW_ALL;
    return r->dir != 0 && r->name[0];
}

static void save_rule(const NovaFwRule *r)
{
    static char s[1400];
    rule_text(r, s, sizeof(s));
    RegSetText(RULES_KEY, r->id, s);
}

static void save_profile(int i)
{
    char path[160];
    snprintf(path, sizeof(path), POLICY_KEY "\\%s", g_prof_keys[i]);
    const NovaFwProfile *p = &g_prof[i];
    RegSetNum(path, "EnableFirewall", p->enabled ? 1 : 0);
    RegSetNum(path, "DefaultInboundAction", p->default_in ? 0 : 1);
    RegSetNum(path, "DefaultOutboundAction", p->default_out ? 0 : 1);
    RegSetNum(path, "DoNotAllowExceptions", p->block_all ? 1 : 0);
    RegSetNum(path, "DisableNotifications", p->notify_off ? 1 : 0);
    RegSetNum(path, "DisableUnicastResponsesToMulticastBroadcast", p->unicast_off ? 1 : 0);
}

static void profile_defaults(void)
{
    for (int i = 0; i < 3; i++) {
        memset(&g_prof[i], 0, sizeof(g_prof[i]));
        g_prof[i].profile = i == 0 ? NOVAFW_DOMAIN : i == 1 ? NOVAFW_PRIVATE : NOVAFW_PUBLIC;
        g_prof[i].enabled = 1;
        g_prof[i].default_in = 0;
        g_prof[i].default_out = 1;
    }
}

void RulesLoad(void)
{
    profile_defaults();
    for (int i = 0; i < 3; i++) {
        char path[160];
        snprintf(path, sizeof(path), POLICY_KEY "\\%s", g_prof_keys[i]);
        DWORD v;
        if (!RegHas(path)) { save_profile(i); continue; }
        if (RegGetNum(path, "EnableFirewall", &v)) g_prof[i].enabled = v != 0;
        if (RegGetNum(path, "DefaultInboundAction", &v)) g_prof[i].default_in = v == 0;
        if (RegGetNum(path, "DefaultOutboundAction", &v)) g_prof[i].default_out = v == 0;
        if (RegGetNum(path, "DoNotAllowExceptions", &v)) g_prof[i].block_all = v != 0;
        if (RegGetNum(path, "DisableNotifications", &v)) g_prof[i].notify_off = v != 0;
        if (RegGetNum(path, "DisableUnicastResponsesToMulticastBroadcast", &v)) g_prof[i].unicast_off = v != 0;
    }
    static char text[2048];
    int n = 0;
    for (DWORD i = 0; ; i++) {
        NovaFwRule r;
        char id[64];
        const char *err;
        if (!RegTextAt(RULES_KEY, i, id, sizeof(id), text, sizeof(text))) break;
        if (!id[0] || !rule_parse(text, &r) || n == MAX_RULES) continue;
        snprintf(r.id, sizeof(r.id), "%s", id);
        Rule *k = malloc(sizeof(*k));
        if (k && compile(&r, k, &err)) g_rules[n++] = k;
        else free(k);
    }
    Say("[FIREWALL] %d rule(s); Domain %s, Private %s, Public %s", n,
        g_prof[0].enabled ? "on" : "off", g_prof[1].enabled ? "on" : "off", g_prof[2].enabled ? "on" : "off");
}

/* ---------------------------------------------------------------------------
 * What is asked
 * ------------------------------------------------------------------------- */
static int rule_slot(const char *id)
{
    for (int i = 0; i < MAX_RULES; i++) if (g_rules[i] && eq_ci(g_rules[i]->r.id, id)) return i;
    return -1;
}

static int rule_at(int index)
{
    for (int i = 0, n = 0; i < MAX_RULES; i++) if (g_rules[i] && n++ == index) return i;
    return -1;
}

static unsigned rule_put(NovaFwRule *r, bool fresh)
{
    const char *err = "";
    int slot = -1;
    if (fresh) {
        NewId(r->id);
        for (int i = 0; i < MAX_RULES && slot < 0; i++) if (!g_rules[i]) slot = i;
    } else if ((slot = rule_slot(r->id)) < 0) return NOVAWFP_E_NOT_FOUND;
    Rule *k = slot < 0 ? NULL : malloc(sizeof(*k));
    if (!k) return NOVAWFP_E_OUTOFMEMORY;
    if (!compile(r, k, &err)) {
        free(k);
        snprintf(r->desc, sizeof(r->desc), "%s", err);           /* (why, for netsh) */
        return NOVAWFP_E_INVALID_PARAMETER;
    }
    *r = k->r;
    free(g_rules[slot]);
    g_rules[slot] = k;
    save_rule(r);
    return 0;
}

static void rule_drop(int slot)
{
    RegDeleteText(RULES_KEY, g_rules[slot]->r.id);
    free(g_rules[slot]);
    g_rules[slot] = NULL;
}

unsigned RulesAsk(NovaFwAsk *q)
{
    NovaFwProfile *p = &q->u.profile;
    NovaFwRule *r = &q->u.rule;
    int slot, i = -1;
    if (q->op == NOVAFWC_PROFILE_GET || q->op == NOVAFWC_PROFILE_SET) {
        if (p->profile != NOVAFW_DOMAIN && p->profile != NOVAFW_PRIVATE && p->profile != NOVAFW_PUBLIC) return NOVAWFP_E_INVALID_PARAMETER;
        i = prof_index(p->profile);
    } else r->id[sizeof(r->id) - 1] = 0;
    switch (q->op) {
    case NOVAFWC_PROFILE_GET: *p = g_prof[i]; return 0;
    case NOVAFWC_PROFILE_SET:
        g_prof[i] = *p;
        save_profile(i);
        Say("[FIREWALL] %s profile: %s%s", i == 0 ? "Domain" : i == 1 ? "Private" : "Public",
            p->enabled ? "on" : "off", p->block_all ? ", blocking all inbound" : "");
        return 0;
    case NOVAFWC_RULE_COUNT:
        for (i = 0; i < MAX_RULES; i++) if (g_rules[i]) q->result++;
        return 0;
    case NOVAFWC_RULE_AT:
    case NOVAFWC_RULE_GET:
        i = r->index;
        slot = q->op == NOVAFWC_RULE_AT ? rule_at(i) : rule_slot(r->id);
        if (slot < 0) return NOVAWFP_E_NOT_FOUND;
        *r = g_rules[slot]->r;
        r->index = i;
        return 0;
    case NOVAFWC_RULE_ADD: return rule_put(r, true);
    case NOVAFWC_RULE_SET: return rule_put(r, false);
    case NOVAFWC_RULE_DELETE:
        if ((slot = rule_slot(r->id)) < 0) return NOVAWFP_E_NOT_FOUND;
        rule_drop(slot);
        return 0;
    case NOVAFWC_RESTORE_DEFAULTS:
        for (i = 0; i < MAX_RULES; i++) if (g_rules[i]) rule_drop(i);
        profile_defaults();
        for (i = 0; i < 3; i++) save_profile(i);
        return 0;
    default: return NOVAWFP_E_INVALID_PARAMETER;
    }
}
