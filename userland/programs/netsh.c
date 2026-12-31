/*
 * netsh.exe — the network from the command line, as installers and scripts
 * drive Windows': the adapter's IPv4 settings (netsh interface ipv4), Wi-Fi
 * (netsh wlan) and the firewall (netsh advfirewall; mpssvc.exe)
 *
 *   netsh interface ipv4 set address|dnsservers ... | add dnsservers ... | show config
 *   netsh wlan show interfaces | networks [mode=bssid] | connect ... | disconnect
 *   netsh advfirewall firewall add rule name=N dir=in|out action=allow|block
 *         [program=PATH] [service=S] [description=D] [enable=yes|no]
 *         [profile=public|private|domain|any[,...]] [protocol=tcp|udp|icmpv4|icmpv6|any|N]
 *         [localport=P] [remoteport=P] [localip=A] [remoteip=A] [edge=yes|no] [group=G]
 *   netsh advfirewall firewall delete rule name=N|all [dir=..] [profile=..] [program=..]
 *         [protocol=..] [localport=..] [remoteport=..]
 *   netsh advfirewall firewall show rule name=N|all [dir=..] [profile=..] [verbose]
 *   netsh advfirewall firewall set rule name=N [dir=..] new [enable=..] [action=..] ...
 *   netsh advfirewall set allprofiles|currentprofile|domainprofile|privateprofile|publicprofile
 *         state on|off | firewallpolicy blockinbound|blockinboundalways|allowinbound,allowoutbound|blockoutbound
 *   netsh advfirewall show allprofiles|currentprofile|domainprofile|privateprofile|publicprofile
 *   netsh advfirewall reset
 *
 * The answers read as Windows' do ("Ok.", "Deleted 2 rule(s).", "No rules
 * match the specified criteria.").  Changing the firewall or the adapter's
 * settings needs an administrator (in the Terminal: sudo netsh ...); joining
 * a Wi-Fi network does not, as on Windows.
 */

#include <winsock2.h>
#include <windows.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../firewall/fwask.h"
#include <novanet.h>
#include <novawlan.h>
#include <winternl.h>

static int g_failed;                                       /* the exit code */

static void say(const char *s) { puts(s); }
static void err(const char *s) { puts(s); g_failed = 1; }  /* (netsh's errors are on its output too) */

static void sayf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
}

static void errf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
    g_failed = 1;
}

static bool is(const char *a, const char *b) { return !_stricmp(a, b); }

/* "key=value" arguments; "new" is not one: where it stood, or -1 */
#define MAX_KV 24
typedef struct { char key[24]; char val[260]; } Kv;

static void copy(char *d, const char *s, size_t cap) { snprintf(d, cap, "%s", s); }

static int parse_kv(int argc, char **argv, int from, Kv *kv, int *bare_new)
{
    int n = 0;
    *bare_new = -1;
    for (int i = from; i < argc && n < MAX_KV; i++) {
        const char *eq = strchr(argv[i], '=');
        if (!eq && is(argv[i], "new")) { *bare_new = n; continue; }
        size_t k = eq ? (size_t)(eq - argv[i]) : strlen(argv[i]);
        if (k >= sizeof(kv[n].key)) k = sizeof(kv[n].key) - 1;
        memcpy(kv[n].key, argv[i], k);
        kv[n].key[k] = 0;
        copy(kv[n].val, eq ? eq + 1 : "", sizeof(kv[n].val));
        n++;
    }
    return n;
}

static const char *kv_get(const Kv *kv, int from, int to, const char *key)
{
    for (int i = from; i < to; i++) if (is(kv[i].key, key)) return kv[i].val;
    return NULL;
}

static int protocol_of(const char *s)
{
    if (!s || is(s, "any")) return 256;
    if (is(s, "tcp")) return 6;
    if (is(s, "udp")) return 17;
    if (is(s, "icmpv4")) return 1;
    if (is(s, "icmpv6")) return 58;
    int n = 0;
    for (const char *p = s; *p; p++) { if (*p < '0' || *p > '9') return -1; n = n * 10 + (*p - '0'); }
    return n <= 255 ? n : -1;
}

static const char *protocol_name(int p, char *buf)
{
    switch (p) {
    case 256: return "Any";
    case 6:   return "TCP";
    case 17:  return "UDP";
    case 1:   return "ICMPv4";
    case 58:  return "ICMPv6";
    default:  snprintf(buf, 8, "%d", p); return buf;
    }
}

static unsigned profiles_of(const char *s)
{
    if (!s || is(s, "any")) return NOVAFW_ALL;
    unsigned m = 0;
    char item[24];
    while (*s) {
        int n = 0;
        while (*s && *s != ',') { if (n < 23) item[n++] = *s; s++; }
        item[n] = 0;
        if (*s) s++;
        if (is(item, "public")) m |= NOVAFW_PUBLIC;
        else if (is(item, "private")) m |= NOVAFW_PRIVATE;
        else if (is(item, "domain")) m |= NOVAFW_DOMAIN;
        else if (is(item, "any")) m |= NOVAFW_ALL;
        else return 0;
    }
    return m;
}

