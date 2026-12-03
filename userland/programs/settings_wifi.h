/* The Wi-Fi page owns its presentation and uses the Native Wi-Fi API. */
#pragma once

#include <wchar.h>
#include <wlanapi.h>

#define UiPaintButton paint_ethernet_button
#include "../../kernel/apps/settings_wifi.inc"
#undef UiPaintButton

#define SETTINGS_WIFI_EVENT (WM_APP + 0x30)
#define SETTINGS_WIFI_DISCONNECT_DONE 0x100

typedef enum { WIFI_IDLE, WIFI_SCAN, WIFI_CONNECT, WIFI_DISCONNECT } WifiJob;
static struct {
    HANDLE client;
    HWND window;
    GUID adapter;
    WLAN_AVAILABLE_NETWORK_LIST *networks;
    WLAN_BSS_LIST *access_points;
    NovaWmSettingsWifiInfo view;
    DOT11_SSID connected_ssid;
    DWORD connected_auth;
    WifiJob job;
    bool connected, have_adapter, scanned, user_focus, active;
    char key[65], user[64], target[40];
} wifi = { .view.selected = -1 };

static void wifi_wipe(void *buffer, size_t size)
{
    volatile char *p = buffer;
    while (size--) *p++ = 0;
}

static void wifi_fields_clear(void)
{
    wifi_wipe(wifi.key, sizeof(wifi.key));
    wifi_wipe(wifi.user, sizeof(wifi.user));
    wifi.user_focus = true;
}

static bool wifi_ssid_equal(const DOT11_SSID *a, const DOT11_SSID *b)
{
    return a->uSSIDLength <= sizeof(a->ucSSID) && a->uSSIDLength == b->uSSIDLength &&
           !memcmp(a->ucSSID, b->ucSSID, a->uSSIDLength);
}

static void wifi_ssid_name(const DOT11_SSID *ssid, char out[40])
{
    size_t length = ssid->uSSIDLength;
    if (!length || length > sizeof(ssid->ucSSID)) {
        strcpy(out, "(hidden network)");
        return;
    }
    memcpy(out, ssid->ucSSID, length);
    out[length] = 0;
    WCHAR wide[33];
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, out, -1, wide, ARRAYSIZE(wide))) return;
    for (size_t i = 0; i < length; ++i)
        if ((unsigned char)out[i] < 32 || (unsigned char)out[i] > 126) out[i] = '?';
}

static bool wifi_is_enterprise(const WLAN_AVAILABLE_NETWORK *network)
{
    return network->dot11DefaultAuthAlgorithm == DOT11_AUTH_ALGO_RSNA ||
           network->dot11DefaultAuthAlgorithm == DOT11_AUTH_ALGO_WPA3_ENT;
}

static const char *wifi_auth(DWORD auth)
{
    switch (auth) {
    case DOT11_AUTH_ALGO_80211_OPEN: return "Open";
    case DOT11_AUTH_ALGO_RSNA: return "WPA2-Enterprise";
    case DOT11_AUTH_ALGO_RSNA_PSK: return "WPA2-Personal";
    case DOT11_AUTH_ALGO_WPA3_SAE: return "WPA3-Personal";
    case DOT11_AUTH_ALGO_WPA3_ENT: return "WPA3-Enterprise";
    default: return "Secured";
    }
}

static WLAN_AVAILABLE_NETWORK *wifi_selection(void)
{
    int selected = wifi.view.selected;
    if (!wifi.networks || selected < 0 || (DWORD)selected >= wifi.view.count) return NULL;
    return &wifi.networks->Network[selected];
}

static bool wifi_row_connected(const WLAN_AVAILABLE_NETWORK *network)
{
    return wifi.connected && wifi.connected_auth == network->dot11DefaultAuthAlgorithm &&
           wifi_ssid_equal(&wifi.connected_ssid, &network->dot11Ssid);
}

