/* The Firewall page reads and changes the same Win32 policy as netsh. */
#pragma once

#include <netfw.h>
#include <netlistmgr.h>

static void firewall_circle(int x, int y, int radius, GdiColor color)
{
    GdiRoundRect(SETTINGS_RECT(x - radius, y - radius, radius * 2, radius * 2),
                 radius, color, GDI_TRANSPARENT);
}

#define GdiFillCircle firewall_circle
#define UiPaintButton paint_ethernet_button
#define UI_ACCENT_BG GDI_C(0x00, 0x5a, 0x9e)
#include "../../kernel/apps/settings_firewall.inc"
#undef UI_ACCENT_BG
#undef UiPaintButton
#undef GdiFillCircle

typedef enum { FIREWALL_PROFILE, FIREWALL_RULE, FIREWALL_CATEGORY, FIREWALL_RESTORE } FirewallEditKind;
typedef struct {
    FirewallEditKind kind;
    unsigned index, value;
    uint32_t signature;
    GUID network;
} FirewallEdit;

static NovaWmSettingsFirewallInfo firewall;
static bool firewall_available;
static GUID firewall_network;
static HANDLE firewall_worker;

static void firewall_copy_text(const char *utf8, char *text, size_t capacity)
{
    size_t length = strlen(utf8);
    if (length >= capacity) {
        length = capacity - 1;
        while ((utf8[length] & 0xc0) == 0x80) --length;
    }
    memcpy(text, utf8, length);
    text[length] = 0;
}

static void firewall_text(LPCWSTR wide, char *text, size_t capacity)
{
    char utf8[MAX_PATH * 4];
    if (wide && WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, sizeof(utf8), NULL, NULL))
        firewall_copy_text(utf8, text, capacity);
    else text[0] = 0;
}

static HRESULT firewall_policy(INetFwPolicy2 **policy)
{
    return CoCreateInstance(&CLSID_NetFwPolicy2, NULL, CLSCTX_INPROC_SERVER, &IID_INetFwPolicy2,
                            (void **)policy);
}

static HRESULT firewall_network_manager(INetworkListManager **manager)
{
    return CoCreateInstance(&CLSID_NetworkListManager, NULL, CLSCTX_INPROC_SERVER, &IID_INetworkListManager,
                            (void **)manager);
}

static void firewall_read_network(NovaWmSettingsFirewallInfo *view, GUID *id)
{
    INetworkListManager *manager;
    if (FAILED(firewall_network_manager(&manager))) return;
    IEnumNetworks *list;
    if (SUCCEEDED(manager->lpVtbl->GetNetworks(manager, NLM_ENUM_NETWORK_CONNECTED, &list))) {
        INetwork *network;
        if (list->lpVtbl->Next(list, 1, &network, NULL) == S_OK) {
            BSTR name = NULL;
            NLM_NETWORK_CATEGORY category;
            if (SUCCEEDED(network->lpVtbl->GetNetworkId(network, id)) &&
                SUCCEEDED(network->lpVtbl->GetCategory(network, &category)) &&
                SUCCEEDED(network->lpVtbl->GetName(network, &name))) {
                view->connected = 1;
                view->category = category;
                firewall_text(name, view->network, sizeof(view->network));
            }
            SysFreeString(name);
            network->lpVtbl->Release(network);
        }
        list->lpVtbl->Release(list);
    }
    manager->lpVtbl->Release(manager);
}

static HRESULT firewall_rule_list(INetFwRules *rules, IEnumVARIANT **list)
{
    IUnknown *unknown;
    HRESULT hr = rules->lpVtbl->get__NewEnum(rules, &unknown);
    if (FAILED(hr)) return hr;
    hr = unknown->lpVtbl->QueryInterface(unknown, &IID_IEnumVARIANT, (void **)list);
    unknown->lpVtbl->Release(unknown);
    return hr;
}