static void profiles_text(unsigned m, char *out)
{
    out[0] = 0;
    if ((m & 7) == 7) { strcpy(out, "Domain,Private,Public"); return; }
    if (m & NOVAFW_DOMAIN) strcat(out, "Domain");
    if (m & NOVAFW_PRIVATE) { if (out[0]) strcat(out, ","); strcat(out, "Private"); }
    if (m & NOVAFW_PUBLIC) { if (out[0]) strcat(out, ","); strcat(out, "Public"); }
}

/* Ask the firewall service (novafw.h); *hr is an HRESULT, 0 if it did */
static int fw(UINT32 op, void *req, UINT32 *hr)
{
    int n;
    *hr = FirewallAsk(op, req, &n);
    if (*hr == 0x800706D9u) {
        err("An error occurred while attempting to contact the Windows Defender Firewall service. Make sure that the service is "
            "running and try your request again.");
        exit(1);
    }
    return n;
}

/* A change that the firewall refused: @why is its reason, if it gave one */
static void refused(UINT32 hr, const char *why, const char *what)
{
    if (hr == NOVAWFP_E_ACCESS_DENIED) err("The requested operation requires elevation (Run as administrator).");
    else err(why && why[0] ? why : what);
}

/* Fields of a rule from key=value pairs; NULL or the reason it is not valid */
static const char *rule_fields(NovaFwRule *r, const Kv *kv, int from, int to)
{
    const char *v;
    if ((v = kv_get(kv, from, to, "name"))) copy(r->name, v, sizeof(r->name));
    if ((v = kv_get(kv, from, to, "dir"))) {
        if (is(v, "in")) r->dir = 1; else if (is(v, "out")) r->dir = 2; else return "dir must be in or out.";
    }
    if ((v = kv_get(kv, from, to, "action"))) {
        if (is(v, "allow")) r->action = 1; else if (is(v, "block")) r->action = 0;
        else if (is(v, "bypass")) return "action=bypass needs IPsec, which this firewall does not have yet.";
        else return "action must be allow, block or bypass.";
    }
    if ((v = kv_get(kv, from, to, "program"))) copy(r->app, v, sizeof(r->app));
    if ((v = kv_get(kv, from, to, "service"))) copy(r->service, v, sizeof(r->service));
    if ((v = kv_get(kv, from, to, "description"))) copy(r->desc, v, sizeof(r->desc));
    if ((v = kv_get(kv, from, to, "group"))) copy(r->group, v, sizeof(r->group));
    if ((v = kv_get(kv, from, to, "enable"))) r->enabled = is(v, "yes");
    if ((v = kv_get(kv, from, to, "edge"))) r->edge = is(v, "yes");
    if ((v = kv_get(kv, from, to, "profile")) && !(r->profiles = profiles_of(v))) return "profile must be public, private, domain or any.";
    if ((v = kv_get(kv, from, to, "protocol")) && (r->protocol = protocol_of(v)) < 0) return "The protocol is not valid.";
    if ((v = kv_get(kv, from, to, "localport"))) copy(r->lports, is(v, "any") ? "" : v, sizeof(r->lports));
    if ((v = kv_get(kv, from, to, "remoteport"))) copy(r->rports, is(v, "any") ? "" : v, sizeof(r->rports));
    if ((v = kv_get(kv, from, to, "localip"))) copy(r->laddrs, is(v, "any") ? "" : v, sizeof(r->laddrs));
    if ((v = kv_get(kv, from, to, "remoteip"))) copy(r->raddrs, is(v, "any") ? "" : v, sizeof(r->raddrs));
    return NULL;
}

/* Whether rule @r is one the filters (name, dir, profile...) pick */
static bool rule_picked(const NovaFwRule *r, const Kv *kv, int n)
{
    const char *v;
    if ((v = kv_get(kv, 0, n, "name")) && !is(v, "all") && !is(r->name, v)) return false;
    if ((v = kv_get(kv, 0, n, "dir")) && r->dir != (is(v, "in") ? 1 : 2)) return false;
    if ((v = kv_get(kv, 0, n, "profile")) && !is(v, "any") && !(r->profiles & profiles_of(v))) return false;
    if ((v = kv_get(kv, 0, n, "program")) && !is(r->app, v)) return false;
    if ((v = kv_get(kv, 0, n, "protocol")) && r->protocol != protocol_of(v)) return false;
    if ((v = kv_get(kv, 0, n, "localport")) && !is(r->lports, v)) return false;
    if ((v = kv_get(kv, 0, n, "remoteport")) && !is(r->rports, v)) return false;
    return true;
}