static void wifi_build_view(void)
{
    NovaWmSettingsWifiInfo *view = &wifi.view;
    view->flags = (wifi.have_adapter ? NOVA_WM_WIFI_HAVE : 0) |
                  (wifi.connected ? NOVA_WM_WIFI_CONNECTED : 0) |
                  (wifi.scanned ? NOVA_WM_WIFI_SCANNED : 0) |
                  (wifi.user_focus ? NOVA_WM_WIFI_USER_FOCUS : 0) |
                  (!wifi.key[0] ? NOVA_WM_WIFI_CERTIFICATE : 0);
    if (!wifi.have_adapter) strcpy(view->state, "No Wi-Fi adapter found");
    else if (wifi.job == WIFI_CONNECT) snprintf(view->state, sizeof(view->state), "Connecting to %s...", wifi.target);
    else if (wifi.job == WIFI_DISCONNECT) strcpy(view->state, "Disconnecting...");
    else if (wifi.connected) {
        char name[40];
        wifi_ssid_name(&wifi.connected_ssid, name);
        snprintf(view->state, sizeof(view->state), "Connected to %s (%s)", name, wifi_auth(wifi.connected_auth));
    } else strcpy(view->state, wifi.job == WIFI_SCAN ? "Looking for networks..." : "Not connected");

    DWORD count = wifi.networks ? wifi.networks->dwNumberOfItems : 0;
    view->count = count < NOVA_WM_SETTINGS_WIFI_MAX_ROWS ? count : NOVA_WM_SETTINGS_WIFI_MAX_ROWS;
    strcpy(view->user, wifi.user);
    view->masked_length = (unsigned)strlen(wifi.key);
    view->more[0] = 0;
    if (count > view->count) snprintf(view->more, sizeof(view->more), "and %lu more", count - view->count);

    for (unsigned i = 0; i < view->count; ++i) {
        const WLAN_AVAILABLE_NETWORK *network = &wifi.networks->Network[i];
        NovaWmSettingsWifiRow *row = &view->rows[i];
        bool connected = wifi_row_connected(network);
        wifi_ssid_name(&network->dot11Ssid, row->name);
        row->quality = network->wlanSignalQuality;
        row->flags = (connected ? NOVA_WM_WIFI_ROW_CONNECTED : 0) |
                     (network->bSecurityEnabled ? NOVA_WM_WIFI_ROW_SECURE : 0) |
                     ((int)i == view->selected && wifi_is_enterprise(network) ? NOVA_WM_WIFI_ROW_ENTERPRISE : 0);
        const char *auth = network->bNetworkConnectable ? wifi_auth(network->dot11DefaultAuthAlgorithm) : "Secured";
        int length = snprintf(row->detail, sizeof(row->detail), "%s%s  -  Signal %u%%",
                              connected ? "Connected  -  " : "", auth, row->quality);
        const WLAN_BSS_ENTRY *strongest = NULL;
        for (DWORD n = 0; wifi.access_points && n < wifi.access_points->dwNumberOfItems; ++n) {
            const WLAN_BSS_ENTRY *ap = &wifi.access_points->wlanBssEntries[n];
            if (wifi_ssid_equal(&ap->dot11Ssid, &network->dot11Ssid) &&
                !!(ap->usCapabilityInformation & 0x10) == !!network->bSecurityEnabled &&
                (!strongest || strongest->uLinkQuality < ap->uLinkQuality)) strongest = ap;
        }
        unsigned mhz = strongest ? strongest->ulChCenterFrequency / 1000 : 0;
        if (mhz >= 2412 && length > 0 && (size_t)length < sizeof(row->detail)) {
            unsigned channel = mhz == 2484 ? 14 : mhz == 5935 ? 2 : mhz < 2500 ? (mhz - 2407) / 5 :
                               mhz >= 5955 ? (mhz - 5950) / 5 : mhz >= 5000 ? (mhz - 5000) / 5 : 0;
            if (channel)
                snprintf(row->detail + length, sizeof(row->detail) - (size_t)length, "  -  %s GHz, channel %u",
                         mhz < 2500 ? "2.4" : mhz < 5935 ? "5" : "6", channel);
        }
    }
}

static void wifi_clear_scan(void)
{
    WlanFreeMemory(wifi.networks);
    WlanFreeMemory(wifi.access_points);
    wifi.networks = NULL;
    wifi.access_points = NULL;
    wifi.view.selected = -1;
    wifi.scanned = false;
    wifi_fields_clear();
}

static void wifi_error(const char *operation, DWORD error)
{
    snprintf(wifi.view.note, sizeof(wifi.view.note), "%s (0x%08lx).", operation, error);
}

