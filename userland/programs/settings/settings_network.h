/* IP Helper provides status. The TCP/IP service owns live and saved settings. */
#pragma once

#include <shellapi.h>
#include <stdlib.h>
#include <wchar.h>
#include <ws2tcpip.h>
#include "../../../include/nova_tcpip_config.h"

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
static struct {
    bool editing, manual;
    int focus;
    char fields[SETTINGS_NET_FIELDS][16];
    char error[96];
    HANDLE applying;
} ethernet;

static DWORD ethernet_control(DWORD operation, void *input, DWORD input_size,
                              void *output, DWORD output_size)
{
    HANDLE device = CreateFileW(NOVA_TCPIP_DEVICE, GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (device == INVALID_HANDLE_VALUE) return GetLastError();
    DWORD size;
    BOOL ok = DeviceIoControl(device, operation, input, input_size, output, output_size, &size, NULL);
    DWORD error = !ok ? GetLastError() : size != output_size ? ERROR_INVALID_DATA : ERROR_SUCCESS;
    CloseHandle(device);
    return error;
}

static int ethernet_apply_command(int argc, char **argv)
{
    if (argc != 2 + 1 + SETTINGS_NET_FIELDS) return ERROR_INVALID_PARAMETER;
    uint32_t values[1 + SETTINGS_NET_FIELDS];
    for (unsigned i = 0; i < ARRAYSIZE(values); i++) {
        const char *arg = argv[i + 2];
        if (strlen(arg) != 8 || strspn(arg, "0123456789abcdef") != 8) return ERROR_INVALID_PARAMETER;
        values[i] = (uint32_t)strtoul(arg, NULL, 16);
    }
    NovaTcpipSettings request = {
        .manual_ip = values[0], .ip = values[1], .mask = values[2], .gateway = values[3],
        .dns = {values[4], values[5]},
    };
    return (int)ethernet_control(NOVA_TCPIP_APPLY, &request, sizeof(request), NULL, 0);
}

static void ethernet_begin(void)
{
    NovaTcpipStatus status;
    if (ethernet_control(NOVA_TCPIP_QUERY, NULL, 0, &status, sizeof(status))) {
        strcpy(ethernet.error, "Ethernet settings are unavailable.");
        return;
    }
    ethernet.editing = true;
    ethernet.manual = status.saved.manual_ip != 0;
    ethernet.focus = ethernet.manual ? 0 : 3;
    ethernet.error[0] = 0;
    const uint32_t addresses[] = {
        ethernet.manual ? status.saved.ip : status.live_ip,
        ethernet.manual ? status.saved.mask : status.live_mask,
        ethernet.manual ? status.saved.gateway : status.live_gateway,
        status.saved.dns[0], status.saved.dns[1],
    };
    for (unsigned i = 0; i < ARRAYSIZE(addresses); i++) {
        ethernet.fields[i][0] = 0;
        if (addresses[i]) inet_ntop(AF_INET, &addresses[i], ethernet.fields[i], sizeof(ethernet.fields[i]));
    }
}

static void ethernet_save(HWND owner)
{
    uint32_t ip[SETTINGS_NET_FIELDS] = {0};
    for (int i = 0; i < SETTINGS_NET_FIELDS; i++) {
        if (!SettingsNetworkFieldShown(ethernet.manual, i) || !ethernet.fields[i][0]) continue;
        if (inet_pton(AF_INET, ethernet.fields[i], &ip[i]) != 1) {
            snprintf(ethernet.error, sizeof(ethernet.error), "The %s is not a valid IPv4 address.",
                     SettingsNetworkFieldLabel(i));
            ethernet.focus = i;
            return;
        }
    }
    NovaTcpipSettings request = {
        .manual_ip = ethernet.manual, .ip = ip[0], .mask = ip[1], .gateway = ip[2], .dns = {ip[3], ip[4]},
    };
    NovaTcpipValidation check;
    DWORD error = ethernet_control(NOVA_TCPIP_VALIDATE, &request, sizeof(request), &check, sizeof(check));
    if (error) {
        strcpy(ethernet.error, "Ethernet settings are unavailable.");
        return;
    }
    if (check.error[0]) {
        snprintf(ethernet.error, sizeof(ethernet.error), "%s", check.error);
        return;
    }
    ethernet.error[0] = 0;
    error = ethernet_control(NOVA_TCPIP_APPLY, &request, sizeof(request), NULL, 0);
    if (!error) {
        ethernet.editing = false;
        return;
    }
    if (error != ERROR_ACCESS_DENIED) {
        strcpy(ethernet.error, "Ethernet settings could not be applied.");
        return;
    }

    WCHAR image[MAX_PATH], args[96];
    DWORD length = GetModuleFileNameW(NULL, image, ARRAYSIZE(image));
    swprintf(args, ARRAYSIZE(args), L"--apply-ethernet %08lx %08lx %08lx %08lx %08lx %08lx",
             (unsigned long)request.manual_ip, (unsigned long)ip[0], (unsigned long)ip[1],
             (unsigned long)ip[2], (unsigned long)ip[3], (unsigned long)ip[4]);
    SHELLEXECUTEINFOW launch = {
        .cbSize = sizeof(launch), .fMask = SEE_MASK_NOCLOSEPROCESS, .hwnd = owner,
        .lpVerb = L"runas", .lpFile = image, .lpParameters = args, .nShow = SW_HIDE,
    };
    if (length && length < ARRAYSIZE(image) && ShellExecuteExW(&launch) && launch.hProcess)
        ethernet.applying = launch.hProcess;
    else if (!length || length >= ARRAYSIZE(image) || GetLastError() != ERROR_CANCELLED)
        strcpy(ethernet.error, "Ethernet settings could not be applied.");
}

static bool ethernet_poll(void)
{
    if (!ethernet.applying || WaitForSingleObject(ethernet.applying, 0) == WAIT_TIMEOUT) return false;
    DWORD result;
    if (GetExitCodeProcess(ethernet.applying, &result) && !result) ethernet.editing = false;
    else strcpy(ethernet.error, "Ethernet settings could not be applied.");
    CloseHandle(ethernet.applying);
    ethernet.applying = NULL;
    return true;
}

static void ethernet_click(HWND owner, int x, int y, int w, int mx, int my)
{
    if (ethernet.applying) return;
    if (!ethernet.editing) {
        if (!network.unavailable && network.state != NOVA_WM_NET_ABSENT &&
            inside(SettingsNetworkEdit(x, y, w), mx, my)) ethernet_begin();
        return;
    }
    for (int i = 0; i < 2; i++) {
        if (!inside(SettingsNetworkChip(x, y, i), mx, my)) continue;
        ethernet.manual = i == 1;
        if (!SettingsNetworkFieldShown(ethernet.manual, ethernet.focus)) ethernet.focus = 3;
        return;
    }
    for (int i = 0; i < SETTINGS_NET_FIELDS; i++) {
        if (SettingsNetworkFieldShown(ethernet.manual, i) &&
            inside(SettingsNetworkBox(ethernet.manual, x, y, w, i), mx, my)) {
            ethernet.focus = i;
            return;
        }
    }
    if (inside(SettingsNetworkSave(ethernet.manual, x, y), mx, my)) ethernet_save(owner);
    else if (inside(SettingsNetworkCancel(ethernet.manual, x, y), mx, my)) ethernet.editing = false;
}

static bool ethernet_key(HWND owner, WPARAM key)
{
    if (!ethernet.editing || ethernet.applying) return false;
    if (key == VK_ESCAPE) ethernet.editing = false;
    else if (key == VK_RETURN) ethernet_save(owner);
    else if (key == VK_TAB || key == VK_UP || key == VK_DOWN) {
        int direction = (key == VK_UP || (key == VK_TAB && GetKeyState(VK_SHIFT) < 0)) ? -1 : 1;
        do {
            ethernet.focus = (ethernet.focus + direction + SETTINGS_NET_FIELDS) % SETTINGS_NET_FIELDS;
        } while (!SettingsNetworkFieldShown(ethernet.manual, ethernet.focus));
    } else return false;
    return true;
}

static bool ethernet_char(WPARAM ch)
{
    if (!ethernet.editing || ethernet.applying) return false;
    char *input = ethernet.fields[ethernet.focus];
    size_t length = strlen(input);
    if (ch == '\b' && length) input[length - 1] = 0;
    else if (((ch >= '0' && ch <= '9') || ch == '.') && length + 1 < sizeof(ethernet.fields[0])) {
        input[length] = (char)ch;
        input[length + 1] = 0;
    } else return false;
    ethernet.error[0] = 0;
    return true;
}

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
    if (ethernet.editing) return SettingsNetworkEndY(ethernet.manual, 0) + 60;
    return 88 + (network.count ? (int)network.count * 50 - 6 : GDI_FONT_H);
}