static void show_rule(const NovaFwRule *r, bool verbose)
{
    char prof[32], pbuf[8];
    say("");
    sayf("Rule Name:                            %s", r->name);
    say("----------------------------------------------------------------------");
    if (verbose && r->desc[0]) sayf("Description:                          %s", r->desc);
    sayf("Enabled:                              %s", r->enabled ? "Yes" : "No");
    sayf("Direction:                            %s", r->dir == 1 ? "In" : "Out");
    profiles_text(r->profiles, prof);
    sayf("Profiles:                             %s", prof);
    sayf("Grouping:                             %s", r->group);
    sayf("LocalIP:                              %s", r->laddrs[0] ? r->laddrs : "Any");
    sayf("RemoteIP:                             %s", r->raddrs[0] ? r->raddrs : "Any");
    sayf("Protocol:                             %s", protocol_name(r->protocol, pbuf));
    if (r->protocol == 6 || r->protocol == 17) {
        sayf("LocalPort:                            %s", r->lports[0] ? r->lports : "Any");
        sayf("RemotePort:                           %s", r->rports[0] ? r->rports : "Any");
    }
    sayf("Edge traversal:                       %s", r->edge ? "Yes" : "No");
    if (verbose) {
        sayf("Program:                              %s", r->app[0] ? r->app : "Any");
        sayf("Service:                              %s", r->service[0] ? r->service : "Any");
    }
    sayf("Action:                               %s", r->action ? "Allow" : "Block");
}

static void cmd_rules(int argc, char **argv)
{
    static const char usage[] =
        "Usage: netsh advfirewall firewall add rule name=N dir=in|out action=allow|block [program=PATH]\n"
        "         [protocol=tcp|udp|any] [localport=P] [remoteport=P] [localip=A] [remoteip=A]\n"
        "         [profile=public|private|domain|any] [enable=yes|no] [description=D]\n"
        "       netsh advfirewall firewall delete rule name=N|all [dir=in|out] [profile=..] [program=..]\n"
        "       netsh advfirewall firewall show rule name=N|all [dir=in|out] [profile=..] [verbose]\n"
        "       netsh advfirewall firewall set rule name=N new [enable=yes|no] [action=allow|block] ...";
    if (argc < 5 || !is(argv[4], "rule")) { err(usage); return; }
    Kv *kv = malloc(sizeof(Kv) * MAX_KV);
    NovaFwRule *r = malloc(sizeof(*r));
    if (!kv || !r) { free(kv); free(r); err("Out of memory."); return; }
    int bare_new, n = parse_kv(argc, argv, 5, kv, &bare_new);
    const char *name = kv_get(kv, 0, n, "name");
    UINT32 hr;
    if (!name) { err(usage); goto done; }
    if (is(argv[3], "add")) {
        memset(r, 0, sizeof(*r));
        r->enabled = 1; r->protocol = 256; r->profiles = NOVAFW_ALL; r->dir = 0; r->action = -1;
        const char *why = rule_fields(r, kv, 0, n);
        if (!why && !r->dir) why = "A rule needs dir=in or dir=out.";
        if (!why && r->action < 0) why = "A rule needs action=allow or action=block.";
        if (!why && is(name, "all")) why = "\"all\" is not a name a rule can have.";
        if (why) { err(why); goto done; }
        fw(NOVAFWC_RULE_ADD, r, &hr);
        if (hr) { refused(hr, r->desc, "The rule could not be added."); goto done; }
        say("Ok.");
        say("");
        goto done;
    }
    bool del = is(argv[3], "delete"), show = is(argv[3], "show"), set = is(argv[3], "set");
    if (!del && !show && !set) { err(usage); goto done; }
    int sel = set && bare_new >= 0 ? bare_new : n;          /* (set: the pairs before "new" pick, after it change) */
    bool verbose = kv_get(kv, 0, n, "verbose") != NULL;
    int picked = 0;
    int count = fw(NOVAFWC_RULE_COUNT, NULL, &hr);
    for (int i = (int)count - 1; i >= 0; i--) {             /* (backwards: deleting keeps the earlier indices) */
        memset(r, 0, sizeof(*r));
        r->index = show ? (int)count - 1 - i : i;
        fw(NOVAFWC_RULE_AT, r, &hr);
        if (hr || !rule_picked(r, kv, sel)) continue;
        picked++;
        if (show) show_rule(r, verbose);
        else if (del) {
            fw(NOVAFWC_RULE_DELETE, r, &hr);
            if (hr) { refused(hr, NULL, "The rule could not be deleted."); goto done; }
        } else {
            const char *why = rule_fields(r, kv, sel, n);
            if (why) { err(why); goto done; }
            fw(NOVAFWC_RULE_SET, r, &hr);
            if (hr) { refused(hr, r->desc, "The rule could not be changed."); goto done; }
        }
    }
    if (!picked) { err("No rules match the specified criteria."); goto done; }
    say("");
    if (del) { sayf("Deleted %d rule(s).", picked); }
    else if (set) { sayf("Updated %d rule(s).", picked); }
    say("Ok.");
    say("");
done:
    free(kv);
    free(r);
}

