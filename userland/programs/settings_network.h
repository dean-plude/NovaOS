/* The Settings process reads Ethernet status through IP Helper. */
#pragma once

#include <winsock2.h>

typedef struct {
    struct sockaddr *address;
    INT length;
} NetworkSocketAddress;

typedef struct NetworkAddress {
    ULONGLONG alignment;
    struct NetworkAddress *next;
    NetworkSocketAddress socket;
} NetworkAddress;

typedef struct NetworkUnicast {
    ULONGLONG alignment;
    struct NetworkUnicast *next;
    NetworkSocketAddress socket;
    INT prefix_origin, suffix_origin, dad_state;
    ULONG valid_lifetime, preferred_lifetime, lease_lifetime;
    BYTE prefix_length;
} NetworkUnicast;

typedef struct NetworkDnsSuffix {
    struct NetworkDnsSuffix *next;
    WCHAR text[256];
} NetworkDnsSuffix;

/* IP_ADAPTER_ADDRESSES_LH, also returned to WoW64 callers. */
typedef struct NetworkAdapter {
    ULONGLONG alignment;
    struct NetworkAdapter *next;
    char *name;
    NetworkUnicast *unicast;
    NetworkAddress *anycast, *multicast, *dns;
    WCHAR *dns_suffix, *description, *friendly_name;
    BYTE mac[8];
    ULONG mac_length, flags, mtu, type;
    INT oper_status;
    ULONG ipv6_index, zone_indices[16];
    void *prefix;
    ULONG64 transmit_speed, receive_speed;
    NetworkAddress *wins, *gateway;
    ULONG ipv4_metric, ipv6_metric;
    ULONG64 luid;
    NetworkSocketAddress dhcpv4;
    ULONG compartment;
    GUID guid;
    INT connection_type, tunnel_type;
    NetworkSocketAddress dhcpv6;
    BYTE duid[130];
    ULONG duid_length, iaid;
    NetworkDnsSuffix *suffixes;
} NetworkAdapter;

enum {
    NETWORK_ETHERNET = 6, NETWORK_LINK_UP = 1, NETWORK_DHCPV4 = 4,
    NETWORK_DHCP_ORIGIN = 3,
    NETWORK_INCLUDE_GATEWAYS = 0x80, NETWORK_SKIP_ANYCAST_MULTICAST = 0x06,
};

typedef ULONG (WINAPI *ReadAdapters)(ULONG, ULONG, PVOID, PVOID, PULONG);
typedef struct {
    unsigned state, dot, count;
    bool unavailable;
    NovaWmSettingsNetworkRow rows[NOVA_WM_SETTINGS_NETWORK_ROWS];
} NetworkPage;

static NetworkPage network;
static HMODULE network_iphelper;
static ReadAdapters network_read_adapters;
static int network_root_count = -1;

static int read_network_roots(void)
{
    HMODULE crypt = LoadLibraryW(L"C:\\Windows\\System32\\crypt32.dll");
    if (!crypt) return -1;
    HANDLE (WINAPI *open_store)(ULONG_PTR, LPCWSTR) = (void *)GetProcAddress(crypt, "CertOpenSystemStoreW");
    const void *(WINAPI *next_cert)(HANDLE, const void *) = (void *)GetProcAddress(crypt, "CertEnumCertificatesInStore");
    BOOL (WINAPI *close_store)(HANDLE, DWORD) = (void *)GetProcAddress(crypt, "CertCloseStore");
    int count = -1;
    HANDLE root = open_store && next_cert && close_store ? open_store(0, L"ROOT") : NULL;
    if (root) {
        count = 0;
        for (const void *cert = next_cert(root, NULL); cert; cert = next_cert(root, cert)) ++count;
        close_store(root, 0);
    }
    FreeLibrary(crypt);
    return count;
}

static void start_network(void)
{
    if (!network_iphelper) {
        network_iphelper = LoadLibraryW(L"C:\\Windows\\System32\\iphlpapi.dll");
        if (network_iphelper)
            network_read_adapters = (ReadAdapters)GetProcAddress(network_iphelper, "GetAdaptersAddresses");
    }
    network_root_count = read_network_roots();
}

static void network_row(NetworkPage *page, const char *label, const char *value)
{
    if (page->count >= NOVA_WM_SETTINGS_NETWORK_ROWS) return;
    NovaWmSettingsNetworkRow *row = &page->rows[page->count++];
    snprintf(row->label, sizeof(row->label), "%s", label);
    snprintf(row->value, sizeof(row->value), "%s", value);
}