static HRESULT firewall_next_rule(IEnumVARIANT *list, INetFwRule **rule)
{
    VARIANT entry;
    HRESULT hr = list->lpVtbl->Next(list, 1, &entry, NULL);
    if (hr != S_OK) return hr;
    hr = entry.vt == VT_DISPATCH
       ? entry.pdispVal->lpVtbl->QueryInterface(entry.pdispVal, &IID_INetFwRule, (void **)rule)
       : E_NOINTERFACE;
    VariantClear(&entry);
    return hr;
}

static HRESULT firewall_read_rule(INetFwRule *rule, NovaWmSettingsFirewallRule *row)
{
    BSTR name = NULL, ports = NULL, app = NULL;
    LONG protocol, profiles;
    NET_FW_RULE_DIRECTION direction;
    NET_FW_ACTION action;
    VARIANT_BOOL enabled;
    HRESULT hr = E_FAIL;
    if (FAILED(rule->lpVtbl->get_Name(rule, &name)) ||
        FAILED(rule->lpVtbl->get_Direction(rule, &direction)) ||
        FAILED(rule->lpVtbl->get_Action(rule, &action)) ||
        FAILED(rule->lpVtbl->get_Protocol(rule, &protocol)) ||
        FAILED(rule->lpVtbl->get_Profiles(rule, &profiles)) ||
        FAILED(rule->lpVtbl->get_Enabled(rule, &enabled))) goto done;

    if (direction == NET_FW_RULE_DIR_IN) rule->lpVtbl->get_LocalPorts(rule, &ports);
    else rule->lpVtbl->get_RemotePorts(rule, &ports);
    rule->lpVtbl->get_ApplicationName(rule, &app);
    LPCWSTR base = app;
    if (app) {
        for (LPCWSTR p = app; *p; ++p)
            if (*p == L'\\' || *p == L'/') base = p + 1;
    }

    char port_text[64], application[128], profile_text[40] = "";
    firewall_text(name, row->name, sizeof(row->name));
    firewall_text(ports, port_text, sizeof(port_text));
    firewall_text(base, application, sizeof(application));
    if ((profiles & 7) == 7) strcpy(profile_text, "All profiles");
    else {
        if (profiles & NET_FW_PROFILE2_DOMAIN) strcat(profile_text, "Domain ");
        if (profiles & NET_FW_PROFILE2_PRIVATE) strcat(profile_text, "Private ");
        if (profiles & NET_FW_PROFILE2_PUBLIC) strcat(profile_text, "Public ");
    }
    const char *proto = protocol == 6 ? "TCP" : protocol == 17 ? "UDP" : protocol == 1 ? "ICMPv4" :
                        protocol == 58 ? "ICMPv6" : protocol == NET_FW_IP_PROTOCOL_ANY ? "Any protocol" : "IP";
    bool show_ports = port_text[0] && strcmp(port_text, "*");
    char detail[384];
    snprintf(detail, sizeof(detail), "%s  -  %s  -  %s%s%s%s%s",
             direction == NET_FW_RULE_DIR_IN ? "Inbound" : "Outbound",
             action == NET_FW_ACTION_ALLOW ? "Allow" : "Block", proto,
             show_ports ? " " : "", show_ports ? port_text : "",
             application[0] ? "  -  " : "", application);
    size_t used = strlen(detail);
    if (used < sizeof(row->detail) - 8)
        snprintf(detail + used, sizeof(detail) - used, "  -  %s", profile_text);
    firewall_copy_text(detail, row->detail, sizeof(row->detail));
    row->enabled = enabled != VARIANT_FALSE;
    hr = S_OK;

done:
    SysFreeString(name);
    SysFreeString(ports);
    SysFreeString(app);
    return hr;
}