static const char *const g_names[3] = { "Domain", "Private", "Public" };
static const UINT32 g_bits[3] = { NOVAFW_DOMAIN, NOVAFW_PRIVATE, NOVAFW_PUBLIC };

/* Which profiles "allprofiles", "currentprofile", ... name (a bit mask of 1, 2, 4) */
static int which(const char *s)
{
    if (is(s, "allprofiles")) return 7;
    if (is(s, "domainprofile")) return 1;
    if (is(s, "privateprofile")) return 2;
    if (is(s, "publicprofile")) return 4;
    if (is(s, "currentprofile")) {
        UINT32 hr;
        int cur = fw(NOVAFWC_CURRENT, NULL, &hr);
        return cur == NOVAFW_DOMAIN ? 1 : cur == NOVAFW_PRIVATE ? 2 : 4;
    }
    return 0;
}

static void show_profiles(int mask)
{
    for (int i = 0; i < 3; i++) {
        if (!(mask & (1 << i))) continue;
        NovaFwProfile p;
        memset(&p, 0, sizeof(p));
        p.profile = g_bits[i];
        UINT32 hr;
        fw(NOVAFWC_PROFILE_GET, &p, &hr);
        say("");
        sayf("%s Profile Settings:", g_names[i]);
        say("----------------------------------------------------------------------");
        sayf("State                                 %s", p.enabled ? "ON" : "OFF");
        sayf("Firewall Policy                       %s,%s",
             p.block_all ? "BlockInboundAlways" : p.default_in ? "AllowInbound" : "BlockInbound",
             p.default_out ? "AllowOutbound" : "BlockOutbound");
        say("LocalFirewallRules                    N/A (GPO-store only)");
        say("LocalConSecRules                      N/A (GPO-store only)");
        say("InboundUserNotification               Enable");
        sayf("RemoteManagement                      Disable");
        sayf("UnicastResponseToMulticast            %s", p.unicast_off ? "Disable" : "Enable");
    }
    say("Ok.");
    say("");
}

static void advfirewall(int argc, char **argv)
{
    static const char usage[] =
        "Usage: netsh advfirewall firewall add|delete|show|set rule ...\n"
        "       netsh advfirewall set allprofiles|currentprofile|domainprofile|privateprofile|publicprofile state on|off\n"
        "       netsh advfirewall set ...profile firewallpolicy blockinbound|blockinboundalways|allowinbound,allowoutbound|blockoutbound\n"
        "       netsh advfirewall show allprofiles|currentprofile|domainprofile|privateprofile|publicprofile\n"
        "       netsh advfirewall reset";
    if (argc < 3) { err(usage); return; }
    if (is(argv[2], "firewall")) { cmd_rules(argc, argv); return; }
    UINT32 hr;
    if (is(argv[2], "reset")) {
        fw(NOVAFWC_RESTORE_DEFAULTS, NULL, &hr);
        if (hr) { refused(hr, NULL, "The firewall could not be reset."); return; }
        say("Ok.");
        say("");
        return;
    }
    if (is(argv[2], "show")) {
        int m = argc > 3 ? which(argv[3]) : 0;
        if (!m) { err(usage); return; }
        show_profiles(m);
        return;
    }
    if (!is(argv[2], "set") || argc < 6) { err(usage); return; }
    int m = which(argv[3]);
    if (!m) { err(usage); return; }
    for (int i = 0; i < 3; i++) {
        if (!(m & (1 << i))) continue;
        NovaFwProfile p;
        memset(&p, 0, sizeof(p));
        p.profile = g_bits[i];
        fw(NOVAFWC_PROFILE_GET, &p, &hr);
        if (is(argv[4], "state")) {
            if (is(argv[5], "on")) p.enabled = 1;
            else if (is(argv[5], "off")) p.enabled = 0;
            else { err("state must be on or off."); return; }
        } else if (is(argv[4], "firewallpolicy")) {
            char pol[64];
            strncpy(pol, argv[5], sizeof(pol) - 1);
            pol[sizeof(pol) - 1] = 0;
            char *comma = strchr(pol, ',');
            if (!comma) { err("firewallpolicy is inbound,outbound (blockinbound,allowoutbound)."); return; }
            *comma = 0;
            const char *in = pol, *outp = comma + 1;
            if (is(in, "blockinbound")) { p.default_in = 0; p.block_all = 0; }
            else if (is(in, "blockinboundalways")) { p.default_in = 0; p.block_all = 1; }
            else if (is(in, "allowinbound")) { p.default_in = 1; p.block_all = 0; }
            else if (!is(in, "notconfigured")) { err("The inbound policy is not valid."); return; }
            if (is(outp, "allowoutbound")) p.default_out = 1;
            else if (is(outp, "blockoutbound")) p.default_out = 0;
            else if (!is(outp, "notconfigured")) { err("The outbound policy is not valid."); return; }
        } else { err(usage); return; }
        fw(NOVAFWC_PROFILE_SET, &p, &hr);
        if (hr) { refused(hr, NULL, "The profile could not be changed."); return; }
    }
    say("Ok.");
    say("");
}