static void network_utf8(LPCWSTR input, char out[128])
{
    out[0] = 0;
    if (!input) return;
    WCHAR clipped[128];
    lstrcpynW(clipped, input, 128);
    if (!WideCharToMultiByte(CP_UTF8, 0, clipped, -1, out, 128, NULL, NULL)) out[0] = 0;
}

static bool network_address(NetworkSocketAddress socket, char text[64])
{
    if (!socket.address || socket.length < (int)sizeof(socket.address->sa_family)) return false;
    int family = socket.address->sa_family;
    const void *bytes;
    if (family == AF_INET && socket.length >= (int)sizeof(struct sockaddr_in))
        bytes = &((const struct sockaddr_in *)socket.address)->sin_addr;
    else if (family == AF_INET6 && socket.length >= (int)sizeof(struct sockaddr_in6))
        bytes = &((const struct sockaddr_in6 *)socket.address)->sin6_addr;
    else return false;
    WCHAR wide[64];
    return InetNtopW(family, bytes, wide, 64) &&
           WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, 64, NULL, NULL) != 0;
}

static void network_list_append(char list[128], const char *value)
{
    size_t used = strlen(list), added = strlen(value);
    if (added && used + (used ? 2 : 0) + added < 128)
        snprintf(list + used, 128 - used, "%s%s", used ? ", " : "", value);
}

static void describe_adapter(NetworkPage *page, const NetworkAdapter *adapter)
{
    char text[128];
    network_utf8(adapter->description, text);
    network_row(page, "Adapter", text[0] ? text : "Ethernet");
    char mac[24] = {0};
    unsigned limit = adapter->mac_length < sizeof(adapter->mac) ? adapter->mac_length : sizeof(adapter->mac);
    for (unsigned i = 0; i < limit; ++i)
        snprintf(mac + i * 3, sizeof(mac) - i * 3, i ? "-%02X" : "%02X", adapter->mac[i]);
    if (mac[0]) network_row(page, "Physical address (MAC)", mac);

    const NetworkUnicast *ipv4 = NULL;
    ULONG lease = 0;
    for (const NetworkUnicast *entry = adapter->unicast; entry; entry = entry->next) {
        char address[64];
        if (!network_address(entry->socket, address)) continue;
        if (!ipv4 && entry->socket.address->sa_family == AF_INET) ipv4 = entry;
        if (entry->socket.address->sa_family == AF_INET6 && entry->prefix_origin == NETWORK_DHCP_ORIGIN) {
            network_row(page, "IPv6 address (DHCPv6)", address);
            if (entry->valid_lifetime > lease) lease = entry->valid_lifetime;
        }
    }
    if (lease) {
        if (lease == 0xffffffffu) strcpy(text, "Does not expire");
        else snprintf(text, sizeof(text), "Expires in %lu min %lu s (renewed before then)", lease / 60, lease % 60);
        network_row(page, "DHCPv6 lease", text);
    }

    char suffixes[128] = {0};
    for (const NetworkDnsSuffix *suffix = adapter->suffixes; suffix; suffix = suffix->next) {
        network_utf8(suffix->text, text);
        network_list_append(suffixes, text);
    }
    if (!suffixes[0]) network_utf8(adapter->dns_suffix, suffixes);
    if (suffixes[0]) network_row(page, "DNS suffix search list", suffixes);

    bool link = adapter->oper_status == NETWORK_LINK_UP;
    page->state = !link ? NOVA_WM_NET_DOWN : ipv4 ? NOVA_WM_NET_READY : lease ? NOVA_WM_NET_IPV6 : NOVA_WM_NET_WAITING;
    page->dot = !link ? 0 : ipv4 || lease ? 2 : 1;
    if (!ipv4) return;

    char address[64];
    if (network_address(ipv4->socket, address))
        network_row(page, adapter->flags & NETWORK_DHCPV4 ? "IPv4 address (DHCP)" : "IPv4 address (manual)", address);
    unsigned bits = ipv4->prefix_length;
    if (bits <= 32) {
        ULONG mask = bits ? 0xffffffffu << (32 - bits) : 0;
        snprintf(text, sizeof(text), "%lu.%lu.%lu.%lu", mask >> 24, (mask >> 16) & 255,
                 (mask >> 8) & 255, mask & 255);
        network_row(page, "Subnet mask", text);
    }
    const NetworkAddress *gateway = adapter->gateway;
    network_row(page, "Default gateway", gateway && network_address(gateway->socket, address) ? address : "None");
    char dns[128] = {0};
    for (const NetworkAddress *entry = adapter->dns; entry; entry = entry->next)
        if (network_address(entry->socket, address)) network_list_append(dns, address);
    network_row(page, "DNS servers", dns[0] ? dns : "None");
    if (network_root_count >= 0) {
        snprintf(text, sizeof(text), "%d", network_root_count);
        network_row(page, "Trusted root certificates (HTTPS)", text);
    }
}