static void wifi_scan(void)
{
    if (!wifi.have_adapter || wifi.job != WIFI_IDLE) return;
    DWORD error = WlanScan(wifi.client, &wifi.adapter, NULL, NULL, NULL);
    if (!error) {
        wifi.job = WIFI_SCAN;
        wifi.view.note[0] = 0;
    } else {
        wifi.scanned = true;
        wifi_error("The scan failed", error);
    }
    wifi_build_view();
}

static void wifi_collect_scan(void)
{
    DOT11_SSID previous = {0};
    DWORD auth = 0;
    WLAN_AVAILABLE_NETWORK *selected = wifi_selection();
    if (selected) {
        previous = selected->dot11Ssid;
        auth = selected->dot11DefaultAuthAlgorithm;
    }

    WLAN_AVAILABLE_NETWORK_LIST *networks = NULL;
    DWORD error = WlanGetAvailableNetworkList(wifi.client, &wifi.adapter, 0, NULL, &networks);
    if (error) {
        wifi_error("The scan failed", error);
        return;
    }
    WlanFreeMemory(wifi.networks);
    WlanFreeMemory(wifi.access_points);
    wifi.networks = networks;
    wifi.access_points = NULL;
    WlanGetNetworkBssList(wifi.client, &wifi.adapter, NULL, DOT11_BSS_TYPE_ANY, FALSE, NULL, &wifi.access_points);
    wifi.view.selected = -1;
    for (DWORD i = 0; i < networks->dwNumberOfItems && i < NOVA_WM_SETTINGS_WIFI_MAX_ROWS; ++i) {
        const WLAN_AVAILABLE_NETWORK *network = &networks->Network[i];
        if (auth == network->dot11DefaultAuthAlgorithm && wifi_ssid_equal(&previous, &network->dot11Ssid))
            wifi.view.selected = (int)i;
    }
    if (wifi.view.selected < 0) wifi_fields_clear();
    char diagnostic[80];
    snprintf(diagnostic, sizeof(diagnostic), "[SETTINGS] Wi-Fi: %lu network(s) found\n", networks->dwNumberOfItems);
    OutputDebugStringA(diagnostic);
}

static void wifi_connection(void)
{
    DWORD size;
    WLAN_CONNECTION_ATTRIBUTES *connection = NULL;
    wifi.connected = WlanQueryInterface(wifi.client, &wifi.adapter, wlan_intf_opcode_current_connection,
                                        NULL, &size, (void **)&connection, NULL) == ERROR_SUCCESS;
    if (wifi.connected) {
        wifi.connected_ssid = connection->wlanAssociationAttributes.dot11Ssid;
        wifi.connected_auth = connection->wlanSecurityAttributes.dot11AuthAlgorithm;
    }
    WlanFreeMemory(connection);
}

static bool wifi_tick(void)
{
    /* Interface queries share the adapter lock with the active operation. */
    if (!wifi.client || !wifi.active || wifi.job != WIFI_IDLE) return false;
    WLAN_INTERFACE_INFO_LIST *list = NULL;
    if (WlanEnumInterfaces(wifi.client, NULL, &list) != ERROR_SUCCESS) return false;
    bool have = list->dwNumberOfItems != 0;
    bool adapter_changed = have != wifi.have_adapter ||
                           (have && memcmp(&wifi.adapter, &list->InterfaceInfo[0].InterfaceGuid, sizeof(GUID)));
    if (adapter_changed) {
        wifi_clear_scan();
        wifi.have_adapter = have;
        wifi.connected = false;
    }
    if (have) {
        const WLAN_INTERFACE_INFO *adapter = &list->InterfaceInfo[0];
        wifi.adapter = adapter->InterfaceGuid;
        if (!WideCharToMultiByte(CP_UTF8, 0, adapter->strInterfaceDescription, -1, wifi.view.adapter,
                                 sizeof(wifi.view.adapter), NULL, NULL))
            strcpy(wifi.view.adapter, "Wi-Fi");
    } else strcpy(wifi.view.adapter, "Wi-Fi");
    WlanFreeMemory(list);

    bool connected = wifi.connected;
    DOT11_SSID ssid = wifi.connected_ssid;
    DWORD auth = wifi.connected_auth;
    if (have) wifi_connection();
    if (have && !wifi.scanned) {
        wifi_scan();
        return true;
    }
    wifi_build_view();
    return adapter_changed || connected != wifi.connected ||
           (wifi.connected && (!wifi_ssid_equal(&ssid, &wifi.connected_ssid) || auth != wifi.connected_auth));
}

