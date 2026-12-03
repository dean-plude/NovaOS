/* Time & language uses Win32 locale, time-zone and input language APIs. */
#pragma once

#define SETTINGS_TIME_BUTTON(rect, label) recovery_button(rect, label, true)
#define SETTINGS_TIME_VALUE_ROW system_value
#include "../../kernel/apps/settings_time.inc"
#undef SETTINGS_TIME_BUTTON
#undef SETTINGS_TIME_VALUE_ROW

static const WCHAR time_zones_key[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones";
static const WCHAR keyboard_layouts_key[] = L"SYSTEM\\CurrentControlSet\\Control\\Keyboard Layouts";

static void time_choice_label(LPCWSTR key, LPCWSTR child, LPCWSTR property, WCHAR out[128])
{
    WCHAR path[256];
    if (lstrlenW(key) + 1 + lstrlenW(child) >= 256) {
        out[0] = 0;
        return;
    }
    lstrcpyW(path, key);
    lstrcatW(path, L"\\");
    lstrcatW(path, child);
    DWORD size = 128 * sizeof(WCHAR);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, path, property, RRF_RT_REG_SZ, NULL, out, &size) != ERROR_SUCCESS)
        lstrcpynW(out, child, 128);
}

static void paint_time_language(int x, int y, int width)
{
    NovaWmSettingsTimeInfo info = {0};
    WCHAR locale[LOCALE_NAME_MAX_LENGTH];
    char locale_utf8[32] = "";
    DWORD size = sizeof(locale);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\International", L"LocaleName",
                     RRF_RT_REG_SZ, NULL, locale, &size) != ERROR_SUCCESS &&
        !GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH))
        locale[0] = 0;
    WideCharToMultiByte(CP_UTF8, 0, locale, -1, locale_utf8, sizeof(locale_utf8), NULL, NULL);
    for (unsigned i = 0; i < NOVA_WM_SETTINGS_TIME_FORMATS; ++i) {
        const SettingsTimeFormat *format = SettingsTimeFormatAt(i);
        if (stricmp(format->name, locale_utf8)) continue;
        info.active_format = i + 1;
        snprintf(info.regional, sizeof(info.regional), "%s  (%s)", format->label, locale_utf8);
        break;
    }
    if (!info.active_format) snprintf(info.regional, sizeof(info.regional), "%s", locale_utf8);
    WCHAR label[128], keyboard[KL_NAMELENGTH];
    DYNAMIC_TIME_ZONE_INFORMATION zone;
    if (GetDynamicTimeZoneInformation(&zone) != TIME_ZONE_ID_INVALID) {
        time_choice_label(time_zones_key, zone.TimeZoneKeyName, L"Display", label);
        WideCharToMultiByte(CP_UTF8, 0, label, -1, info.zone, sizeof(info.zone), NULL, NULL);
    }
    if (GetKeyboardLayoutNameW(keyboard)) {
        time_choice_label(keyboard_layouts_key, keyboard, L"Layout Text", label);
        WideCharToMultiByte(CP_UTF8, 0, label, -1, info.keyboard, sizeof(info.keyboard), NULL, NULL);
    }
    SettingsPaintTimeInfo(&info, x, y, width);
}

static UINT choose_time_item(HWND window, HMENU menu, GdiRect button)
{
    POINT anchor = {px(button.x), px(button.y + button.h)};
    ClientToScreen(window, &anchor);
    UINT choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, anchor.x, anchor.y, 0, window, NULL);
    DestroyMenu(menu);
    return choice;
}