/* ---------------------------------------------------------------------------
 * netsh interface ipv4: the settings made by hand (Settings > Network has
 * the same; novanet.h)
 * ------------------------------------------------------------------------- */
/* The value of a key=value argument, or NULL when it is not @key's */
static const char *value(const char *a, const char *key)
{
    size_t n = strlen(key);
    return !_strnicmp(a, key, n) && a[n] == '=' ? a + n + 1 : NULL;
}

static int parse_ip(const char *s, unsigned *ip) { return s && inet_pton(AF_INET, s, ip) == 1; }

static const char *ip_text(unsigned ip, char buf[16])
{
    if (!inet_ntop(AF_INET, &ip, buf, 16)) buf[0] = 0;
    return buf;
}

static void show_config(void)
{
    NovaAdapter st;
    NovaNetConfig c;
    char s[16];
    memset(&st, 0, sizeof(st));
    memset(&c, 0, sizeof(c));
    if (NtNovaSockCtl(0, NOVANET_ADAPTER, 0, &st) != (LONG_PTR)sizeof(st) || NtNovaSockCtl(0, NOVANET_CONFIG, 0, &c)) {
        err("The network settings could not be read.");
        return;
    }
    say("\nConfiguration for interface \"Ethernet\"");
    sayf("    DHCP enabled:                         %s", c.manual_ip ? "No" : "Yes");
    if (st.flags & 1) {
        sayf("    IP Address:                           %s", ip_text(st.ip, s));
        sayf("    Subnet Mask:                          %s", ip_text(st.mask, s));
        if (st.gw) sayf("    Default Gateway:                      %s", ip_text(st.gw, s));
    }
    bool first = true;
    for (int i = 0; i < st.dns_count; i++) {
        unsigned ip;
        if (st.dns_v6[i]) continue;
        memcpy(&ip, st.dns[i], 4);
        if (first) sayf("    %s%s", c.manual_dns ? "Statically Configured DNS Servers:    " :
                                                    "DNS servers configured through DHCP:  ", ip_text(ip, s));
        else sayf("                                          %s", ip_text(ip, s));
        first = false;
    }
    if (first) sayf("    %sNone", c.manual_dns || c.manual_ip ? "Statically Configured DNS Servers:    " :
                                                                "DNS servers configured through DHCP:  ");
}

static void interface_ipv4(int argc, char **argv)
{
    static const char usage[] =
        "Usage: netsh interface ipv4 set address [name=]Ethernet [source=]dhcp\n"
        "       netsh interface ipv4 set address [name=]Ethernet [source=]static [address=]IP [mask=]MASK [[gateway=]IP]\n"
        "       netsh interface ipv4 set dnsservers [name=]Ethernet [source=]dhcp | static [address=]IP\n"
        "       netsh interface ipv4 add dnsservers [name=]Ethernet [address=]IP [index=2]\n"
        "       netsh interface ipv4 show config";
    if (argc < 4 || !(is(argv[2], "ipv4") || is(argv[2], "ip"))) { err(usage); return; }
    if (is(argv[3], "show")) { show_config(); return; }
    if (argc < 5 || !(is(argv[3], "set") || is(argv[3], "add"))) { err(usage); return; }
    bool add = is(argv[3], "add"), dns = is(argv[4], "dnsservers") || is(argv[4], "dns");
    if (!dns && (add || !is(argv[4], "address"))) { err(usage); return; }

    /* positional or name=value, in netsh's order */
    static const char *const addr_keys[] = { "name", "source", "address", "mask", "gateway", "gwmetric" };
    static const char *const dns_keys[]  = { "name", "source", "address", "register", "validate" };
    static const char *const add_keys[]  = { "name", "address", "index", "validate" };
    const char *const *keys = add ? add_keys : dns ? dns_keys : addr_keys;
    int nkeys = add ? 4 : dns ? 5 : 6, next = 0;
    const char *val[6] = { 0 };
    for (int i = 5; i < argc; i++) {
        const char *v = NULL;
        int k;
        for (k = 0; k < nkeys && !v; k++) v = value(argv[i], keys[k]);
        if (v) { val[k - 1] = v; continue; }
        if (strchr(argv[i], '=')) { errf("The following command was not found: %s", argv[i]); return; }
        if (next >= nkeys) { err(usage); return; }
        while (next < nkeys && val[next]) next++;
        /* "static 10.0.0.2 ..." with the name left out */
        if (next == 0 && (is(argv[i], "dhcp") || is(argv[i], "static")) && !add) next = 1;
        if (next < nkeys) val[next++] = argv[i];
    }
    if (val[0] && !is(val[0], "Ethernet")) {
        errf("The interface \"%s\" was not found; this PC's adapter is \"Ethernet\".", val[0]);
        return;
    }
    NovaNetConfig c;
    memset(&c, 0, sizeof(c));
    if (NtNovaSockCtl(0, NOVANET_CONFIG, 0, &c)) { err("The network settings could not be read."); return; }
    unsigned ip = 0;
    if (add) {
        const char *a = val[1];
        if (!parse_ip(a, &ip)) { err("The DNS server address is not valid."); return; }
        if (!c.manual_dns) { c.manual_dns = true; c.dns[0] = c.dns[1] = 0; }
        int index = val[2] && val[2][0] >= '0' && val[2][0] <= '9' && !val[2][1] ? val[2][0] - '0' : 0;
        if (index == 1) { c.dns[1] = c.dns[0]; c.dns[0] = ip; }
        else if (!c.dns[0]) c.dns[0] = ip;
        else c.dns[1] = ip;
    } else {
        const char *src = val[1];
        bool dhcp = src && is(src, "dhcp");
        if (!src || (!dhcp && !is(src, "static"))) { err(usage); return; }
        if (dns) {
            c.manual_dns = !dhcp;
            c.dns[0] = c.dns[1] = 0;
            if (!dhcp) {
                if (!val[2] || (!is(val[2], "none") && !parse_ip(val[2], &c.dns[0]))) {
                    err("The DNS server address is not valid.");
                    return;
                }
                if (is(val[2], "none")) c.manual_dns = c.manual_ip;   /* (manual address: no DNS) */
            }
        } else if (dhcp) {
            c.manual_ip = false;
        } else {
            c.manual_ip = true;
            if (!parse_ip(val[2], &c.ip)) { err("The IP address is not valid."); return; }
            if (!parse_ip(val[3], &c.mask)) { err("The subnet mask is not valid."); return; }
            c.gw = 0;
            if (val[4] && !is(val[4], "none") && !parse_ip(val[4], &c.gw)) {
                err("The gateway address is not valid.");
                return;
            }
        }
    }
    LONG_PTR r = NtNovaSockCtl(0, NOVANET_CONFIG, 1, &c);
    if (r > 0) err(c.err);
    else if (r < 0) err("The requested operation requires elevation (Run as administrator): sudo netsh interface ipv4 ...");
}