static void WINAPI wifi_notify(WLAN_NOTIFICATION_DATA *event, void *context)
{
    if (event->NotificationSource != WLAN_NOTIFICATION_SOURCE_ACM) return;
    DWORD reason = 0;
    if (event->NotificationCode == wlan_notification_acm_connection_complete &&
        event->pData && event->dwDataSize >= offsetof(WLAN_CONNECTION_NOTIFICATION_DATA, dwFlags)) {
        const WLAN_CONNECTION_NOTIFICATION_DATA *data = event->pData;
        reason = data->wlanReasonCode;
    } else if (event->NotificationCode == wlan_notification_acm_scan_fail && event->pData &&
               event->dwDataSize >= sizeof(reason)) {
        memcpy(&reason, event->pData, sizeof(reason));
    } else if (event->NotificationCode != wlan_notification_acm_scan_complete) return;
    PostMessageW((HWND)context, SETTINGS_WIFI_EVENT, event->NotificationCode, reason);
}

static bool wifi_event(WPARAM event, LPARAM status)
{
    if (wifi.job == WIFI_SCAN && (event == wlan_notification_acm_scan_complete ||
                                 event == wlan_notification_acm_scan_fail)) {
        wifi.job = WIFI_IDLE;
        wifi.scanned = true;
        if (event == wlan_notification_acm_scan_complete) wifi_collect_scan();
        else wifi_error("The scan failed", (DWORD)status);
    } else if ((wifi.job == WIFI_CONNECT && event == wlan_notification_acm_connection_complete) ||
               (wifi.job == WIFI_DISCONNECT && event == SETTINGS_WIFI_DISCONNECT_DONE)) {
        WifiJob previous = wifi.job;
        wifi.job = WIFI_IDLE;
        wifi_connection();
        if (previous == WIFI_DISCONNECT && (status || wifi.connected)) {
            if (status) wifi_error("Could not disconnect from the network", (DWORD)status);
            else strcpy(wifi.view.note, "Could not disconnect from the network.");
        } else if (status) {
            WCHAR reason[96];
            if (WlanReasonCodeToString((DWORD)status, ARRAYSIZE(reason), reason, NULL) ||
                !WideCharToMultiByte(CP_UTF8, 0, reason, -1, wifi.view.note, sizeof(wifi.view.note), NULL, NULL))
                wifi_error("The connection failed", (DWORD)status);
        } else if (previous == WIFI_CONNECT && !wifi.connected) {
            strcpy(wifi.view.note, "The connection failed.");
        } else {
            char diagnostic[100];
            if (previous == WIFI_CONNECT)
                snprintf(diagnostic, sizeof(diagnostic), "[SETTINGS] Wi-Fi: connected to %s\n", wifi.target);
            else strcpy(diagnostic, "[SETTINGS] Wi-Fi: disconnected\n");
            OutputDebugStringA(diagnostic);
            wifi.view.selected = -1;
            wifi.view.note[0] = 0;
            wifi_fields_clear();
        }
    } else return false;
    wifi_build_view();
    return wifi.active;
}

static void wifi_open(HWND window)
{
    wifi.window = window;
    wifi.active = true;
    wifi.scanned = false;
    if (!wifi.client) {
        DWORD version;
        if (!WlanOpenHandle(WLAN_CLIENT_VERSION_LONGHORN, NULL, &version, &wifi.client) &&
            WlanRegisterNotification(wifi.client, WLAN_NOTIFICATION_SOURCE_ACM, FALSE, wifi_notify, window, NULL, NULL)) {
            WlanCloseHandle(wifi.client, NULL);
            wifi.client = NULL;
        }
    }
    if (!wifi.client) {
        wifi.view.selected = -1;
        strcpy(wifi.view.adapter, "Wi-Fi");
        wifi_build_view();
    } else wifi_tick();
}

static void wifi_leave(void)
{
    wifi.active = false;
    wifi.view.selected = -1;
    wifi_fields_clear();
}

static void wifi_close(void)
{
    wifi_leave();
    if (wifi.client) WlanCloseHandle(wifi.client, NULL);
    wifi_clear_scan();
}