static void choose_time_zone(HWND window, GdiRect button)
{
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    DYNAMIC_TIME_ZONE_INFORMATION zone, current = {0};
    GetDynamicTimeZoneInformation(&current);
    for (DWORD i = 0; EnumDynamicTimeZoneInformation(i, &zone) == ERROR_SUCCESS; ++i) {
        WCHAR label[128];
        time_choice_label(time_zones_key, zone.TimeZoneKeyName, L"Display", label);
        UINT flags = MF_STRING;
        if (!lstrcmpiW(zone.TimeZoneKeyName, current.TimeZoneKeyName)) flags |= MF_CHECKED;
        if (!AppendMenuW(menu, flags, i + 1, label)) break;
    }
    UINT choice = choose_time_item(window, menu, button);
    if (choice && EnumDynamicTimeZoneInformation(choice - 1, &zone) == ERROR_SUCCESS &&
        !SetDynamicTimeZoneInformation(&zone))
        MessageBoxW(window, L"The time zone could not be changed.", L"Time & language", MB_OK | MB_ICONWARNING);
}

static void choose_keyboard(HWND window, GdiRect button)
{
    HKEY layouts;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, keyboard_layouts_key, 0, KEY_READ, &layouts)) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) { RegCloseKey(layouts); return; }
    WCHAR current[KL_NAMELENGTH] = L"";
    GetKeyboardLayoutNameW(current);
    for (DWORD i = 0; ; ++i) {
        WCHAR id[KL_NAMELENGTH], label[128];
        DWORD size = KL_NAMELENGTH;
        if (RegEnumKeyExW(layouts, i, id, &size, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        time_choice_label(keyboard_layouts_key, id, L"Layout Text", label);
        UINT flags = MF_STRING;
        if (!lstrcmpiW(id, current)) flags |= MF_CHECKED;
        if (!AppendMenuW(menu, flags, i + 1, label)) break;
    }
    UINT choice = choose_time_item(window, menu, button);
    WCHAR id[KL_NAMELENGTH];
    DWORD size = KL_NAMELENGTH;
    if (choice && RegEnumKeyExW(layouts, choice - 1, id, &size, NULL, NULL, NULL, NULL) == ERROR_SUCCESS) {
        HKL layout = LoadKeyboardLayoutW(id, 0);
        if (!layout || !SystemParametersInfoW(SPI_SETDEFAULTINPUTLANG, 0, &layout, 0))
            MessageBoxW(window, L"The keyboard layout could not be changed.", L"Time & language", MB_OK | MB_ICONWARNING);
    }
    RegCloseKey(layouts);
}

static void time_language_click(HWND window, int left, int top, int width, int x, int y)
{
    GdiRect zone = SettingsTimeChangeButton(left, top + SETTINGS_TIME_ZONE_Y, width);
    GdiRect keyboard = SettingsTimeChangeButton(left, top + SETTINGS_TIME_KEYBOARD_Y, width);
    if (inside(zone, x, y)) { choose_time_zone(window, zone); return; }
    if (inside(keyboard, x, y)) { choose_keyboard(window, keyboard); return; }

    int columns = SettingsTimeColumns(width);
    for (unsigned i = 0; i < NOVA_WM_SETTINGS_TIME_FORMATS; ++i) {
        int cx = left + (i % columns) * (SETTINGS_TIME_CHIP_W + SETTINGS_DISPLAY_CHIP_GAP);
        int cy = top + SETTINGS_TIME_FORMATS_Y + (i / columns) * (SETTINGS_DISPLAY_CHIP_H + SETTINGS_DISPLAY_CHIP_GAP);
        if (!inside(SETTINGS_RECT(cx, cy, SETTINGS_TIME_CHIP_W, SETTINGS_DISPLAY_CHIP_H), x, y)) continue;
        WCHAR command[128] = L"\"C:\\Windows\\System32\\intl.exe\" ";
        int used = lstrlenW(command);
        if (!MultiByteToWideChar(CP_UTF8, 0, SettingsTimeFormatAt(i)->name, -1, command + used, 128 - used))
            return;
        STARTUPINFOW startup = {.cb = sizeof(startup)};
        PROCESS_INFORMATION process;
        if (CreateProcessW(NULL, command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &startup, &process)) {
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
        } else MessageBoxW(window, L"The regional format could not be changed.", L"Time & language", MB_OK | MB_ICONWARNING);
        return;
    }
}
