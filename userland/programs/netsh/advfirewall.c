/* netsh advfirewall uses the same COM policy and rules as Settings. */
#include "advfirewall.h"

#include <netfw.h>
#include <stdio.h>
#include <wchar.h>

static const struct {
    NET_FW_PROFILE_TYPE2 type;
    const WCHAR *argument;
    const char *name;
} profiles[] = {
    { NET_FW_PROFILE2_DOMAIN,  L"domainprofile",  "Domain" },
    { NET_FW_PROFILE2_PRIVATE, L"privateprofile", "Private" },
    { NET_FW_PROFILE2_PUBLIC,  L"publicprofile",  "Public" },
};

static BOOL equals(const WCHAR *text, const WCHAR *value)
{
    return text && !lstrcmpiW(text, value);
}

static const WCHAR *parameter(int count, WCHAR **args, const WCHAR *name)
{
    size_t length = wcslen(name);
    for (int i = 0; i < count; ++i)
        if (!_wcsnicmp(args[i], name, length) && args[i][length] == L'=')
            return args[i] + length + 1;
    return NULL;
}

static LONG parse_profiles(const WCHAR *text)
{
    if (!text || equals(text, L"any")) return NET_FW_PROFILE2_ALL;
    const WCHAR *names[] = { L"domain", L"private", L"public", L"any" };
    LONG accepted = 0;
    for (const WCHAR *first = text; *first;) {
        const WCHAR *end = wcschr(first, L',');
        size_t length = end ? (size_t)(end - first) : wcslen(first);
        unsigned i;
        for (i = 0; i < ARRAYSIZE(names); ++i)
            if (length == wcslen(names[i]) && !_wcsnicmp(first, names[i], length)) break;
        if (i == ARRAYSIZE(names)) return 0;
        accepted |= i == 3 ? NET_FW_PROFILE2_ALL : profiles[i].type;
        if (!end) break;
        if (!end[1]) return 0;
        first = end + 1;
    }
    return accepted;
}

static LONG parse_protocol(const WCHAR *text)
{
    if (!text || equals(text, L"any")) return NET_FW_IP_PROTOCOL_ANY;
    static const struct { const WCHAR *name; LONG id; } protocols[] = {
        { L"tcp", NET_FW_IP_PROTOCOL_TCP }, { L"udp", NET_FW_IP_PROTOCOL_UDP },
        { L"icmpv4", 1 }, { L"icmpv6", 58 },
    };
    for (unsigned i = 0; i < ARRAYSIZE(protocols); ++i)
        if (equals(text, protocols[i].name)) return protocols[i].id;
    WCHAR *end;
    LONG number = wcstol(text, &end, 10);
    return end != text && !*end && number >= 0 && number <= 255 ? number : -1;
}

static const char *protocol_text(LONG protocol, char numeric[16])
{
    switch (protocol) {
    case NET_FW_IP_PROTOCOL_ANY: return "Any";
    case NET_FW_IP_PROTOCOL_TCP: return "TCP";
    case NET_FW_IP_PROTOCOL_UDP: return "UDP";
    case 1: return "ICMPv4";
    case 58: return "ICMPv6";
    default: snprintf(numeric, 16, "%ld", (long)protocol); return numeric;
    }
}

static HRESULT put_text(INetFwRule *rule, HRESULT (STDMETHODCALLTYPE *put)(INetFwRule *, BSTR),
                        const WCHAR *value)
{
    BSTR text = SysAllocString(value);
    if (!text) return E_OUTOFMEMORY;
    HRESULT result = put(rule, text);
    SysFreeString(text);
    return result;
}