/* Non-privileged 802.1X credentials are set as per-user, DPAPI-protected
 * EapHost user data. WlanConnect copies them before it starts its worker. */
static void wifi_xml_escape(const char *text, WCHAR *out)
{
    WCHAR input[65];
    if (!MultiByteToWideChar(CP_UTF8, 0, text, -1, input, ARRAYSIZE(input))) {
        *out = 0;
        return;
    }
    for (const WCHAR *p = input; *p; ++p) {
        const WCHAR *entity;
        switch (*p) {
        case L'&': entity = L"&amp;"; break;
        case L'<': entity = L"&lt;"; break;
        case L'>': entity = L"&gt;"; break;
        case L'"': entity = L"&quot;"; break;
        case L'\'': entity = L"&apos;"; break;
        default: *out++ = *p; continue;
        }
        size_t length = wcslen(entity);
        memcpy(out, entity, length * sizeof(*out));
        out += length;
    }
    *out = 0;
    wifi_wipe(input, sizeof(input));
}

static DWORD wifi_profile_connect(WLAN_CONNECTION_PARAMETERS *connection, const WLAN_AVAILABLE_NETWORK *network)
{
    static unsigned next_profile;
    WCHAR profile[64], ssid[40 * 6], secret[65 * 6], xml[1600];
    char name[40];
    bool enterprise = wifi_is_enterprise(network);
    bool peap = enterprise && wifi.key[0];
    wifi_ssid_name(&network->dot11Ssid, name);
    wifi_xml_escape(name, ssid);
    swprintf(profile, ARRAYSIZE(profile), L"NovaOS Settings Wi-Fi %08lx-%08lx-%u", GetCurrentProcessId(),
             GetTickCount(), ++next_profile);

    LPCWSTR auth = L"WPA2PSK";
    if (network->dot11DefaultAuthAlgorithm == DOT11_AUTH_ALGO_WPA3_SAE) auth = L"WPA3SAE";
    else if (network->dot11DefaultAuthAlgorithm == DOT11_AUTH_ALGO_WPA3_ENT) auth = L"WPA3ENT";
    else if (enterprise) auth = L"WPA2";

    size_t offset = (size_t)swprintf(xml, ARRAYSIZE(xml),
        L"<WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\">"
        L"<name>%ls</name><SSIDConfig><SSID><name>%ls</name></SSID></SSIDConfig>"
        L"<connectionType>ESS</connectionType><connectionMode>manual</connectionMode>"
        L"<MSM><security><authEncryption><authentication>%ls</authentication><encryption>AES</encryption>"
        L"<useOneX>%ls</useOneX></authEncryption>", profile, ssid, auth, enterprise ? L"true" : L"false");
    if (offset >= ARRAYSIZE(xml)) return ERROR_INVALID_DATA;
    int written;
    if (enterprise) {
        written = swprintf(xml + offset, ARRAYSIZE(xml) - offset,
            L"<OneX xmlns=\"http://www.microsoft.com/networking/OneX/v1\"><EAPConfig>"
            L"<EapHostConfig xmlns=\"http://www.microsoft.com/provisioning/EapHostConfig\"><EapMethod>"
            L"<Type xmlns=\"http://www.microsoft.com/provisioning/EapCommon\">%d</Type>"
            L"</EapMethod></EapHostConfig></EAPConfig></OneX></security></MSM></WLANProfile>", peap ? 25 : 13);
    } else {
        wifi_xml_escape(wifi.key, secret);
        written = swprintf(xml + offset, ARRAYSIZE(xml) - offset,
            L"<sharedKey><keyType>%ls</keyType><protected>false</protected><keyMaterial>%ls</keyMaterial>"
            L"</sharedKey></security></MSM></WLANProfile>", strlen(wifi.key) == 64 ? L"networkKey" : L"passPhrase", secret);
        wifi_wipe(secret, sizeof(secret));
    }

    DWORD error = ERROR_INVALID_DATA;
    if (written >= 0 && (size_t)written < ARRAYSIZE(xml) - offset) {
        connection->wlanConnectionMode = wlan_connection_mode_temporary_profile;
        connection->strProfile = xml;
        if (enterprise && wifi.user[0]) {
            DWORD reason;
            error = WlanSetProfile(wifi.client, &wifi.adapter, WLAN_PROFILE_USER, xml, NULL, FALSE, NULL, &reason);
            if (!error) {
                WCHAR user[64 * 6], credentials[1200];
                wifi_xml_escape(wifi.user, user);
                wifi_xml_escape(wifi.key, secret);
                int length = swprintf(credentials, ARRAYSIZE(credentials),
                    L"<EapHostUserCredentials xmlns=\"http://www.microsoft.com/provisioning/EapHostUserCredentials\">"
                    L"<EapMethod><Type>%d</Type></EapMethod><Credentials><Username>%ls</Username>"
                    L"<Password>%ls</Password></Credentials></EapHostUserCredentials>", peap ? 25 : 13, user, secret);
                wifi_wipe(user, sizeof(user));
                wifi_wipe(secret, sizeof(secret));
                error = length < 0 || (size_t)length >= ARRAYSIZE(credentials) ? ERROR_INVALID_DATA :
                        WlanSetProfileEapXmlUserData(wifi.client, &wifi.adapter, profile, 0, credentials, NULL);
                wifi_wipe(credentials, sizeof(credentials));
                if (!error) error = WlanConnect(wifi.client, &wifi.adapter, connection, NULL);
                WlanDeleteProfile(wifi.client, &wifi.adapter, profile, NULL);
            }
        } else error = WlanConnect(wifi.client, &wifi.adapter, connection, NULL);
    }
    wifi_wipe(xml, sizeof(xml));
    return error;
}