static void paint_ethernet_button(GdiRect r, const char *label, bool primary)
{
    GdiRoundRect(r, 6, primary ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
    if (!primary) GdiRoundBorderAlpha(r, 6, GDI_WHITE, 18);
    GdiTextCenter(r.x, r.y + (r.h - GDI_FONT_H) / 2, r.w, label, primary ? RGB(0, 0, 0) : UI_TEXT);
}

static void paint_ethernet_form(int x, int y, int w)
{
    GdiTextBold(x, y + 88, "IP assignment", UI_TEXT);
    for (int i = 0; i < 2; i++) {
        GdiRect chip = SettingsNetworkChip(x, y, i);
        bool selected = ethernet.manual == (i == 1);
        GdiRoundRect(chip, 6, selected ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
        GdiTextCenter(chip.x, chip.y + 8, chip.w, i ? "Manual" : "Automatic (DHCP)",
                      selected ? GDI_WHITE : UI_TEXT);
    }
    for (int i = 0; i < SETTINGS_NET_FIELDS; i++) {
        if (!SettingsNetworkFieldShown(ethernet.manual, i)) continue;
        int row = SettingsNetworkRowY(ethernet.manual, y, i);
        GdiRoundRect(SETTINGS_RECT(x, row, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
        GdiTextT(x + 16, row + 14, SettingsNetworkFieldLabel(i), UI_TEXT);
        GdiRect box = SettingsNetworkBox(ethernet.manual, x, y, w, i);
        GdiRoundRect(box, 6, UI_BG, GDI_TRANSPARENT);
        bool focused = i == ethernet.focus;
        GdiRoundBorderAlpha(box, 6, focused ? UI_ACCENT : GDI_WHITE, focused ? 200 : 30);
        GdiTextT(box.x + 10, box.y + (box.h - GDI_FONT_H) / 2, ethernet.fields[i], UI_TEXT);
        if (focused)
            GdiFillRect(SETTINGS_RECT(box.x + 11 + GdiTextW(ethernet.fields[i]), box.y + 7, 2, box.h - 14),
                        UI_ACCENT);
    }
    int end = SettingsNetworkEndY(ethernet.manual, y);
    GdiTextT(x, end, ethernet.manual ? "Leave the DNS servers blank for none." :
                                      "Leave the DNS servers blank to get them from DHCP.", UI_TEXT2);
    paint_ethernet_button(SettingsNetworkSave(ethernet.manual, x, y), "Save", true);
    paint_ethernet_button(SettingsNetworkCancel(ethernet.manual, x, y), "Cancel", false);
    if (ethernet.applying) GdiTextT(x + 228, end + 36, "Applying Ethernet settings...", UI_TEXT2);
    else if (ethernet.error[0]) GdiTextT(x + 228, end + 36, ethernet.error, RGB(224, 96, 96));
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

    if (ethernet.editing) {
        paint_ethernet_form(x, y, w);
        return;
    }
    paint_ethernet_button(SettingsNetworkEdit(x, y, w), "Edit", false);
    if (ethernet.error[0]) GdiTextT(x + 16, y + 76, ethernet.error, RGB(224, 96, 96));
    for (unsigned i = 0; i < network.count; ++i) {
        int row = y + 88 + (int)i * 50;
        int split = w / 2;
        GdiRoundRect(SETTINGS_RECT(x, row, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
        settings_draw_column(SETTINGS_RECT(x + 16, row + 14, split - 24, 20),
                             network.rows[i].label, UI_TEXT, DT_LEFT);
        settings_draw_column(SETTINGS_RECT(x + split + 8, row + 14, w - split - 24, 20),
                             network.rows[i].value, UI_TEXT2, DT_RIGHT);
    }
}
