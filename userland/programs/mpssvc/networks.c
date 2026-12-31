/*
 * networks.c — the network list, which says which profile is in force
 *
 * A network is known by its gateway's address on the wire.  One seen for
 * the first time is Public, and a question whether this PC should be
 * discoverable on it (Yes makes it Private) waits until the person opens
 * the tray's network icon, as on Windows 11 (Settings' newnet.c shows it).
 *
 * Where it is kept (as Windows keeps it):
 *   HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\NetworkList
 *       Profiles\{GUID}  ProfileName, Description, Category (0 public, 1
 *           private, 2 domain), NameType (6 wired), Managed,
 *           QuestionWaits (NovaOS's own: 1 until it is answered, so that a
 *           cable pulled or an address renewed before that does not lose it)
 *       Signatures\Unmanaged\SIGNATURE  ProfileGuid, DefaultGatewayMac,
 *           Description, FirstNetwork (the signature: the gateway's MAC)
 *   HKLM\SYSTEM\CurrentControlSet\Control\Network\NewNetworkWindowOff:
 *       when the key exists, new networks do not ask (Windows' switch)
 */
#include "mpssvc.h"

#define LIST "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\NetworkList"
#define NO_QUESTION "SYSTEM\\CurrentControlSet\\Control\\Network\\NewNetworkWindowOff"

static NovaFwNetwork g_net;                   /* the one the adapter is on */
static char          g_sig[16];               /* its signature ("" none) */
static NovaAdapter   g_adapter;

const NovaAdapter *NetworksAdapter(void) { return &g_adapter; }

unsigned NetworksProfile(void)
{
    if (!g_net.connected) return NOVAFW_PUBLIC;
    return g_net.category == 2 ? NOVAFW_DOMAIN : g_net.category == 1 ? NOVAFW_PRIVATE : NOVAFW_PUBLIC;
}

static const char *category_name(int c) { return c == 1 ? "Private" : c == 2 ? "Domain" : "Public"; }

static void profile_key(char *out, int cap) { snprintf(out, (size_t)cap, LIST "\\Profiles\\%s", g_net.guid); }

/* the question was answered, or put away */
static void answered(void)
{
    char key[200];
    if (!g_net.prompt) return;
    g_net.prompt = 0;
    profile_key(key, sizeof(key));
    RegSetNum(key, "QuestionWaits", 0);
}

static void add(const char *sig_key, const unsigned char mac[6])
{
    char id[40], key[200], name[64] = "Network";
    int n = RegCountKeys(LIST "\\Profiles");
    if (n) snprintf(name, sizeof(name), "Network %d", n + 1);
    NewId(id);
    snprintf(key, sizeof(key), LIST "\\Profiles\\%s", id);
    RegSetText(key, "ProfileName", name);
    RegSetText(key, "Description", name);
    RegSetNum(key, "Managed", 0);
    RegSetNum(key, "Category", 0);
    RegSetNum(key, "NameType", 6);                /* wired */
    RegSetNum(key, "CategoryType", 0);
    RegSetNum(key, "QuestionWaits", 1);
    RegSetText(sig_key, "ProfileGuid", id);
    RegSetText(sig_key, "Description", name);
    RegSetText(sig_key, "FirstNetwork", name);
    RegSetNum(sig_key, "Source", 8);
    RegSetBytes(sig_key, "DefaultGatewayMac", mac, 6);
    Say("[FIREWALL] new network \"%s\" %s: Public", name, id);
}

static void joined(const char *sig)
{
    char key[200];
    DWORD c = 0;
    snprintf(key, sizeof(key), LIST "\\Signatures\\Unmanaged\\%s", sig);
    if (!RegHas(key)) add(key, g_adapter.gw_mac);
    memset(&g_net, 0, sizeof(g_net));
    RegGetText(key, "ProfileGuid", g_net.guid, sizeof(g_net.guid));
    profile_key(key, sizeof(key));
    if (RegGetNum(key, "Category", &c) && c <= 2) g_net.category = (int)c;
    if (!RegGetText(key, "ProfileName", g_net.name, sizeof(g_net.name))) strcpy(g_net.name, "Network");
    memcpy(g_net.gw_mac, g_adapter.gw_mac, 6);
    g_net.connected = 1;
    g_net.prompt = RegGetNum(key, "QuestionWaits", &c) && c && !RegHas(NO_QUESTION);
    strcpy(g_sig, sig);
}

bool NetworksLook(void)
{
    static bool looked;
    NovaAdapter a;
    unsigned was = NetworksProfile();
    if (NtNovaSockCtl(0, NOVANET_ADAPTER, 0, &a) != (LONG_PTR)sizeof(a)) memset(&a, 0, sizeof(a));
    bool up = (a.flags & 1) && a.gw;
    if (!(a.flags & 1)) a.ip = a.mask = a.gw = 0;
    bool moved = !looked || a.ip != g_adapter.ip || a.mask != g_adapter.mask || a.gw != g_adapter.gw ||
                 a.ip6_count != g_adapter.ip6_count || memcmp(a.ip6, g_adapter.ip6, sizeof(a.ip6));
    looked = true;
    g_adapter = a;
    if (!up) {
        g_net.connected = 0;
        g_sig[0] = 0;
    } else if (a.gw_known) {              /* (until the gateway answers: an unidentified network, Public) */
        char sig[16], key[200];
        DWORD c;
        snprintf(sig, sizeof(sig), "%02X%02X%02X%02X%02X%02X", a.gw_mac[0], a.gw_mac[1], a.gw_mac[2], a.gw_mac[3], a.gw_mac[4], a.gw_mac[5]);
        profile_key(key, sizeof(key));
        if (strcmp(sig, g_sig)) joined(sig);
        else if (RegGetNum(key, "Category", &c) && c <= 2 && (int)c != g_net.category) {
            g_net.category = (int)c;      /* (an administrator, a script) */
            Say("[FIREWALL] network \"%s\" is now %s", g_net.name, category_name(g_net.category));
        }
    }
    return moved || NetworksProfile() != was;
}

unsigned NetworksAsk(NovaFwAsk *q)
{
    char key[200];
    switch (q->op) {
    case NOVAFWC_CURRENT: q->result = (int)NetworksProfile(); return 0;
    case NOVAFWC_NETWORK_GET: q->u.network = g_net; return 0;
    case NOVAFWC_NETWORK_ASKED: answered(); return 0;
    case NOVAFWC_NETWORK_SET:
        if (!g_net.connected || !g_net.guid[0] || q->u.network.category < 0 || q->u.network.category > 1) return NOVAWFP_E_NOT_FOUND;
        g_net.category = q->u.network.category;
        answered();
        profile_key(key, sizeof(key));
        RegSetNum(key, "Category", (DWORD)g_net.category);
        Say("[FIREWALL] network \"%s\" set to %s", g_net.name, category_name(g_net.category));
        return 0;
    default: return NOVAWFP_E_INVALID_PARAMETER;
    }
}