static void wifi_connect(void)
{
    WLAN_AVAILABLE_NETWORK *network = wifi_selection();
    if (wifi.job != WIFI_IDLE || !network || wifi_row_connected(network)) return;
    wifi_ssid_name(&network->dot11Ssid, wifi.target);
    if (!network->bNetworkConnectable || !network->dot11Ssid.uSSIDLength) {
        snprintf(wifi.view.note, sizeof(wifi.view.note), "\"%s\" uses security NovaOS does not support yet.",
                 wifi.target);
        return;
    }

    bool enterprise = wifi_is_enterprise(network);
    bool saved = enterprise && !wifi.user[0] && !wifi.key[0] && network->strProfileName[0];
    if (enterprise && wifi.key[0] && !wifi.user[0]) {
        snprintf(wifi.view.note, sizeof(wifi.view.note), "Type your user name for \"%s\".", wifi.target);
        wifi.user_focus = true;
        return;
    }
    if (!enterprise && network->bSecurityEnabled) {
        size_t length = strlen(wifi.key);
        if (!length) {
            snprintf(wifi.view.note, sizeof(wifi.view.note), "Type the network security key for \"%s\".", wifi.target);
            return;
        }
        bool hex = length == 64 && network->dot11DefaultAuthAlgorithm == DOT11_AUTH_ALGO_RSNA_PSK &&
                   strspn(wifi.key, "0123456789abcdefABCDEF") == length;
        if (!hex && (length < 8 || length > 63)) {
            strcpy(wifi.view.note, "A WPA2 passphrase is 8 to 63 characters, or 64 hexadecimal digits; "
                   "a WPA3 password 8 to 63 characters.");
            return;
        }
    }

    WLAN_CONNECTION_PARAMETERS connection = {
        .wlanConnectionMode = saved ? wlan_connection_mode_profile : wlan_connection_mode_discovery_unsecure,
        .strProfile = saved ? network->strProfileName : NULL,
        .pDot11Ssid = &network->dot11Ssid,
        .dot11BssType = DOT11_BSS_TYPE_INFRASTRUCTURE,
    };
    DWORD error = network->bSecurityEnabled && !saved ? wifi_profile_connect(&connection, network) :
                  WlanConnect(wifi.client, &wifi.adapter, &connection, NULL);
    if (error) wifi_error("The wireless adapter could not start the connection", error);
    else {
        wifi_wipe(wifi.key, sizeof(wifi.key));
        wifi.view.note[0] = 0;
        wifi.job = WIFI_CONNECT;
    }
}

typedef struct {
    HANDLE client;
    GUID adapter;
    HWND window;
} WifiDisconnectRequest;

static DWORD WINAPI wifi_disconnect_thread(void *context)
{
    WifiDisconnectRequest request = *(WifiDisconnectRequest *)context;
    HeapFree(GetProcessHeap(), 0, context);
    DWORD error = WlanDisconnect(request.client, &request.adapter, NULL);
    PostMessageW(request.window, SETTINGS_WIFI_EVENT, SETTINGS_WIFI_DISCONNECT_DONE, error);
    return 0;
}

