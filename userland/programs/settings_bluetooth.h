/* Native Bluetooth Settings uses bthprops for the radio and its devices. */
#pragma once

#include <bluetoothapis.h>
#include <guiddef.h>

#define UiPaintButton paint_ethernet_button
#include "../../kernel/apps/settings_bluetooth.inc"
#undef UiPaintButton

typedef enum { BT_REFRESH, BT_SCAN, BT_PAIR, BT_REMOVE } BluetoothAction;

typedef struct {
    ULONGLONG address;
    DWORD class_of_device;
    bool paired, connected, input, audio;
    char name[64];
} BluetoothRow;

typedef struct {
    ULONGLONG radio;
    char radio_state[192];
    unsigned count;
    BluetoothRow rows[NOVA_WM_SETTINGS_BLUETOOTH_MAX_ROWS];
} BluetoothPage;

static const GUID bluetooth_services[] = {
    {0x1124, 0, 0x1000, {0x80, 0, 0, 0x80, 0x5f, 0x9b, 0x34, 0xfb}}, /* HID */
    {0x111e, 0, 0x1000, {0x80, 0, 0, 0x80, 0x5f, 0x9b, 0x34, 0xfb}}, /* Hands-Free */
    {0x110b, 0, 0x1000, {0x80, 0, 0, 0x80, 0x5f, 0x9b, 0x34, 0xfb}}, /* Audio Sink */
};

static BluetoothPage bluetooth, bluetooth_result;
static HANDLE bluetooth_worker;
static BluetoothAction bluetooth_action, bluetooth_queued_action;
static BluetoothRow bluetooth_target, bluetooth_queued_target;
static ULONGLONG bluetooth_selected, bluetooth_action_radio;
static bool bluetooth_scanned, bluetooth_queued, bluetooth_snapshot_valid;
static char bluetooth_note[160];

static void bluetooth_address(ULONGLONG address, char text[18])
{
    snprintf(text, 18, "%02X:%02X:%02X:%02X:%02X:%02X",
             (unsigned)(address >> 40) & 255, (unsigned)(address >> 32) & 255,
             (unsigned)(address >> 24) & 255, (unsigned)(address >> 16) & 255,
             (unsigned)(address >> 8) & 255, (unsigned)address & 255);
}

static const char *bluetooth_kind(DWORD cod)
{
    unsigned major = (cod >> 8) & 31, minor = (cod >> 2) & 63;
    switch (major) {
    case 1: return "Computer";
    case 2: return "Phone";
    case 4: return minor == 1 || minor == 2 ? "Headset" : minor == 6 ? "Headphones" : "Audio";
    case 5: return (minor >> 4) == 1 ? "Keyboard" : (minor >> 4) == 2 ? "Mouse" : (minor >> 4) == 3 ? "Keyboard and mouse"
                   : (minor & 15) == 1 || (minor & 15) == 2 ? "Game controller" : "Input device";
    case 6: return "Printer or camera";
    default: return "Device";
    }
}

static DWORD bluetooth_list(HANDLE radio, bool inquiry)
{
    BLUETOOTH_DEVICE_SEARCH_PARAMS params = {
        .dwSize = sizeof(params), .hRadio = radio, .fIssueInquiry = inquiry, .cTimeoutMultiplier = 8,
        .fReturnAuthenticated = TRUE, .fReturnRemembered = TRUE, .fReturnConnected = TRUE, .fReturnUnknown = TRUE,
    };
    BLUETOOTH_DEVICE_INFO device = {.dwSize = sizeof(device)};
    HBLUETOOTH_DEVICE_FIND list = BluetoothFindFirstDevice(&params, &device);
    if (!list) {
        DWORD error = GetLastError();
        return error == ERROR_NO_MORE_ITEMS ? ERROR_SUCCESS : error;
    }
    do {
        BluetoothRow *row = &bluetooth_result.rows[bluetooth_result.count++];
        row->address = device.Address.ullLong;
        row->class_of_device = device.ulClassofDevice;
        row->connected = device.fConnected;
        row->paired = device.fAuthenticated || device.fRemembered;
        char utf8[BLUETOOTH_MAX_NAME_SIZE * 3 + 1];
        if (WideCharToMultiByte(CP_UTF8, 0, device.szName, -1, utf8, sizeof(utf8), NULL, NULL) && utf8[0])
            snprintf(row->name, sizeof(row->name), "%s", utf8);
        else bluetooth_address(row->address, row->name);
        if (row->paired) {
            GUID services[16];
            DWORD count = ARRAYSIZE(services);
            if (!BluetoothEnumerateInstalledServices(radio, &device, &count, services)) {
                for (unsigned i = 0; i < count; i++) {
                    row->input |= IsEqualGUID(&services[i], &bluetooth_services[0]);
                    row->audio |= IsEqualGUID(&services[i], &bluetooth_services[1]) ||
                                  IsEqualGUID(&services[i], &bluetooth_services[2]);
                }
            }
        }
    } while (bluetooth_result.count < ARRAYSIZE(bluetooth_result.rows) && BluetoothFindNextDevice(list, &device));
    BluetoothFindDeviceClose(list);
    return ERROR_SUCCESS;
}

