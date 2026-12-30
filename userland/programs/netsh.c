/*
 * netsh.exe — netsh advfirewall: the firewall from the command line, as
 * installers and scripts drive Windows' (kernel/net/firewall.c)
 *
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
 * match the specified criteria.").  Changes need an administrator (in the
 * Terminal: sudo netsh ...).  netsh interface and netsh wlan are still the
 * Terminal's own (kernel/apps/terminal.c).
 */

#include <windows.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <novafw.h>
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

/* Ask the firewall (novafw.h); *hr is an HRESULT, 0 if it did */
static int fw(UINT32 op, void *req, UINT32 *hr)
{
    UINT32 r = (UINT32)(ULONG_PTR)NtNovaSockCtl(0, NOVAFW_FW, (ULONG_PTR)op, req);
    *hr = r >= 0x80000000u ? r : 0;
    return *hr ? 0 : (int)r;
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

int main(int argc, char **argv)
{
    if (argc > 1 && is(argv[1], "advfirewall")) { advfirewall(argc, argv); return g_failed; }
    err("Usage: netsh advfirewall firewall|set|show|reset ...\n"
        "       (netsh interface and netsh wlan are commands of the Terminal)");
    return g_failed;
}