static bool firewall_read_policy(INetFwPolicy2 *policy, NovaWmSettingsFirewallInfo *view)
{
    LONG active;
    if (FAILED(policy->lpVtbl->get_CurrentProfileTypes(policy, &active))) return false;
    view->active_profiles = active & 7;
    for (unsigned i = 0; i < ARRAYSIZE(view->profile); ++i) {
        NET_FW_PROFILE_TYPE2 profile = (NET_FW_PROFILE_TYPE2)(1u << i);
        VARIANT_BOOL enabled, block;
        NET_FW_ACTION inbound;
        if (FAILED(policy->lpVtbl->get_FirewallEnabled(policy, profile, &enabled)) ||
            FAILED(policy->lpVtbl->get_BlockAllInboundTraffic(policy, profile, &block)) ||
            FAILED(policy->lpVtbl->get_DefaultInboundAction(policy, profile, &inbound))) return false;
        view->profile[i] = (enabled ? NOVA_WM_FIREWALL_ENABLED : 0) |
                           (block ? NOVA_WM_FIREWALL_BLOCK_ALL : 0) |
                           (inbound == NET_FW_ACTION_ALLOW ? NOVA_WM_FIREWALL_DEFAULT_IN : 0);
    }

    INetFwRules *rules;
    if (FAILED(policy->lpVtbl->get_Rules(policy, &rules))) return false;
    LONG count;
    IEnumVARIANT *list;
    HRESULT hr = rules->lpVtbl->get_Count(rules, &count);
    if (SUCCEEDED(hr) && count > 0) {
        hr = firewall_rule_list(rules, &list);
        if (SUCCEEDED(hr)) {
            while (view->count < ARRAYSIZE(view->rules) && view->count < (unsigned)count) {
                INetFwRule *rule;
                hr = firewall_next_rule(list, &rule);
                if (hr != S_OK) break;
                hr = firewall_read_rule(rule, &view->rules[view->count]);
                rule->lpVtbl->Release(rule);
                if (FAILED(hr)) break;
                ++view->count;
            }
            list->lpVtbl->Release(list);
        }
    }
    rules->lpVtbl->Release(rules);
    if (FAILED(hr)) return false;

    snprintf(view->header, sizeof(view->header), "Allowed apps and rules (%ld)", count);
    if (!count) strcpy(view->footer, "No rules: only what this PC starts is let through.");
    else if (count > (LONG)view->count)
        snprintf(view->footer, sizeof(view->footer), "and %ld more (netsh advfirewall firewall show rule name=all)",
                 count - (LONG)view->count);
    return true;
}

static bool refresh_firewall(void)
{
    NovaWmSettingsFirewallInfo next = {0};
    GUID id = {0};
    bool available = false;
    if (SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED))) {
        INetFwPolicy2 *policy;
        if (SUCCEEDED(firewall_policy(&policy))) {
            available = firewall_read_policy(policy, &next);
            policy->lpVtbl->Release(policy);
        }
        if (available) firewall_read_network(&next, &id);
        CoUninitialize();
    }
    strcpy(next.note, firewall.note);
    bool changed = available != firewall_available || memcmp(&next, &firewall, sizeof(next));
    firewall_available = available;
    firewall = next;
    firewall_network = id;
    return changed;
}

/* Recheck the row shown by the page before writing. The COM enumerator
 * retains the rule's identity, including when display names are repeated. */
static uint32_t firewall_row_signature(const NovaWmSettingsFirewallRule *row)
{
    const unsigned char *bytes = (const unsigned char *)row;
    uint32_t signature = 2166136261u;
    for (size_t i = 0; i < sizeof(*row); ++i) signature = (signature ^ bytes[i]) * 16777619u;
    return signature;
}

static HRESULT firewall_edit_rule(INetFwPolicy2 *policy, const FirewallEdit *edit)
{
    INetFwRules *rules;
    HRESULT hr = policy->lpVtbl->get_Rules(policy, &rules);
    if (FAILED(hr)) return hr;
    IEnumVARIANT *list;
    hr = firewall_rule_list(rules, &list);
    rules->lpVtbl->Release(rules);
    if (FAILED(hr)) return hr;

    INetFwRule *rule;
    hr = list->lpVtbl->Skip(list, edit->index);
    if (hr == S_OK) hr = firewall_next_rule(list, &rule);
    list->lpVtbl->Release(list);
    if (hr != S_OK) return hr == S_FALSE ? HRESULT_FROM_WIN32(ERROR_INVALID_DATA) : hr;

    NovaWmSettingsFirewallRule row = {0};
    hr = firewall_read_rule(rule, &row);
    if (SUCCEEDED(hr))
        hr = firewall_row_signature(&row) != edit->signature ? HRESULT_FROM_WIN32(ERROR_INVALID_DATA) :
             rule->lpVtbl->put_Enabled(rule, edit->value ? VARIANT_TRUE : VARIANT_FALSE);
    rule->lpVtbl->Release(rule);
    return hr;
}