static DWORD WINAPI bluetooth_run(void *unused)
{
    (void)unused;
    memset(&bluetooth_result, 0, sizeof(bluetooth_result));
    bluetooth_snapshot_valid = false;
    BLUETOOTH_FIND_RADIO_PARAMS params = {.dwSize = sizeof(params)};
    HANDLE radio;
    HBLUETOOTH_RADIO_FIND find = BluetoothFindFirstRadio(&params, &radio);
    if (!find) {
        if (bluetooth_action == BT_PAIR || bluetooth_action == BT_REMOVE) return GetLastError();
        bluetooth_snapshot_valid = GetLastError() == ERROR_NO_MORE_ITEMS;
        return ERROR_SUCCESS;
    }
    BluetoothFindRadioClose(find);
    BLUETOOTH_RADIO_INFO info = {.dwSize = sizeof(info)};
    DWORD error = BluetoothGetRadioInfo(radio, &info);
    if (error) {
        CloseHandle(radio);
        return error;
    }
    bluetooth_result.radio = info.address.ullLong;
    char name[128] = {0}, address[18];
    WideCharToMultiByte(CP_UTF8, 0, info.szName, -1, name, sizeof(name), NULL, NULL);
    bluetooth_address(bluetooth_result.radio, address);
    snprintf(bluetooth_result.radio_state, sizeof(bluetooth_result.radio_state), "On  -  %s as \"%s\" (%s)",
             BluetoothIsDiscoverable(radio) ? "Discoverable" : "Connectable", name, address);

    HANDLE operation = NULL;
    if (bluetooth_action != BT_REFRESH) {
        operation = CreateMutexW(NULL, FALSE, L"Local\\NovaBluetoothSettingsOperation");
        DWORD wait = operation ? WaitForSingleObject(operation, 0) : WAIT_FAILED;
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
            if (operation) CloseHandle(operation);
            CloseHandle(radio);
            return ERROR_BUSY;
        }
    }
    if (bluetooth_action == BT_PAIR || bluetooth_action == BT_REMOVE) {
        BLUETOOTH_ADDRESS remote = {.ullLong = bluetooth_target.address};
        if (bluetooth_result.radio != bluetooth_action_radio) error = ERROR_NOT_FOUND;
        else if (bluetooth_action == BT_REMOVE) error = BluetoothRemoveDevice(&remote);
        else {
            BLUETOOTH_DEVICE_INFO device = {.dwSize = sizeof(device), .Address = remote};
            error = BluetoothAuthenticateDeviceEx(NULL, radio, &device, NULL, BLUETOOTH_MITM_ProtectionNotRequired);
            if (!error)
                for (unsigned i = 0; i < ARRAYSIZE(bluetooth_services); i++)
                    BluetoothSetServiceState(radio, &device, &bluetooth_services[i], BLUETOOTH_SERVICE_ENABLE);
        }
    }
    DWORD read_error = bluetooth_list(radio, bluetooth_action == BT_SCAN);
    bluetooth_snapshot_valid = !read_error || (bluetooth_action == BT_SCAN && !bluetooth_list(radio, false));
    if (operation) {
        ReleaseMutex(operation);
        CloseHandle(operation);
    }
    CloseHandle(radio);
    return bluetooth_action == BT_PAIR || bluetooth_action == BT_REMOVE ? error : read_error;
}

static void bluetooth_start(BluetoothAction action, const BluetoothRow *target)
{
    if (bluetooth_worker) return;
    bluetooth_action = action;
    bluetooth_action_radio = bluetooth.radio;
    if (target) bluetooth_target = *target;
    if (action != BT_REFRESH) bluetooth_note[0] = 0;
    bluetooth_worker = CreateThread(NULL, 0, bluetooth_run, NULL, 0, NULL);
    if (!bluetooth_worker && action != BT_REFRESH)
        strcpy(bluetooth_note, "Bluetooth is busy; try again.");
}