static bool refresh_network(void)
{
    NetworkPage next = {0};
    ULONG size = 0;
    ULONG flags = NETWORK_INCLUDE_GATEWAYS | NETWORK_SKIP_ANYCAST_MULTICAST;
    ULONG error = network_read_adapters ? network_read_adapters(AF_UNSPEC, flags, NULL, NULL, &size)
                                        : ERROR_NOT_SUPPORTED;
    if (error == ERROR_BUFFER_OVERFLOW && size) {
        NetworkAdapter *adapters = HeapAlloc(GetProcessHeap(), 0, size);
        if (adapters) {
            error = network_read_adapters(AF_UNSPEC, flags, NULL, adapters, &size);
            if (error == ERROR_SUCCESS) {
                const NetworkAdapter *chosen = NULL;
                for (const NetworkAdapter *entry = adapters; entry; entry = entry->next) {
                    if (entry->type != NETWORK_ETHERNET) continue;
                    if (!chosen || entry->oper_status == NETWORK_LINK_UP) chosen = entry;
                    if (entry->oper_status == NETWORK_LINK_UP) break;
                }
                if (chosen) describe_adapter(&next, chosen);
            }
            HeapFree(GetProcessHeap(), 0, adapters);
        }
    }
    next.unavailable = error != ERROR_SUCCESS && error != ERROR_NO_DATA;
    bool changed = memcmp(&network, &next, sizeof(network)) != 0;
    network = next;
    return changed;
}

static int network_height(void)
{
    return 88 + (network.count ? (int)network.count * 50 - 6 : GDI_FONT_H);
}

static void network_column(GdiRect r, const char *text, GdiColor color, UINT align)
{
    WCHAR wide[128];
    if (!MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, 128)) return;
    RECT physical = bounds(r);
    SetTextColor(dc, color);
    DrawTextW(dc, wide, -1, &physical, align | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}

static void paint_network(int x, int y, int w)
{
    static const char *const states[] = {
        "No network adapter found", "Disconnected (no link)", "Connecting (waiting for DHCP)...",
        "Connected (IPv6, DHCPv6)", "Connected",
    };
    static const COLORREF dots[] = {RGB(208, 64, 64), RGB(232, 168, 32), RGB(46, 184, 92)};
    GdiRoundRect(SETTINGS_RECT(x, y, w, 72), 8, UI_CARD, GDI_TRANSPARENT);
    GdiTextBold(x + 16, y + 14, "Ethernet", UI_TEXT);
    GdiRoundRect(SETTINGS_RECT(x + 16, y + 44, 10, 10), 5, dots[network.dot], GDI_TRANSPARENT);
    GdiTextT(x + 34, y + 40, network.unavailable ? "Network information unavailable" : states[network.state], UI_TEXT2);
    if (network.unavailable) return;
    if (network.state == NOVA_WM_NET_ABSENT) {
        GdiTextT(x, y + 88, "Plug in a network cable, or add a network adapter (Device Manager lists the ones found).",
                 UI_TEXT2);
        return;
    }

    /* IP Helper on NovaOS exposes adapter status and read-only address data. */
    GdiRect edit = SETTINGS_RECT(x + w - 16 - 96, y + 20, 96, 32);
    GdiRoundRect(edit, 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundBorderAlpha(edit, 6, GDI_WHITE, 18);
    GdiTextCenter(edit.x, edit.y + 8, edit.w, "Edit", UI_TEXT3);
    for (unsigned i = 0; i < network.count; ++i) {
        int row = y + 88 + (int)i * 50;
        int split = w / 2;
        GdiRoundRect(SETTINGS_RECT(x, row, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
        network_column(SETTINGS_RECT(x + 16, row + 14, split - 24, 20), network.rows[i].label, UI_TEXT, DT_LEFT);
        network_column(SETTINGS_RECT(x + split + 8, row + 14, w - split - 24, 20), network.rows[i].value, UI_TEXT2, DT_RIGHT);
    }
}