static void wifi_disconnect(void)
{
    if (wifi.job != WIFI_IDLE || !wifi.connected) return;
    WifiDisconnectRequest *request = HeapAlloc(GetProcessHeap(), 0, sizeof(*request));
    if (!request) {
        wifi_error("Could not disconnect from the network", ERROR_NOT_ENOUGH_MEMORY);
        return;
    }
    *request = (WifiDisconnectRequest){wifi.client, wifi.adapter, wifi.window};
    HANDLE thread = CreateThread(NULL, 0, wifi_disconnect_thread, request, 0, NULL);
    if (!thread) {
        DWORD error = GetLastError();
        HeapFree(GetProcessHeap(), 0, request);
        wifi_error("Could not disconnect from the network", error);
        return;
    }
    CloseHandle(thread);
    wifi.job = WIFI_DISCONNECT;
    wifi.view.note[0] = 0;
}

static void wifi_choose(int next)
{
    if (wifi.view.selected != next) wifi_fields_clear();
    wifi.view.selected = next;
    wifi.view.note[0] = 0;
}

static void wifi_click(int x, int y, int w, int mouse_x, int mouse_y)
{
    if (!wifi.have_adapter) return;
    if (inside(SettingsWifiRefresh(x, y, w), mouse_x, mouse_y)) wifi_scan();
    else if (wifi.connected && inside(SettingsWifiDisconnect(x, y, w), mouse_x, mouse_y)) wifi_disconnect();
    else {
        WLAN_AVAILABLE_NETWORK *selected = wifi_selection();
        bool enterprise = selected && wifi_is_enterprise(selected);
        int selection = wifi.view.selected;
        int row = SettingsWifiRowY(y, selection, selection, enterprise);
        if (selected && !wifi_row_connected(selected) &&
            inside(SettingsWifiConnect(x, row, w, enterprise), mouse_x, mouse_y)) wifi_connect();
        else if (selected && enterprise && inside(SettingsWifiUser(x, row, w), mouse_x, mouse_y)) wifi.user_focus = true;
        else if (selected && inside(SettingsWifiKey(x, row, w, enterprise), mouse_x, mouse_y)) wifi.user_focus = false;
        else {
            for (unsigned i = 0; i < wifi.view.count; ++i) {
                row = SettingsWifiRowY(y, (int)i, selection, enterprise);
                if (inside(SETTINGS_RECT(x, row, w, SETTINGS_WIFI_ROW_H - 8), mouse_x, mouse_y)) {
                    wifi_choose(selection == (int)i ? -1 : (int)i);
                    break;
                }
            }
        }
    }
    wifi_build_view();
}

static bool wifi_key(WPARAM key)
{
    int selected = wifi.view.selected;
    int count = (int)wifi.view.count;
    if (key == VK_F5) wifi_scan();
    else if (key == VK_DOWN && count) wifi_choose(selected + 1 < count ? selected + 1 : count - 1);
    else if (key == VK_UP && selected >= 0) wifi_choose(selected > 0 ? selected - 1 : 0);
    else if (selected < 0) return false;
    else if (key == VK_ESCAPE) wifi_choose(-1);
    else if (key == VK_RETURN) wifi_connect();
    else if (key == VK_TAB && wifi_is_enterprise(wifi_selection())) wifi.user_focus = !wifi.user_focus;
    else return false;
    wifi_build_view();
    return true;
}

static bool wifi_char(WPARAM ch)
{
    WLAN_AVAILABLE_NETWORK *network = wifi_selection();
    if (!network || !network->bSecurityEnabled || wifi_row_connected(network)) return false;
    bool user = wifi_is_enterprise(network) && wifi.user_focus;
    char *field = user ? wifi.user : wifi.key;
    size_t capacity = user ? sizeof(wifi.user) : sizeof(wifi.key);
    size_t length = strlen(field);
    if (ch == '\b' && length) field[length - 1] = 0;
    else if (ch >= ' ' && ch <= '~' && length + 1 < capacity) {
        field[length] = (char)ch;
        field[length + 1] = 0;
    } else return false;
    wifi_build_view();
    return true;
}