static void bluetooth_request(BluetoothAction action, const BluetoothRow *target)
{
    if (!bluetooth_worker) bluetooth_start(action, target);
    else if (bluetooth_action == BT_REFRESH && !bluetooth_queued) {
        bluetooth_queued = true;
        bluetooth_queued_action = action;
        bluetooth_queued_target = target ? *target : (BluetoothRow){0};
    }
}

static bool bluetooth_poll(void)
{
    if (!bluetooth_worker || WaitForSingleObject(bluetooth_worker, 0) != WAIT_OBJECT_0) return false;
    DWORD error;
    if (!GetExitCodeThread(bluetooth_worker, &error)) error = GetLastError();
    CloseHandle(bluetooth_worker);
    bluetooth_worker = NULL;
    bool changed = bluetooth_action != BT_REFRESH;
    if (bluetooth_snapshot_valid) {
        changed |= memcmp(&bluetooth, &bluetooth_result, sizeof(bluetooth)) != 0;
        if (bluetooth.radio != bluetooth_result.radio) {
            bluetooth_scanned = false;
            bluetooth_selected = 0;
            bluetooth_queued = false;
        }
        bluetooth = bluetooth_result;
    }
    if (bluetooth_action == BT_SCAN && error != ERROR_BUSY) {
        bluetooth_scanned = bluetooth.radio != 0;
        if (!error) {
            unsigned nearby = 0;
            for (unsigned i = 0; i < bluetooth.count; i++) nearby += !bluetooth.rows[i].paired;
            char line[96];
            snprintf(line, sizeof(line), "[SETTINGS] Bluetooth: %u device(s) found", nearby);
            OutputDebugStringA(line);
        } else snprintf(bluetooth_note, sizeof(bluetooth_note), "The search for devices failed (0x%08lx).", error);
    } else if (error == ERROR_BUSY && bluetooth_action != BT_REFRESH) {
        strcpy(bluetooth_note, "Bluetooth is busy; try again.");
    } else if (bluetooth_action == BT_PAIR || bluetooth_action == BT_REMOVE) {
        if (!error) {
            char line[112];
            snprintf(line, sizeof(line), "[SETTINGS] Bluetooth: %s %s",
                     bluetooth_action == BT_PAIR ? "paired with" : "removed", bluetooth_target.name);
            OutputDebugStringA(line);
            if (bluetooth_action == BT_REMOVE) bluetooth_selected = 0;
        } else snprintf(bluetooth_note, sizeof(bluetooth_note),
                        bluetooth_action == BT_PAIR ?
                            "Couldn't pair with %s (0x%08lx). Make sure it is on and ready to pair, then try again." :
                            "Couldn't remove %s (0x%08lx).", bluetooth_target.name, error);
    }
    return changed;
}

static void bluetooth_enter(void)
{
    bluetooth_scanned = false;
    bluetooth_selected = 0;
    bluetooth_note[0] = 0;
    bluetooth_start(bluetooth.radio ? BT_SCAN : BT_REFRESH, NULL);
}

static bool bluetooth_tick(bool visible)
{
    bool changed = bluetooth_poll();
    if (bluetooth_worker) return changed;
    if (bluetooth_queued) {
        bluetooth_queued = false;
        bluetooth_start(bluetooth_queued_action, &bluetooth_queued_target);
        return true;
    }
    if (!visible) return changed;
    if (bluetooth.radio && !bluetooth_scanned) {
        bluetooth_start(BT_SCAN, NULL);
        return true;
    }
    bluetooth_start(BT_REFRESH, NULL);
    return changed;
}