static HRESULT firewall_edit_network(const FirewallEdit *edit)
{
    INetworkListManager *manager;
    HRESULT hr = firewall_network_manager(&manager);
    if (FAILED(hr)) return hr;
    INetwork *network;
    hr = manager->lpVtbl->GetNetwork(manager, edit->network, &network);
    manager->lpVtbl->Release(manager);
    if (FAILED(hr)) return hr;
    VARIANT_BOOL connected;
    NLM_NETWORK_CATEGORY category;
    hr = network->lpVtbl->get_IsConnected(network, &connected);
    if (SUCCEEDED(hr))
        hr = network->lpVtbl->GetCategory(network, &category);
    if (SUCCEEDED(hr)) {
        if (!connected || category == NLM_NETWORK_CATEGORY_DOMAIN_AUTHENTICATED)
            hr = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
        else
            hr = network->lpVtbl->SetCategory(network, (NLM_NETWORK_CATEGORY)edit->value);
    }
    network->lpVtbl->Release(network);
    return hr;
}

static HRESULT firewall_apply(const FirewallEdit *edit)
{
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) return hr;
    if (edit->kind == FIREWALL_CATEGORY) hr = firewall_edit_network(edit);
    else {
        INetFwPolicy2 *policy;
        hr = firewall_policy(&policy);
        if (SUCCEEDED(hr)) {
            if (edit->kind == FIREWALL_PROFILE)
                hr = policy->lpVtbl->put_FirewallEnabled(policy, (NET_FW_PROFILE_TYPE2)(1u << edit->index),
                                                        edit->value ? VARIANT_TRUE : VARIANT_FALSE);
            else if (edit->kind == FIREWALL_RULE)
                hr = firewall_edit_rule(policy, edit);
            else
                hr = policy->lpVtbl->RestoreLocalFirewallDefaults(policy);
            policy->lpVtbl->Release(policy);
        }
    }
    CoUninitialize();
    return hr;
}

static int firewall_apply_command(int argc, char **argv)
{
    if (argc != 6 || strlen(argv[2]) != 1 || argv[2][0] < '0' || argv[2][0] > '3' ||
        strlen(argv[4]) != 1 || argv[4][0] < '0' || argv[4][0] > '1') return E_INVALIDARG;
    FirewallEdit edit = {.kind = (FirewallEditKind)(argv[2][0] - '0'), .value = (unsigned)(argv[4][0] - '0')};
    if (edit.kind == FIREWALL_CATEGORY) {
        WCHAR id[40];
        if (strlen(argv[5]) != 38 || !MultiByteToWideChar(CP_UTF8, 0, argv[5], -1, id, ARRAYSIZE(id)) ||
            FAILED(CLSIDFromString(id, &edit.network))) return E_INVALIDARG;
    } else {
        unsigned limit = edit.kind == FIREWALL_RULE ? ARRAYSIZE(firewall.rules) : ARRAYSIZE(firewall.profile);
        if (strlen(argv[3]) != 1 || argv[3][0] < '0' || argv[3][0] >= '0' + (int)limit)
            return E_INVALIDARG;
        edit.index = (unsigned)(argv[3][0] - '0');
        if (edit.kind == FIREWALL_RULE) {
            if (strlen(argv[5]) != 8 || strspn(argv[5], "0123456789abcdef") != 8) return E_INVALIDARG;
            edit.signature = (uint32_t)strtoul(argv[5], NULL, 16);
        }
    }
    return (int)firewall_apply(&edit);
}

static void firewall_note(HRESULT result)
{
    const char *note = SUCCEEDED(result) ? "" :
                       result == E_ACCESSDENIED ? "Only an administrator can change the firewall." :
                       result == HRESULT_FROM_WIN32(ERROR_INVALID_DATA) ? "The firewall entry changed. Select it again." :
                       "The firewall setting could not be changed.";
    strcpy(firewall.note, note);
}