static HRESULT add_rule(INetFwRules *rules, int count, WCHAR **args, const WCHAR *name)
{
    const WCHAR *inout = parameter(count, args, L"dir");
    const WCHAR *allow = parameter(count, args, L"action");
    const WCHAR *enabled = parameter(count, args, L"enable");
    const WCHAR *edge = parameter(count, args, L"edge");
    LONG protocol = parse_protocol(parameter(count, args, L"protocol"));
    LONG mask = parse_profiles(parameter(count, args, L"profile"));
    if (!*name || equals(name, L"all") || (!equals(inout, L"in") && !equals(inout, L"out")) ||
        (!equals(allow, L"allow") && !equals(allow, L"block")) || protocol < 0 || !mask ||
        (enabled && !equals(enabled, L"yes") && !equals(enabled, L"no")) ||
        (edge && !equals(edge, L"yes") && !equals(edge, L"no")))
        return E_INVALIDARG;

    INetFwRule *rule;
    HRESULT hr = CoCreateInstance(&CLSID_NetFwRule, NULL, CLSCTX_INPROC_SERVER, &IID_INetFwRule,
                                  (void **)&rule);
    if (FAILED(hr)) return hr;
    hr = put_text(rule, rule->lpVtbl->put_Name, name);
#define PUT(field, value) if (SUCCEEDED(hr)) hr = rule->lpVtbl->put_##field(rule, value)
#define TEXT(field, key, any) do { \
    const WCHAR *value = parameter(count, args, L##key); \
    if (value && SUCCEEDED(hr)) \
        hr = put_text(rule, rule->lpVtbl->put_##field, any && equals(value, L"any") ? L"" : value); \
} while (0)
    PUT(Direction, equals(inout, L"in") ? NET_FW_RULE_DIR_IN : NET_FW_RULE_DIR_OUT);
    PUT(Action, equals(allow, L"allow") ? NET_FW_ACTION_ALLOW : NET_FW_ACTION_BLOCK);
    PUT(Enabled, equals(enabled, L"no") ? VARIANT_FALSE : VARIANT_TRUE);
    PUT(Profiles, mask);
    PUT(Protocol, protocol);
    if (edge) { PUT(EdgeTraversal, equals(edge, L"yes") ? VARIANT_TRUE : VARIANT_FALSE); }
    TEXT(ApplicationName, "program", TRUE);
    TEXT(ServiceName, "service", TRUE);
    TEXT(Description, "description", FALSE);
    TEXT(Grouping, "group", FALSE);
    TEXT(LocalPorts, "localport", TRUE);
    TEXT(RemotePorts, "remoteport", TRUE);
    TEXT(LocalAddresses, "localip", TRUE);
    TEXT(RemoteAddresses, "remoteip", TRUE);
#undef TEXT
#undef PUT
    if (SUCCEEDED(hr)) hr = rules->lpVtbl->Add(rules, rule);
    rule->lpVtbl->Release(rule);
    return hr;
}

static void print_rule_text(INetFwRule *rule, HRESULT (STDMETHODCALLTYPE *get)(INetFwRule *, BSTR *),
                            const char *label, const WCHAR *empty)
{
    BSTR value = NULL;
    if (SUCCEEDED(get(rule, &value))) printf("%-38s%ls\n", label, value && *value ? value : empty);
    SysFreeString(value);
}

static HRESULT show_rule(INetFwRule *rule, BSTR name, BOOL verbose)
{
    VARIANT_BOOL enabled, edge;
    LONG mask, protocol;
    NET_FW_ACTION action;
    NET_FW_RULE_DIRECTION direction;
    HRESULT hr;
#define GET(field, address) if (FAILED(hr = rule->lpVtbl->get_##field(rule, address))) return hr
    GET(Enabled, &enabled);
    GET(EdgeTraversal, &edge);
    GET(Profiles, &mask);
    GET(Protocol, &protocol);
    GET(Action, &action);
    GET(Direction, &direction);
#undef GET
    printf("\n%-38s%ls\n", "Rule Name:", name);
    puts("----------------------------------------------------------------------");
    if (verbose) print_rule_text(rule, rule->lpVtbl->get_Description, "Description:", L"");
    printf("%-38s%s\n", "Enabled:", enabled ? "Yes" : "No");
    printf("%-38s%s\n", "Direction:", direction == NET_FW_RULE_DIR_IN ? "In" : "Out");
    printf("%-38s", "Profiles:");
    const char *separator = "";
    for (unsigned i = 0; i < ARRAYSIZE(profiles); ++i) {
        if (!(mask & profiles[i].type)) continue;
        printf("%s%s", separator, profiles[i].name);
        separator = ",";
    }
    puts("");
    print_rule_text(rule, rule->lpVtbl->get_Grouping, "Grouping:", L"");
    print_rule_text(rule, rule->lpVtbl->get_LocalAddresses, "LocalIP:", L"Any");
    print_rule_text(rule, rule->lpVtbl->get_RemoteAddresses, "RemoteIP:", L"Any");
    char numeric[16];
    printf("%-38s%s\n", "Protocol:", protocol_text(protocol, numeric));
    if (protocol == NET_FW_IP_PROTOCOL_TCP || protocol == NET_FW_IP_PROTOCOL_UDP) {
        print_rule_text(rule, rule->lpVtbl->get_LocalPorts, "LocalPort:", L"Any");
        print_rule_text(rule, rule->lpVtbl->get_RemotePorts, "RemotePort:", L"Any");
    }
    printf("%-38s%s\n", "Edge traversal:", edge ? "Yes" : "No");
    if (verbose) {
        print_rule_text(rule, rule->lpVtbl->get_ApplicationName, "Program:", L"Any");
        print_rule_text(rule, rule->lpVtbl->get_ServiceName, "Service:", L"Any");
    }
    printf("%-38s%s\n", "Action:", action == NET_FW_ACTION_ALLOW ? "Allow" : "Block");
    return S_OK;
}

static HRESULT get_enumerator(INetFwRules *rules, IEnumVARIANT **items)
{
    IUnknown *unknown;
    HRESULT hr = rules->lpVtbl->get__NewEnum(rules, &unknown);
    if (FAILED(hr)) return hr;
    hr = unknown->lpVtbl->QueryInterface(unknown, &IID_IEnumVARIANT, (void **)items);
    unknown->lpVtbl->Release(unknown);
    return hr;
}

static HRESULT next_rule(IEnumVARIANT *items, INetFwRule **rule)
{
    VARIANT item;
    HRESULT hr = items->lpVtbl->Next(items, 1, &item, NULL);
    if (hr != S_OK) return hr;
    hr = item.vt == VT_DISPATCH
       ? item.pdispVal->lpVtbl->QueryInterface(item.pdispVal, &IID_INetFwRule, (void **)rule)
       : E_NOINTERFACE;
    VariantClear(&item);
    return hr;
}

static HRESULT list_rules(INetFwRules *rules, const WCHAR *name, BOOL remove, BOOL verbose)
{
    IEnumVARIANT *items;
    HRESULT hr = get_enumerator(rules, &items);
    if (FAILED(hr)) return hr;
    LONG capacity;
    hr = rules->lpVtbl->get_Count(rules, &capacity);
    INetFwRule *rule;
    int selected = 0;
    while (SUCCEEDED(hr) && (hr = next_rule(items, &rule)) == S_OK) {
        BSTR current = NULL;
        hr = rule->lpVtbl->get_Name(rule, &current);
        if (SUCCEEDED(hr) && (equals(name, L"all") || equals(current, name))) {
            if (remove) {
                /* Remove identifies by name. Restart the live enumeration
                 * after deletion so shifting indices cannot skip a rule. */
                if (selected >= capacity) hr = E_FAIL;
                else hr = rules->lpVtbl->Remove(rules, current);
                if (SUCCEEDED(hr)) hr = items->lpVtbl->Reset(items);
            } else hr = show_rule(rule, current, verbose);
            if (SUCCEEDED(hr)) ++selected;
        }
        SysFreeString(current);
        rule->lpVtbl->Release(rule);
    }
    items->lpVtbl->Release(items);
    if (FAILED(hr)) return hr;
    if (!selected) {
        puts("No rules match the specified criteria.");
        return S_FALSE;
    }
    if (remove) printf("Deleted %d rule(s).\n", selected);
    return S_OK;
}

static HRESULT rules_command(INetFwPolicy2 *policy, int count, WCHAR **args)
{
    if (count < 4 || !equals(args[2], L"rule")) return E_INVALIDARG;
    const WCHAR *name = parameter(count - 3, args + 3, L"name");
    if (!name || !*name) return E_INVALIDARG;
    BOOL add = equals(args[1], L"add");
    BOOL remove = equals(args[1], L"delete");
    BOOL show = equals(args[1], L"show");
    BOOL verbose = show && count == 5 && equals(args[4], L"verbose");
    if (!add && ((!remove && !show) || (count != 4 && !verbose))) return E_INVALIDARG;

    INetFwRules *rules;
    HRESULT hr = policy->lpVtbl->get_Rules(policy, &rules);
    if (FAILED(hr)) return hr;
    hr = add ? add_rule(rules, count - 3, args + 3, name) : list_rules(rules, name, remove, verbose);
    rules->lpVtbl->Release(rules);
    return hr;
}

static HRESULT profile_mask(INetFwPolicy2 *policy, const WCHAR *name, LONG *mask)
{
    if (equals(name, L"currentprofile")) return policy->lpVtbl->get_CurrentProfileTypes(policy, mask);
    if (equals(name, L"allprofiles")) {
        *mask = NET_FW_PROFILE2_ALL;
        return S_OK;
    }
    for (unsigned i = 0; i < ARRAYSIZE(profiles); ++i) {
        if (equals(name, profiles[i].argument)) {
            *mask = profiles[i].type;
            return S_OK;
        }
    }
    return E_INVALIDARG;
}

static HRESULT show_profile(INetFwPolicy2 *policy, unsigned index)
{
    NET_FW_PROFILE_TYPE2 profile = profiles[index].type;
    VARIANT_BOOL enabled, blocking, notifications, unicast;
    NET_FW_ACTION inbound, outbound;
    HRESULT hr;
#define GET(field, address) if (FAILED(hr = policy->lpVtbl->get_##field(policy, profile, address))) return hr
    GET(FirewallEnabled, &enabled);
    GET(BlockAllInboundTraffic, &blocking);
    GET(DefaultInboundAction, &inbound);
    GET(DefaultOutboundAction, &outbound);
    GET(NotificationsDisabled, &notifications);
    GET(UnicastResponsesToMulticastBroadcastDisabled, &unicast);
#undef GET
    printf("\n%s Profile Settings:\n", profiles[index].name);
    puts("----------------------------------------------------------------------");
    printf("%-38s%s\n", "State", enabled ? "ON" : "OFF");
    printf("%-38s%s,%s\n", "Firewall Policy", blocking ? "BlockInboundAlways" :
           inbound == NET_FW_ACTION_ALLOW ? "AllowInbound" : "BlockInbound",
           outbound == NET_FW_ACTION_ALLOW ? "AllowOutbound" : "BlockOutbound");
    puts("LocalFirewallRules                    N/A (GPO-store only)");
    puts("LocalConSecRules                      N/A (GPO-store only)");
    printf("%-38s%s\n", "InboundUserNotification", notifications ? "Disable" : "Enable");
    puts("RemoteManagement                      Disable");
    printf("%-38s%s\n", "UnicastResponseToMulticast", unicast ? "Disable" : "Enable");
    return S_OK;
}

static HRESULT profile_command(INetFwPolicy2 *policy, int count, WCHAR **args)
{
    BOOL show = count == 2 && equals(args[0], L"show");
    BOOL state = count == 4 && equals(args[0], L"set") && equals(args[2], L"state");
    if (!show && !state) return E_INVALIDARG;
    BOOL enabled = state && equals(args[3], L"on");
    if (state && !enabled && !equals(args[3], L"off")) return E_INVALIDARG;
    LONG mask;
    HRESULT hr = profile_mask(policy, args[1], &mask);
    if (FAILED(hr)) return hr;
    for (unsigned i = 0; i < ARRAYSIZE(profiles); ++i) {
        if (!(mask & profiles[i].type)) continue;
        hr = show ? show_profile(policy, i)
                  : policy->lpVtbl->put_FirewallEnabled(policy, profiles[i].type,
                                                        enabled ? VARIANT_TRUE : VARIANT_FALSE);
        if (FAILED(hr)) return hr;
    }
    return S_OK;
}

BOOL NetshFirewallWrites(int count, WCHAR **args)
{
    if (count < 1) return FALSE;
    if (equals(args[0], L"set") || equals(args[0], L"reset")) return TRUE;
    return count >= 2 && equals(args[0], L"firewall") &&
           (equals(args[1], L"add") || equals(args[1], L"delete"));
}

int NetshFirewall(int count, WCHAR **args)
{
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr)) {
        INetFwPolicy2 *policy;
        hr = CoCreateInstance(&CLSID_NetFwPolicy2, NULL, CLSCTX_INPROC_SERVER, &IID_INetFwPolicy2,
                              (void **)&policy);
        if (SUCCEEDED(hr)) {
            if (count >= 1 && equals(args[0], L"firewall")) hr = rules_command(policy, count, args);
            else if (count == 1 && equals(args[0], L"reset")) hr = policy->lpVtbl->RestoreLocalFirewallDefaults(policy);
            else hr = profile_command(policy, count, args);
            policy->lpVtbl->Release(policy);
        }
        CoUninitialize();
    }
    if (hr == S_OK) puts("Ok.");
    if (hr == E_INVALIDARG) {
        fputs("Usage: netsh advfirewall show <profile> | set <profile> state on|off | reset\n"
              "       netsh advfirewall firewall add rule name=N dir=in|out action=allow|block [...]\n"
              "       netsh advfirewall firewall show rule name=N|all [verbose]\n"
              "       netsh advfirewall firewall delete rule name=N|all\n", stderr);
    } else if (FAILED(hr)) {
        fprintf(stderr, "The firewall command failed (0x%08lx).\n", (unsigned long)(ULONG)hr);
    }
    return FAILED(hr) ? 1 : 0;
}