/* ---------------------------------------------------------------------------
 * netsh wlan: the Wi-Fi adapters, the networks in range, joining one
 * (novawlan.h, as wlanapi.dll asks)
 * ------------------------------------------------------------------------- */
static int wlan_count(void)
{
    LONG_PTR n = NtNovaSockCtl(0, NOVAWLAN_IF, 0, NULL);
    return n > 0 ? (int)n : 0;
}

static const char *wlan_name(int i, char buf[16])
{
    snprintf(buf, 16, i ? "Wi-Fi %d" : "Wi-Fi", i + 1);
    return buf;
}

static const char *mac_text(const unsigned char *m, char buf[18])
{
    snprintf(buf, 18, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    return buf;
}

static const char *radio_text(const NovaWlanBss *b)
{
    static const char *const names[] = { "802.11g", "802.11n", "802.11ac", "802.11ax" };
    return names[b->phy & 3];
}

static const char *band_text(const NovaWlanBss *b) { return b->band == 2 ? "5 GHz" : b->band == 3 ? "6 GHz" : "2.4 GHz"; }

/* The adapter an interface=NAME argument names (-1 if none has it) */
static int wlan_adapter(const char *v)
{
    char name[16];
    for (int a = 0, n = wlan_count(); a < n; a++) if (is(v, wlan_name(a, name))) return a;
    return -1;
}

static void wlan_interfaces(void)
{
    int n = wlan_count();
    if (!n) { say("\nThere is no wireless interface on the system."); return; }
    sayf("\nThere %s %d interface%s on the system:", n == 1 ? "is" : "are", n, n == 1 ? "" : "s");
    for (int i = 0; i < n; i++) {
        NovaWlanIf w;
        char s[18];
        memset(&w, 0, sizeof(w));
        if (NtNovaSockCtl(0, NOVAWLAN_IF, (ULONG_PTR)i, &w) != (LONG_PTR)sizeof(w)) continue;
        say("");
        sayf("    Name                   : %s", wlan_name(i, s));
        sayf("    Description            : %s", w.description);
        sayf("    Physical address       : %s", mac_text(w.mac, s));
        sayf("    Interface type         : Primary");
        sayf("    State                  : %s", w.connected ? "connected" : w.ready ? "disconnected" : "not ready");
        if (w.connected) {
            sayf("    SSID                   : %s", w.bss.ssid);
            sayf("    AP BSSID               : %s", mac_text(w.bss.bssid, s));
            sayf("    Band                   : %s", band_text(&w.bss));
            sayf("    Channel                : %u", w.bss.channel);
            sayf("    Network type           : Infrastructure");
            sayf("    Radio type             : %s", radio_text(&w.bss));
            sayf("    Authentication         : %s", w.bss.auth);
            sayf("    Cipher                 : %s", w.bss.cipher);
            sayf("    Signal                 : %u%% ", w.bss.quality);
            sayf("    Frames sent/received   : %llu/%llu", w.tx_frames, w.rx_frames);
        }
        sayf("    Radio status           : Hardware %s", w.radio & 1 ? "On" : "Off");
        sayf("                             Software %s", w.radio & 2 ? "On" : "Off");
        sayf("    Driver                 : %s (firmware %s)", w.service, w.firmware[0] ? w.firmware : "unknown");
    }
}

/* A new scan's networks (Windows lists its last background scan), one per
 * SSID, with its access points under it when @bssid */
static void wlan_networks(int adapter, bool bssid)
{
    static NovaWlanBss bss[NOVAWLAN_MAX_BSS];
    bool shown[NOVAWLAN_MAX_BSS] = { 0 };
    char s[18];
    int n = (int)NtNovaSockCtl(0, NOVAWLAN_SCAN, (ULONG_PTR)(adapter | NOVAWLAN_MAX_BSS << 8), bss);
    say("");
    sayf("Interface name : %s", wlan_name(adapter, s));
    if (n < 0) { err("The scan failed."); return; }
    int nets = 0, net = 0;
    for (int i = 0; i < n; i++) {
        bool dup = false;
        for (int k = 0; k < i && !dup; k++) dup = !strcmp(bss[k].ssid, bss[i].ssid);
        nets += !dup;
    }
    sayf("There %s %d network%s currently visible.", nets == 1 ? "is" : "are", nets, nets == 1 ? "" : "s");
    for (int i = 0; i < n; i++) {
        if (shown[i]) continue;
        say("");
        sayf("SSID %d : %s", ++net, bss[i].ssid);
        sayf("    Network type            : Infrastructure");
        sayf("    Authentication          : %s", bss[i].auth);
        sayf("    Encryption              : %s", bss[i].cipher);
        for (int k = i, ap = 0; k < n; k++) {
            const NovaWlanBss *c = &bss[k];
            if (shown[k] || strcmp(c->ssid, bss[i].ssid)) continue;
            shown[k] = true;
            if (!bssid) continue;
            sayf("    BSSID %d                 : %s", ++ap, mac_text(c->bssid, s));
            sayf("         Signal             : %u%%  ", c->quality);
            sayf("         Radio type         : %s", radio_text(c));
            sayf("         Band               : %s", band_text(c));
            sayf("         Channel            : %u", c->channel);
        }
    }
}

/* netsh wlan connect name=SSID [key=PASSPHRASE] [user=NAME] [interface=Wi-Fi] |
 * disconnect [interface=Wi-Fi].  Windows' netsh connects to a saved
 * profile; here name is the network's SSID, and a WPA2-Personal network's
 * passphrase or a WPA3-Personal network's password comes with key=,
 * NovaOS's own addition, used for that connection only.  A WPA2- or
 * WPA3-Enterprise network's user name comes with user= and its password
 * with key= (PEAP, MS-CHAPv2: the server's certificate must be from a
 * trusted root), or without key= it signs in with that user's certificate
 * from the personal store (EAP-TLS; certutil -importpfx), the newest one
 * without user= */
static void wlan_connect(int argc, char **argv, bool connect)
{
    static const char usage[] = "Usage: netsh wlan connect [name=]SSID [key=PASSPHRASE] [user=NAME] [interface=Wi-Fi]\n"
                                "       netsh wlan disconnect [interface=Wi-Fi]";
    static const char key_format[] = "A WPA2 passphrase is 8 to 63 characters, or 64 hexadecimal digits; a WPA3 "
                                     "password 8 to 63 characters.";
    const char *ssid = NULL, *key = NULL, *user = NULL;
    int adapter = 0;
    for (int i = 3; i < argc; i++) {
        const char *v;
        if ((v = value(argv[i], "interface"))) {
            if ((adapter = wlan_adapter(v)) < 0) { err("There is no such wireless interface on the system."); return; }
        } else if (connect && ((v = value(argv[i], "name")) || (v = value(argv[i], "ssid")))) ssid = v;
        else if (connect && (v = value(argv[i], "key"))) key = v;
        else if (connect && ((v = value(argv[i], "user")) || (v = value(argv[i], "username")))) user = v;
        else if (connect && !strchr(argv[i], '=') && !ssid) ssid = argv[i];
        else { err(usage); return; }
    }
    if (connect && !ssid) { err(usage); return; }
    if (!wlan_count()) { err("\nThere is no wireless interface on the system."); return; }
    if (key && strlen(key) > (user ? 127u : 64u)) { err(key_format); return; }
    int r;
    if (connect) {
        NovaWlanConnect c;
        memset(&c, 0, sizeof(c));
        copy(c.ssid, ssid, sizeof(c.ssid));
        if (key) copy(c.key, key, sizeof(c.key));
        if (user) copy(c.user, user, sizeof(c.user));
        c.eap = !user ? NOVAWLAN_EAP_NONE : key ? NOVAWLAN_EAP_PEAP : NOVAWLAN_EAP_TLS;
        r = (int)NtNovaSockCtl(0, NOVAWLAN_CONNECT, (ULONG_PTR)adapter, &c);
        SecureZeroMemory(&c, sizeof(c));
    } else r = (int)NtNovaSockCtl(0, NOVAWLAN_DISCONNECT, (ULONG_PTR)adapter, NULL);
    char name[16];
    wlan_name(adapter, name);
    if (!ssid) ssid = "";
    switch (r) {
    case NOVAWLAN_OK:
        if (connect) say("Connection request was completed successfully.");
        else sayf("Disconnection request was completed successfully for interface \"%s\".", name);
        return;
    case NOVAWLAN_NO_NETWORK:   errf("The network \"%s\" is not available to connect.", ssid); return;
    case NOVAWLAN_NEEDS_KEY:    errf("The network \"%s\" is secured: give its passphrase with key=PASSPHRASE.", ssid); return;
    case NOVAWLAN_BAD_KEY:      errf("The network security key isn't correct: \"%s\" did not accept it.", ssid); return;
    case NOVAWLAN_NEEDS_USER:   errf("The network \"%s\" is an Enterprise network: sign in with user=NAME key=PASSWORD, or "
                                     "import a certificate with certutil -importpfx.", ssid); return;
    case NOVAWLAN_NO_CERT:      errf("There is no certificate for that user in the personal store: import one with "
                                     "certutil -importpfx FILE, or sign in to \"%s\" with key=PASSWORD.", ssid); return;
    case NOVAWLAN_CERT_REFUSED: errf("The sign-in server of \"%s\" did not accept the certificate.", ssid); return;
    case NOVAWLAN_UNTRUSTED:    errf("The sign-in server of \"%s\" has a certificate from a root that is not trusted; "
                                     "trust its CA with certutil -addstore root FILE.", ssid); return;
    case NOVAWLAN_KEY_FORMAT:   err(key_format); return;
    case NOVAWLAN_UNSUPPORTED:  errf("The network \"%s\" uses security NovaOS does not support yet (WPA2- and "
                                     "WPA3-Personal and WPA2- and WPA3-Enterprise with CCMP connect; WPA, WEP and "
                                     "WPA3-Enterprise 192-bit do not).", ssid); return;
    case NOVAWLAN_NOT_CONNECTED: errf("The interface \"%s\" is not connected.", name); return;
    case NOVAWLAN_NO_ADAPTER:   err("The wireless interface is not ready."); return;
    default:                    errf("The %s request failed.", connect ? "connection" : "disconnection");
    }
}

static void wlan(int argc, char **argv)
{
    static const char usage[] = "Usage: netsh wlan show interfaces\n"
                                "       netsh wlan show networks [interface=]Wi-Fi [mode=bssid]\n"
                                "       netsh wlan connect [name=]SSID [key=PASSPHRASE] [user=NAME] [interface=Wi-Fi]\n"
                                "       netsh wlan disconnect [interface=Wi-Fi]";
    if (argc >= 3 && (is(argv[2], "connect") || is(argv[2], "disconnect"))) { wlan_connect(argc, argv, is(argv[2], "connect")); return; }
    if (argc < 4 || !is(argv[2], "show")) { err(usage); return; }
    if (is(argv[3], "interfaces") || is(argv[3], "interface")) { wlan_interfaces(); return; }
    if (!is(argv[3], "networks") && !is(argv[3], "network")) { err(usage); return; }
    bool bssid = false;
    int adapter = 0;
    for (int i = 4; i < argc; i++) {
        const char *v;
        if ((v = value(argv[i], "mode"))) bssid = is(v, "bssid");
        else if ((v = value(argv[i], "interface"))) {
            if ((adapter = wlan_adapter(v)) < 0) { err("There is no such wireless interface on the system."); return; }
        } else { err(usage); return; }
    }
    if (!wlan_count()) { err("\nThere is no wireless interface on the system."); return; }
    wlan_networks(adapter, bssid);
}

int main(int argc, char **argv)
{
    if (argc > 1 && is(argv[1], "advfirewall")) advfirewall(argc, argv);
    else if (argc > 1 && (is(argv[1], "interface") || is(argv[1], "int"))) interface_ipv4(argc, argv);
    else if (argc > 1 && is(argv[1], "wlan")) wlan(argc, argv);
    else err("Usage: netsh interface ipv4 set address|dnsservers ... | add dnsservers ... | show config\n"
             "       netsh wlan show interfaces | networks [mode=bssid]\n"
             "       netsh wlan connect name=SSID [key=PASSPHRASE] [user=NAME] | disconnect\n"
             "       netsh advfirewall firewall add|delete|show|set rule ... | set|show ...profile ... | reset");
    return g_failed;
}