static bool firewall_split_admin(void)
{
    HANDLE token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION_TYPE type;
    DWORD size;
    BOOL split = GetTokenInformation(token, TokenElevationType, &type, sizeof(type), &size) &&
                 type == TokenElevationTypeLimited;
    CloseHandle(token);
    return split != FALSE;
}

static void firewall_submit(HWND owner, const FirewallEdit *edit)
{
    HRESULT result = firewall_apply(edit);
    if (result == E_ACCESSDENIED && firewall_split_admin()) {
        WCHAR target[40] = L"0", image[MAX_PATH], arguments[128];
        DWORD length = GetModuleFileNameW(NULL, image, ARRAYSIZE(image));
        bool valid = length && length < ARRAYSIZE(image);
        if (edit->kind == FIREWALL_CATEGORY)
            valid = valid && StringFromGUID2(&edit->network, target, ARRAYSIZE(target));
        if (edit->kind == FIREWALL_RULE)
            swprintf(target, ARRAYSIZE(target), L"%08x", edit->signature);
        if (valid) {
            swprintf(arguments, ARRAYSIZE(arguments), L"--firewall-change %u %u %u %ls",
                     (unsigned)edit->kind, edit->index, edit->value, target);
            SHELLEXECUTEINFOW request = {.cbSize = sizeof(request), .hwnd = owner, .fMask = SEE_MASK_NOCLOSEPROCESS,
                                         .lpVerb = L"runas", .lpFile = image, .lpParameters = arguments, .nShow = SW_HIDE};
            if (ShellExecuteExW(&request)) {
                firewall_worker = request.hProcess;
                result = S_OK;
            } else if (GetLastError() == ERROR_CANCELLED) result = S_OK;
        }
    }
    firewall_note(result);
    refresh_firewall();
}

static bool firewall_poll(void)
{
    if (!firewall_worker || WaitForSingleObject(firewall_worker, 0) == WAIT_TIMEOUT) return false;
    DWORD exit_code;
    HRESULT result = GetExitCodeProcess(firewall_worker, &exit_code) ? (HRESULT)exit_code : E_FAIL;
    CloseHandle(firewall_worker);
    firewall_worker = NULL;
    firewall_note(result);
    return true;
}

static void firewall_click(HWND owner, int px, int py, int pw, int x, int y)
{
    if (!firewall_available || firewall_worker) return;
    if (inside(SettingsFirewallRestore(px, py, pw), x, y)) {
        firewall_submit(owner, &(FirewallEdit){.kind = FIREWALL_RESTORE});
        return;
    }
    for (unsigned i = 0; i < ARRAYSIZE(firewall.profile); ++i) {
        if (!inside(SettingsFirewallProfileToggle(px, py, pw, (int)i), x, y)) continue;
        bool enabled = (firewall.profile[i] & NOVA_WM_FIREWALL_ENABLED) != 0;
        firewall_submit(owner, &(FirewallEdit){.kind = FIREWALL_PROFILE, .index = i, .value = !enabled});
        return;
    }
    for (unsigned i = 0; i < firewall.count; ++i) {
        if (!inside(SettingsFirewallRuleToggle(px, py, pw, (int)i), x, y)) continue;
        const NovaWmSettingsFirewallRule *row = &firewall.rules[i];
        FirewallEdit edit = {.kind = FIREWALL_RULE, .index = i,
                             .value = !row->enabled, .signature = firewall_row_signature(row)};
        firewall_submit(owner, &edit);
        return;
    }
    if (!firewall.connected || firewall.category == NLM_NETWORK_CATEGORY_DOMAIN_AUTHENTICATED) return;
    for (int i = 0; i < 2; ++i) {
        if (!inside(SettingsFirewallCategory(px, py, pw, i), x, y)) continue;
        FirewallEdit edit = {.kind = FIREWALL_CATEGORY, .value = (unsigned)i, .network = firewall_network};
        firewall_submit(owner, &edit);
        return;
    }
}