static void bluetooth_describe(NovaWmSettingsBluetoothInfo *page, const BluetoothRow **order)
{
    memset(page, 0, sizeof(*page));
    if (!bluetooth.radio) {
        strcpy(page->state, "No Bluetooth radio found");
        return;
    }
    bool active = bluetooth_worker && bluetooth_action != BT_REFRESH;
    page->flags = NOVA_WM_BLUETOOTH_RADIO;
    if (bluetooth_scanned) page->flags |= NOVA_WM_BLUETOOTH_SCANNED;
    if (active && bluetooth_action == BT_SCAN) page->flags |= NOVA_WM_BLUETOOTH_SEARCHING;
    snprintf(page->state, sizeof(page->state), "%s", bluetooth.radio_state);
    snprintf(page->note, sizeof(page->note), "%s", bluetooth_note);
    for (unsigned pass = 0; pass < 2; pass++) {
        for (unsigned i = 0; i < bluetooth.count; i++) {
            const BluetoothRow *item = &bluetooth.rows[i];
            if (item->paired != (pass == 0)) continue;
            NovaWmSettingsBluetoothRow *row = &page->rows[page->count];
            order[page->count++] = item;
            page->paired += item->paired;
            bool selected = bluetooth_selected == item->address;
            if (selected) row->flags |= NOVA_WM_BLUETOOTH_ROW_SELECTED;
            if (item->connected) row->flags |= NOVA_WM_BLUETOOTH_ROW_CONNECTED;
            snprintf(row->name, sizeof(row->name), "%s", item->name);
            bool working_on_row = active && bluetooth_action != BT_SCAN && item->address == bluetooth_target.address;
            const char *state = working_on_row ? (bluetooth_action == BT_PAIR ? "Pairing..." : "Removing...") :
                                item->connected ? "Connected" : item->paired ? "Paired" : "Not paired";
            snprintf(row->detail, sizeof(row->detail), "%s  -  %s%s", bluetooth_kind(item->class_of_device), state,
                     item->audio ? "  -  Audio" : item->input ? "  -  Input" : "");
            if (selected && !active)
                row->button = item->paired ? NOVA_WM_BLUETOOTH_BUTTON_REMOVE : NOVA_WM_BLUETOOTH_BUTTON_PAIR;
        }
    }
}

static int bluetooth_height(void)
{
    NovaWmSettingsBluetoothInfo page;
    const BluetoothRow *order[NOVA_WM_SETTINGS_BLUETOOTH_MAX_ROWS];
    bluetooth_describe(&page, order);
    return SettingsBluetoothBodyHeight(&page);
}

static void bluetooth_paint(int x, int y, int w)
{
    NovaWmSettingsBluetoothInfo page;
    const BluetoothRow *order[NOVA_WM_SETTINGS_BLUETOOTH_MAX_ROWS];
    bluetooth_describe(&page, order);
    SettingsPaintBluetooth(&page, x, y, w);
}

static bool bluetooth_mouse(int x, int y, int w, int mx, int my)
{
    if (!bluetooth.radio) return false;
    if (inside(SettingsBluetoothAdd(x, y, w), mx, my)) {
        bluetooth_request(BT_SCAN, NULL);
        return true;
    }
    NovaWmSettingsBluetoothInfo page;
    const BluetoothRow *order[NOVA_WM_SETTINGS_BLUETOOTH_MAX_ROWS];
    bluetooth_describe(&page, order);
    for (unsigned i = 0; i < page.count; i++) {
        int top = y + SettingsBluetoothRowY(page.paired, i);
        GdiRect button = SettingsBluetoothButton(x, top + SETTINGS_BLUETOOTH_BUTTON_Y, w);
        if (page.rows[i].button && inside(button, mx, my)) {
            bluetooth_request(order[i]->paired ? BT_REMOVE : BT_PAIR, order[i]);
            return true;
        }
        if (inside(SETTINGS_RECT(x, top, w, SETTINGS_BLUETOOTH_ROW_H - 8), mx, my)) {
            bluetooth_selected = bluetooth_selected == order[i]->address ? 0 : order[i]->address;
            bluetooth_note[0] = 0;
            return true;
        }
    }
    return false;
}

static bool bluetooth_key(WPARAM key)
{
    if (!bluetooth.radio) return false;
    if (key == VK_F5) {
        bluetooth_request(BT_SCAN, NULL);
        return true;
    }
    NovaWmSettingsBluetoothInfo page;
    const BluetoothRow *order[NOVA_WM_SETTINGS_BLUETOOTH_MAX_ROWS];
    bluetooth_describe(&page, order);
    int selected = -1;
    for (unsigned i = 0; i < page.count; i++)
        if (order[i]->address == bluetooth_selected) selected = (int)i;
    if (key == VK_DOWN && page.count) {
        if (selected + 1 < (int)page.count) selected++;
        bluetooth_selected = order[selected]->address;
        bluetooth_note[0] = 0;
        return true;
    }
    if (selected < 0) return false;
    switch (key) {
    case VK_UP:
        bluetooth_selected = order[selected > 0 ? selected - 1 : 0]->address;
        bluetooth_note[0] = 0;
        return true;
    case VK_ESCAPE:
        bluetooth_selected = 0;
        return true;
    case VK_RETURN:
        if (!order[selected]->paired) bluetooth_request(BT_PAIR, order[selected]);
        return true;
    case VK_DELETE:
        if (order[selected]->paired) bluetooth_request(BT_REMOVE, order[selected]);
        return true;
    }
    return false;
}
