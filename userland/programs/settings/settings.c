/* The standalone Settings process owns its pages and Win32 window. */
#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>
#include <winspool.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <commctrl.h>

#include "../native_window_paint.h"
#define SETTINGS_RECT NATIVE_RECT
#include "settings_view.h"

static HFONT bold, heading;
static int content_scroll, navigation_scroll;
static struct {
    int *position;
    unsigned part;
    int grab, x, y;
} scroll_drag;
static bool finding;
static char query[32];
typedef enum {
    PAGE_SYSTEM, PAGE_BLUETOOTH, PAGE_DISPLAY, PAGE_SOUND, PAGE_PERSONALIZATION, PAGE_APPS,
    PAGE_STORAGE, PAGE_NETWORK, PAGE_WIFI, PAGE_FIREWALL, PAGE_ACCOUNTS, PAGE_TIME_LANGUAGE,
    PAGE_PRINTERS, PAGE_ABOUT, SETTINGS_PAGE_COUNT,
} SettingsPage;
static SettingsPage current_page = SETTINGS_PAGE_COUNT;
static void change_page(HWND w, SettingsPage page);
static NovaWmSettingsStorageInfo storage_status(int width);

static GdiRect GdiClipRect(void) { return active_clip; }

static bool GdiInClip(GdiRect rect)
{
    return rect.x < active_clip.x + active_clip.w && rect.x + rect.w > active_clip.x &&
           rect.y < active_clip.y + active_clip.h && rect.y + rect.h > active_clip.y;
}

static void style_text(HFONT style, int x, int y, const char *text, GdiColor color)
{
    HGDIOBJ old = SelectObject(dc, style);
    GdiTextT(x, y, text, color);
    SelectObject(dc, old);
}

static void GdiTextBold(int x, int y, const char *text, GdiColor color)
{
    style_text(bold, x, y, text, color);
}

static void GdiTextLarge(int x, int y, const char *text, GdiColor color)
{
    style_text(heading, x, y, text, color);
}

#define NOVA_GLYPH_WIN32
#include "settings_glyph_view.h"
#include "settings_glyph_points.h"

static void AppDrawGlyph(Glyph g, int x, int y, int s, GdiColor c)
{
    switch (g) {
#include "settings_glyphs.inc"
#include "settings_printer_glyph.inc"
#include "settings_bluetooth_glyph.inc"
    case GL_SPEAKER: {
        static const P body[] = {{12,38}, {28,38}, {48,20}, {48,80}, {28,62}, {12,62}};
        static const P inner[] = {{60,38}, {66,50}, {60,62}};
        static const P outer[] = {{70,26}, {80,50}, {70,74}};
        poly(body, 6, true, x, y, s, c);
        poly(inner, 3, false, x, y, s, c);
        poly(outer, 3, false, x, y, s, c);
        break;
    }
    default: break;
    }
}

static void GdiFillPolygon(const POINT *points, int count, GdiColor color)
{
    POINT triangle[3];
    if (count != ARRAYSIZE(triangle)) return;
    for (unsigned i = 0; i < ARRAYSIZE(triangle); ++i)
        triangle[i] = (POINT){px(points[i].x), px(points[i].y)};
    HBRUSH brush = CreateSolidBrush(color);
    if (!brush) return;
    HGDIOBJ old_brush = SelectObject(dc, brush), old_pen = SelectObject(dc, GetStockObject(NULL_PEN));
    Polygon(dc, triangle, count);
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);
    DeleteObject(brush);
}

#define NOVA_UI_SCROLL_WIN32
#define RECT SETTINGS_RECT
#define GdiPoint POINT
#define GDI_PT(x, y) ((POINT){(x), (y)})
#include "ui_scroll_view.h"
#include "ui_scroll_view.inc"
#undef GDI_PT
#undef GdiPoint
#undef RECT
#undef NOVA_UI_SCROLL_WIN32

#include "settings_navigation.inc"
#include "settings_storage.inc"
#include "settings_personalization.h"
#include "../native_rounded_paint.h"

static void settings_quick_link_fill(GdiRect r, unsigned opacity, GdiColor background)
{
    if (r.w <= 0 || r.h <= 0) return;
    if (!gdiplus) {
        const GdiplusStartupInput input = {.version = 1};
        if (GdiplusStartup(&gdiplus, &input, NULL)) gdiplus = 0;
    }

    GpGraphics *graphics = NULL;
    BOOL painted = FALSE;
    if (gdiplus && !GdipCreateFromHDC(dc, &graphics)) {
        painted = NovaFillRounded(graphics, bounds(r), px(NOVA_QUICK_LINK_DIAMETER),
                                  (opacity << 24) | 0x00ffffff);
        GdipDeleteGraphics(graphics);
    }
    if (!painted) {
        unsigned b = 255 - opacity;
        GdiColor fill = RGB(opacity + (GetRValue(background) * b + 127) / 255,
                            opacity + (GetGValue(background) * b + 127) / 255,
                            opacity + (GetBValue(background) * b + 127) / 255);
        GdiRoundRect(r, NOVA_QUICK_LINK_DIAMETER / 2, fill, GDI_TRANSPARENT);
    }
}

static bool inside(GdiRect r, int x, int y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static void settings_draw_column(GdiRect r, const char *text, GdiColor color, UINT align)
{
    WCHAR wide[128];
    if (!MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, 128)) return;
    RECT physical = bounds(r);
    SetTextColor(dc, color);
    DrawTextW(dc, wide, -1, &physical, align | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}

#include "settings_display.h"
#include "settings_network.h"
#include "settings_bluetooth.h"
#include "settings_wifi.h"
#include "settings_system.h"
#include "settings_sound.h"
#include "settings_time.h"
#include "settings_printers.h"
#include "settings_icons.h"
#include "settings_firewall.h"
#include "settings_apps.h"
#include "settings_accounts.h"

/* Settings is hosted as an ordinary Win32 window. Navigation, page headings,
 * values and actions are child controls; the parent does not paint a private
 * canvas or implement hit testing for those controls. */
enum { SETTINGS_NAV_ID = 0x5100, SETTINGS_REFRESH_ID = 0x5101, SETTINGS_ACTION_ID = 0x5102,
       SETTINGS_DETAILS_ID = 0x5103, SETTINGS_ITEMS_ID = 0x5104,
       SETTINGS_CANVAS_ID = 0x5105,
       SETTINGS_NET_MANUAL_ID = 0x5110, SETTINGS_NET_EDIT_BASE = 0x5120,
       SETTINGS_WIFI_USER_ID = 0x5130, SETTINGS_WIFI_KEY_ID = 0x5131,
       SETTINGS_WIFI_CONNECT_ID = 0x5132,
       SETTINGS_NAV_TITLE_ID = 0x5140, SETTINGS_NAV_SEARCH_ID = 0x5141,
       SETTINGS_NAV_SEARCH_ICON_ID = 0x5142 };
static HWND settings_navigation, settings_heading, settings_summary, settings_refresh, settings_action;
static HWND settings_detail, settings_items;
static HWND settings_canvas;
static HWND settings_nav_title, settings_nav_search, settings_nav_search_icon;
static HWND settings_wifi_user, settings_wifi_key, settings_wifi_connect;
static unsigned settings_wifi_fields_revision;
static HWND settings_net_manual, settings_net_edits[SETTINGS_NET_FIELDS];
static HWND settings_net_labels[SETTINGS_NET_FIELDS];
static HINSTANCE settings_instance;
static HBRUSH settings_nav_brush, settings_nav_divider_brush, settings_window_brush;
static HBRUSH settings_card_brush;
static HFONT settings_nav_font;
static bool settings_drawitem_seen;
static void settings_standard_populate_items(void);
static void settings_navigation_rebuild(void);
static void settings_sync_wifi_controls(bool focus);
static void settings_submit_wifi(HWND window);
static LRESULT CALLBACK settings_canvas_subclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                                 UINT_PTR id, DWORD_PTR data);
static LRESULT CALLBACK settings_wifi_edit_subclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                                   UINT_PTR id, DWORD_PTR data);

enum {
    SETTINGS_NAV_PANEL = RGB(0x20, 0x20, 0x20),
    SETTINGS_NAV_TEXT = RGB(0xC5, 0xC5, 0xC5),
    SETTINGS_NAV_TEXT_ACTIVE = RGB(0xFF, 0xFF, 0xFF),
};

static LRESULT CALLBACK settings_navigation_subclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                                     UINT_PTR id, DWORD_PTR data)
{
    (void)id;
    (void)data;
    switch (msg) {
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(hwnd, &r);
        FillRect((HDC)wp, &r, settings_nav_brush);
        return 1;
    }
    case WM_PAINT:
        /* Let the native listbox run its normal paint cycle and issue WM_DRAWITEM. */
        return DefSubclassProc(hwnd, msg, wp, lp);
    case WM_NCPAINT:
        /* Keep the native non-client border while the parent owns item drawing. */
        return DefSubclassProc(hwnd, msg, wp, lp);
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static const WCHAR *settings_page_names[SETTINGS_PAGE_COUNT] = {
    L"System", L"Bluetooth & devices", L"Display", L"Sound", L"Personalization", L"Apps",
    L"Storage", L"Network", L"Wi-Fi", L"Firewall", L"Accounts", L"Time & language",
    L"Printers", L"About"
};

static const WCHAR *settings_page_summaries[SETTINGS_PAGE_COUNT] = {
    L"Review system information and recovery options.",
    L"Review paired devices and Bluetooth status.",
    L"Review connected displays and available modes.",
    L"Review audio input and output devices.",
    L"Manage desktop appearance and icon packs.",
    L"Review installed applications.",
    L"Review memory and disk usage.",
    L"Review Ethernet and adapter configuration.",
    L"Scan and manage available wireless networks.",
    L"Review firewall profiles and rules.",
    L"Review local accounts and account options.",
    L"Review date, time zone and keyboard layout.",
    L"Review installed printers and add a printer.",
    L"Version and platform information."
};

static HWND settings_control(HWND parent, LPCWSTR cls, LPCWSTR text, DWORD style,
                             int x, int y, int width, int height, int id)
{
    return CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                          px(x), px(y), px(width), px(height),
                          parent, (HMENU)(INT_PTR)id, settings_instance, NULL);
}

static void settings_place(HWND control, int x, int y, int width, int height)
{
    if (control) SetWindowPos(control, NULL, px(x), px(y), px(width), px(height),
                               SWP_NOZORDER | SWP_NOACTIVATE);
}

static void settings_destroy_page_controls(HWND window)
{
    if (settings_heading) DestroyWindow(settings_heading);
    if (settings_summary) DestroyWindow(settings_summary);
    if (settings_refresh) DestroyWindow(settings_refresh);
    if (settings_action) DestroyWindow(settings_action);
    if (settings_detail) DestroyWindow(settings_detail);
    if (settings_items) DestroyWindow(settings_items);
    if (settings_canvas) DestroyWindow(settings_canvas);
    if (settings_net_manual) DestroyWindow(settings_net_manual);
    for (int i = 0; i < SETTINGS_NET_FIELDS; ++i)
        if (settings_net_labels[i]) DestroyWindow(settings_net_labels[i]);
    settings_heading = settings_summary = settings_refresh = settings_action = settings_detail = settings_items = NULL;
    settings_canvas = NULL;
    settings_net_manual = NULL;
    settings_wifi_user = settings_wifi_key = settings_wifi_connect = NULL;
    memset(settings_net_edits, 0, sizeof(settings_net_edits));
    memset(settings_net_labels, 0, sizeof(settings_net_labels));
    (void)window;
}

static void settings_standard_refresh(HWND window)
{
    if (current_page >= SETTINGS_PAGE_COUNT) return;
    settings_destroy_page_controls(window);
    RECT client_rect;
    GetClientRect(window, &client_rect);
    int right = 228, width = logical(client_rect.right) - right - 28;
    if (width < 240) width = 240;
    settings_heading = settings_control(window, L"STATIC", settings_page_names[current_page],
                                        SS_LEFT, right, 24, width, 34, 0);
    settings_summary = settings_control(window, L"STATIC", settings_page_summaries[current_page],
                                        SS_LEFT, right, 68, width, 48, 0);
    settings_refresh = settings_control(window, L"BUTTON", L"Refresh", WS_TABSTOP | BS_OWNERDRAW,
                                        right, 126, 96, 30, SETTINGS_REFRESH_ID);
    LPCWSTR action = L"Open page";
    switch (current_page) {
    case PAGE_SYSTEM: action = L"Advanced startup"; break;
    case PAGE_WIFI: action = L"Connect selected"; break;
    case PAGE_NETWORK: action = L"Apply IPv4 settings"; break;
    case PAGE_BLUETOOTH: action = L"Pair or remove selected"; break;
    case PAGE_SOUND: action = L"Set selected as default"; break;
    case PAGE_PRINTERS: action = L"Add printer"; break;
    case PAGE_APPS: action = L"Uninstall selected app"; break;
    case PAGE_FIREWALL: action = L"Refresh firewall status"; break;
    case PAGE_PERSONALIZATION: action = L"Apply next theme"; break;
    default: action = L"Refresh details"; break;
    }
    settings_action = settings_control(window, L"BUTTON", action, WS_TABSTOP | BS_OWNERDRAW,
                                       right + 108, 126, 190, 30, SETTINGS_ACTION_ID);
    settings_detail = settings_control(window, L"STATIC", L"Select Refresh to load current system information.",
                                       SS_OWNERDRAW, right, 174, width, 120, SETTINGS_DETAILS_ID);
    settings_canvas = settings_control(window, L"STATIC", L"", SS_OWNERDRAW | SS_NOTIFY | WS_TABSTOP,
                                       right, 174, width, 360, SETTINGS_CANVAS_ID);
    if (settings_canvas)
        SetWindowSubclass(settings_canvas, settings_canvas_subclass, SETTINGS_CANVAS_ID, 0);
    settings_items = settings_control(window, L"LISTBOX", NULL,
        WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_HASSTRINGS | LBS_OWNERDRAWFIXED,
        right, 274, width, 260, SETTINGS_ITEMS_ID);
    ShowWindow(settings_detail, SW_HIDE);
    ShowWindow(settings_items, SW_HIDE);
    if (current_page == PAGE_NETWORK) {
        settings_net_manual = settings_control(window, L"BUTTON", L"Use manual IPv4 configuration",
            WS_TABSTOP | BS_AUTOCHECKBOX, right, 218, width, 24, SETTINGS_NET_MANUAL_ID);
        SendMessageW(settings_net_manual, BM_SETCHECK, ethernet.manual ? BST_CHECKED : BST_UNCHECKED, 0);
        for (int i = 0; i < SETTINGS_NET_FIELDS; ++i) {
            WCHAR label[64];
            MultiByteToWideChar(CP_UTF8, 0, SettingsNetworkFieldLabel(i), -1, label, ARRAYSIZE(label));
            settings_net_labels[i] = settings_control(window, L"STATIC", label, SS_LEFT,
                right, 250 + i * 36, 112, 26, SETTINGS_NET_EDIT_BASE + 100 + i);
            settings_net_edits[i] = settings_control(window, L"EDIT", L"",
                WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, right + 120, 248 + i * 36,
                width - 120, 26, SETTINGS_NET_EDIT_BASE + i);
            WCHAR value[24];
            MultiByteToWideChar(CP_UTF8, 0, ethernet.fields[i], -1, value, ARRAYSIZE(value));
            SetWindowTextW(settings_net_edits[i], value);
            EnableWindow(settings_net_edits[i], ethernet.manual && !ethernet.applying);
        }
        settings_place(settings_items, right, 444, width, 90);
    }
    if (current_page == PAGE_WIFI && settings_canvas) {
        HINSTANCE instance = settings_instance;
        settings_wifi_user = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
            0, 0, 1, 1, settings_canvas, (HMENU)(INT_PTR)SETTINGS_WIFI_USER_ID, instance, NULL);
        settings_wifi_key = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL | ES_PASSWORD,
            0, 0, 1, 1, settings_canvas, (HMENU)(INT_PTR)SETTINGS_WIFI_KEY_ID, instance, NULL);
        settings_wifi_connect = CreateWindowExW(0, L"BUTTON", L"Connect",
            WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 1, 1, settings_canvas, (HMENU)(INT_PTR)SETTINGS_WIFI_CONNECT_ID, instance, NULL);
        if (settings_wifi_connect)
            SetWindowSubclass(settings_wifi_connect, settings_wifi_edit_subclass, SETTINGS_WIFI_CONNECT_ID, 0);
        if (settings_wifi_user) {
            SetWindowSubclass(settings_wifi_user, settings_wifi_edit_subclass, SETTINGS_WIFI_USER_ID, 0);
            SendMessageW(settings_wifi_user, EM_SETLIMITTEXT, sizeof(wifi.user) - 1, 0);
            SendMessageW(settings_wifi_user, EM_SETCUEBANNER, TRUE, (LPARAM)L"User name");
        }
        if (settings_wifi_key) {
            SetWindowSubclass(settings_wifi_key, settings_wifi_edit_subclass, SETTINGS_WIFI_KEY_ID, 0);
            SendMessageW(settings_wifi_key, EM_SETLIMITTEXT, sizeof(wifi.key) - 1, 0);
        }
        settings_wifi_fields_revision = wifi.fields_revision;
    }
    settings_standard_populate_items();
    SetWindowTextW(window, settings_page_names[current_page]);
}

static void settings_standard_update_details(HWND window)
{
    if (!settings_detail || current_page >= SETTINGS_PAGE_COUNT) return;
    char text[512] = {0};
    WCHAR wide[512] = {0};
    switch (current_page) {
    case PAGE_SYSTEM: {
        char memory[64], uptime[40];
        read_system_memory(memory); read_system_uptime(uptime);
        snprintf(text, sizeof(text), "Device: %s\r\nProcessor: %s\r\nMemory: %s\r\nUptime: %s",
                 system_info.device, system_info.processor, memory, uptime);
        break;
    }
    case PAGE_DISPLAY:
        snprintf(text, sizeof(text), "%d display(s) detected. Selected display: %s. Available modes: %d.",
                 display_page.count, display_page.monitor[0] ? display_page.monitor : "Unavailable",
                 display_page.mode_count);
        break;
    case PAGE_SOUND:
        snprintf(text, sizeof(text), "%u output device(s), %u input device(s).",
                 sound_flows[SOUND_RENDER].count, sound_flows[SOUND_CAPTURE].count);
        break;
    case PAGE_STORAGE: {
        NovaWmSettingsStorageInfo info = storage_status(256);
        snprintf(text, sizeof(text), "Memory: %s\r\nDisk: %s", info.memory.text, info.disk_text);
        break;
    }
    case PAGE_NETWORK:
        snprintf(text, sizeof(text), "%s", ethernet.error[0] ? ethernet.error : "Ethernet status refreshed.");
        break;
    case PAGE_WIFI:
        snprintf(text, sizeof(text), "%s", wifi.view.note[0] ? wifi.view.note : wifi.view.state);
        if (MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, ARRAYSIZE(wide)))
            SetWindowTextW(settings_summary, wide);
        settings_sync_wifi_controls(false);
        break;
    case PAGE_FIREWALL:
        snprintf(text, sizeof(text), "%u firewall rule(s).", firewall.count);
        break;
    case PAGE_BLUETOOTH:
        snprintf(text, sizeof(text), "%u Bluetooth device(s) found.", bluetooth.count);
        break;
    case PAGE_APPS:
        snprintf(text, sizeof(text), "%u installed application(s).", installed_apps.count);
        break;
    case PAGE_PRINTERS:
        snprintf(text, sizeof(text), "%u printer(s) installed.", printers.count);
        break;
    case PAGE_ABOUT:
        snprintf(text, sizeof(text), "NovaOS %s\r\n%s", system_info.release, system_info.abi);
        break;
    case PAGE_ACCOUNTS:
        snprintf(text, sizeof(text), "%u local account(s).", accounts.view.count);
        break;
    case PAGE_TIME_LANGUAGE:
        {
            DYNAMIC_TIME_ZONE_INFORMATION zone;
            if (GetDynamicTimeZoneInformation(&zone) != TIME_ZONE_ID_INVALID)
                WideCharToMultiByte(CP_UTF8, 0, zone.TimeZoneKeyName, -1, text, sizeof(text), NULL, NULL);
            else strcpy(text, "Time zone information unavailable.");
        }
        break;
    case PAGE_PERSONALIZATION:
        snprintf(text, sizeof(text), "Selected desktop theme: %u", selected_theme + 1);
        break;
    default:
        strcpy(text, "Settings information refreshed.");
        break;
    }
    if (!MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, ARRAYSIZE(wide)))
        lstrcpyW(wide, L"Settings information unavailable.");
    SetWindowTextW(settings_detail, wide);
    settings_standard_populate_items();
    InvalidateRect(settings_detail, NULL, TRUE);
    if (settings_canvas) InvalidateRect(settings_canvas, NULL, FALSE);
}

static void settings_paint_page_canvas(DRAWITEMSTRUCT *draw)
{
    HDC previous_dc = dc;
    RECT previous_update = update;
    GdiRect previous_clip = active_clip;
    dc = draw->hDC;
    update = draw->rcItem;
    int previous_bk_mode = SetBkMode(dc, TRANSPARENT);
    HGDIOBJ previous_font = SelectObject(dc, font);
    int width = logical(draw->rcItem.right - draw->rcItem.left);
    int height = logical(draw->rcItem.bottom - draw->rcItem.top);
    GdiRect view = NATIVE_RECT(0, 0, width, height);
    GdiFillRect(view, UI_BG);
    GdiSetClip(view);
    int y = -content_scroll;
    switch (current_page) {
    case PAGE_SYSTEM: paint_system(0, y, width); break;
    case PAGE_BLUETOOTH: bluetooth_paint(0, y, width); break;
    case PAGE_DISPLAY: paint_display(0, y, width); break;
    case PAGE_SOUND: paint_sound(0, y, width); break;
    case PAGE_PERSONALIZATION:
        if (personalization_icons) paint_personalization_icons(0, y, width);
        else paint_personalization(SettingsBackgroundLayoutOf(0, y, width, picture_count, 1));
        break;
    case PAGE_APPS: paint_installed_apps(0, y, width); break;
    case PAGE_STORAGE: {
        NovaWmSettingsStorageInfo info = storage_status(width);
        SettingsPaintStorage(&info, 0, y, width);
        break;
    }
    case PAGE_NETWORK: paint_network(0, y, width); break;
    case PAGE_WIFI: SettingsPaintWifi(&wifi.view, 0, y, width); break;
    case PAGE_FIREWALL: SettingsPaintFirewall(&firewall, 0, y, width); break;
    case PAGE_ACCOUNTS: account_paint(0, y, width); break;
    case PAGE_TIME_LANGUAGE: paint_time_language(0, y, width); break;
    case PAGE_PRINTERS: SettingsPaintPrinters(&printers, 0, y, width); break;
    case PAGE_ABOUT: paint_about(0, y, width); break;
    default: break;
    }
    SelectClipRgn(dc, NULL);
    SelectObject(dc, previous_font);
    SetBkMode(dc, previous_bk_mode);
    active_clip = previous_clip;
    update = previous_update;
    dc = previous_dc;
}

static void settings_standard_reload(HWND window)
{
    switch (current_page) {
    case PAGE_SYSTEM: case PAGE_ABOUT: read_system_strings(); break;
    case PAGE_DISPLAY: refresh_display(); break;
    case PAGE_SOUND: refresh_sound(); break;
    case PAGE_NETWORK: refresh_network(); break;
    case PAGE_WIFI: wifi_scan(); break;
    case PAGE_FIREWALL: refresh_firewall(); break;
    case PAGE_BLUETOOTH: bluetooth_start(BT_SCAN, NULL); break;
    case PAGE_ACCOUNTS: account_read(); break;
    case PAGE_APPS: refresh_installed_apps(); break;
    case PAGE_PRINTERS: refresh_printers(); break;
    case PAGE_PERSONALIZATION: load_personalization(); break;
    default: break;
    }
    settings_standard_update_details(window);
}

static void settings_standard_layout(HWND window, int width, int height)
{
    width = logical(width);
    height = logical(height);
    int body_width = width - 256;
    if (body_width < 240) body_width = 240;
    int body_height = height - 48;
    if (body_height < 120) body_height = 120;
    int sidebar_height = height > 104 ? height - 104 : 1;
    settings_place(settings_nav_title, 20, 16, 180, 30);
    settings_place(settings_nav_search, 12, 58, 176, 32);
    settings_place(settings_nav_search_icon, 164, 58, 24, 32);
    settings_place(settings_navigation, 0, 104, 200, sidebar_height);
    settings_place(settings_heading, 228, 24, body_width, 34);
    settings_place(settings_summary, 228, 68, body_width, 48);
    settings_place(settings_refresh, 228, 126, 96, 30);
    settings_place(settings_action, 336, 126, 190, 30);
    int detail_height = current_page == PAGE_NETWORK || current_page == PAGE_WIFI ? 40 : 88;
    settings_place(settings_detail, 228, 174, body_width, detail_height);
    settings_place(settings_canvas, 228, 174, body_width, max(80, height - 198));
    settings_place(settings_items, 228, 274, body_width, 1);
    if (current_page == PAGE_NETWORK) {
        settings_place(settings_items, 228, height - 122, body_width, 88);
        settings_place(settings_net_manual, 228, 218, body_width, 26);
        for (int i = 0; i < SETTINGS_NET_FIELDS; ++i) {
            settings_place(settings_net_labels[i], 228, 250 + i * 36, 112, 26);
            settings_place(settings_net_edits[i], 352, 248 + i * 36, body_width - 128, 26);
        }
    }
    if (current_page == PAGE_WIFI) settings_sync_wifi_controls(false);
}

static void settings_show_wifi_control(HWND control, GdiRect rect, bool visible)
{
    if (!control) return;
    if (visible) {
        RECT previous, next = bounds(rect);
        GetWindowRect(control, &previous);
        MapWindowPoints(NULL, settings_canvas, (POINT *)&previous, 2);
        if (IsWindowVisible(control) && EqualRect(&previous, &next)) return;
        SetWindowPos(control, NULL, next.left, next.top, next.right - next.left, next.bottom - next.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else if (IsWindowVisible(control)) {
        if (GetFocus() == control) SetFocus(settings_canvas);
        ShowWindow(control, SW_HIDE);
    }
}

static void settings_sync_wifi_controls(bool focus)
{
    if (!settings_canvas) return;
    WLAN_AVAILABLE_NETWORK *network = wifi_selection();
    bool show = network && !wifi_row_connected(network);
    bool secure = show && network->bSecurityEnabled;
    bool enterprise = secure && wifi_is_enterprise(network);
    if (settings_wifi_fields_revision != wifi.fields_revision) {
        if (settings_wifi_user) SetWindowTextW(settings_wifi_user, L"");
        if (settings_wifi_key) SetWindowTextW(settings_wifi_key, L"");
        if (settings_wifi_key && secure)
            SendMessageW(settings_wifi_key, EM_SETCUEBANNER, TRUE,
                         (LPARAM)(enterprise ? L"Password" : L"Network security key"));
        settings_wifi_fields_revision = wifi.fields_revision;
    }
    RECT rect;
    GetClientRect(settings_canvas, &rect);
    int width = logical(rect.right), height = logical(rect.bottom);
    int selected = wifi.view.selected;
    int row = SettingsWifiRowY(0, selected, selected, enterprise);
    if (show && focus) {
        GdiRect button = SettingsWifiConnect(0, row, width, enterprise);
        if (row < content_scroll) content_scroll = row;
        if (button.y + button.h + 4 > content_scroll + height)
            content_scroll = button.y + button.h + 4 - height;
    }
    row -= content_scroll;
    settings_show_wifi_control(settings_wifi_user, SettingsWifiUser(0, row, width), enterprise);
    settings_show_wifi_control(settings_wifi_key, SettingsWifiKey(0, row, width, enterprise), secure);
    settings_show_wifi_control(settings_wifi_connect, SettingsWifiConnect(0, row, width, enterprise), show);
    bool idle = wifi.job == WIFI_IDLE;
    if (settings_wifi_connect && !!IsWindowEnabled(settings_wifi_connect) != idle)
        EnableWindow(settings_wifi_connect, idle);
    if (focus && show) {
        HWND target = enterprise ? settings_wifi_user : secure ? settings_wifi_key : settings_wifi_connect;
        if (target && IsWindowEnabled(target)) SetFocus(target);
    }
}

static bool settings_read_wifi_field(HWND edit, char *out, unsigned capacity)
{
    WCHAR value[65] = {0};
    wifi_wipe(out, capacity);
    if (edit && IsWindowVisible(edit)) GetWindowTextW(edit, value, ARRAYSIZE(value));
    bool ok = WideCharToMultiByte(CP_UTF8, 0, value, -1, out, capacity, NULL, NULL) > 0;
    wifi_wipe(value, sizeof(value));
    return ok;
}

static void settings_submit_wifi(HWND window)
{
    if (wifi.job == WIFI_SCAN) {
        strcpy(wifi.view.note, "Wait for the scan to finish, then try again.");
    } else if (wifi.job == WIFI_IDLE && wifi_selection()) {
        if (!settings_read_wifi_field(settings_wifi_user, wifi.user, sizeof(wifi.user)) ||
            !settings_read_wifi_field(settings_wifi_key, wifi.key, sizeof(wifi.key))) {
            strcpy(wifi.view.note, "The user name or password is too long.");
        } else {
            wifi_connect();
            if (wifi.job == WIFI_CONNECT && settings_wifi_key)
                SetWindowTextW(settings_wifi_key, L"");
        }
        wifi_wipe(wifi.key, sizeof(wifi.key));
        wifi_wipe(wifi.user, sizeof(wifi.user));
    }
    wifi_build_view();
    settings_standard_update_details(window);
}

static void settings_standard_add_item(const char *text)
{
    if (!settings_items || !text || !*text) return;
    WCHAR wide[320];
    if (!MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, ARRAYSIZE(wide))) return;
    SendMessageW(settings_items, LB_ADDSTRING, 0, (LPARAM)wide);
}

static void settings_standard_populate_items(void)
{
    if (!settings_items) return;
    SendMessageW(settings_items, LB_RESETCONTENT, 0, 0);
    if (current_page == PAGE_SYSTEM) {
        char memory[64], uptime[40], row[256];
        read_system_memory(memory);
        read_system_uptime(uptime);
        snprintf(row, sizeof(row), "Device  -  %s", system_info.device);
        settings_standard_add_item(row);
        snprintf(row, sizeof(row), "Processor  -  %s", system_info.processor);
        settings_standard_add_item(row);
        snprintf(row, sizeof(row), "Memory  -  %s", memory);
        settings_standard_add_item(row);
        snprintf(row, sizeof(row), "Uptime  -  %s", uptime);
        settings_standard_add_item(row);
        settings_standard_add_item("Recovery  -  Advanced startup and reset options");
    } else if (current_page == PAGE_STORAGE) {
        NovaWmSettingsStorageInfo info = storage_status(256);
        char row[192];
        snprintf(row, sizeof(row), "Memory  -  %s", info.memory.text);
        settings_standard_add_item(row);
        snprintf(row, sizeof(row), "Disk  -  %s", info.disk_text);
        settings_standard_add_item(row);
    } else if (current_page == PAGE_ABOUT) {
        char row[192];
        snprintf(row, sizeof(row), "NovaOS  -  %s", system_info.release[0] ? system_info.release : "0.2.1");
        settings_standard_add_item(row);
        snprintf(row, sizeof(row), "Platform ABI  -  %s", system_info.abi);
        settings_standard_add_item(row);
        settings_standard_add_item("Interface  -  Win32 controls on user-mode surfaces");
    } else if (current_page == PAGE_PERSONALIZATION) {
        for (unsigned i = 0; i < NOVA_WM_WALLPAPER_THEME_COUNT; ++i) {
            char row[128];
            snprintf(row, sizeof(row), "%s%s", nova_wallpaper_themes[i].name,
                     i == selected_theme ? "  -  Selected" : "");
            settings_standard_add_item(row);
        }
        for (unsigned i = 0; i < picture_count && i < NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES; ++i) {
            char row[192];
            snprintf(row, sizeof(row), "Background  -  %s", pictures[i].label);
            settings_standard_add_item(row);
        }
    } else if (current_page == PAGE_WIFI) {
        for (unsigned i = 0; i < wifi.view.count; ++i) {
            char row[192];
            snprintf(row, sizeof(row), "%s  -  %s", wifi.view.rows[i].name, wifi.view.rows[i].detail);
            settings_standard_add_item(row);
        }
    } else if (current_page == PAGE_BLUETOOTH) {
        for (unsigned i = 0; i < bluetooth.count; ++i) {
            char row[192];
            snprintf(row, sizeof(row), "%s  -  %s", bluetooth.rows[i].name, bluetooth_kind(bluetooth.rows[i].class_of_device));
            settings_standard_add_item(row);
        }
    } else if (current_page == PAGE_APPS) {
        for (unsigned i = 0; i < installed_apps.count; ++i)
            settings_standard_add_item(installed_apps.rows[i].name);
    } else if (current_page == PAGE_PRINTERS) {
        for (unsigned i = 0; i < printers.count && i < NOVA_WM_SETTINGS_PRINTER_ROWS; ++i) {
            char row[256];
            snprintf(row, sizeof(row), "%s  -  %s", printers.rows[i].name, printers.rows[i].status);
            settings_standard_add_item(row);
        }
    } else if (current_page == PAGE_ACCOUNTS) {
        if (accounts.view.current.name[0]) settings_standard_add_item(accounts.view.current.name);
        for (unsigned i = 0; i < accounts.view.count && i < NOVA_WM_SETTINGS_ACCOUNT_ROWS; ++i)
            settings_standard_add_item(accounts.view.others[i].name);
    } else if (current_page == PAGE_SOUND) {
        for (unsigned flow = 0; flow < SOUND_FLOW_COUNT; ++flow)
            for (unsigned i = 0; i < sound_flows[flow].count; ++i) {
                char row[320];
                snprintf(row, sizeof(row), "%s: %s (%u%%)%s", flow == SOUND_RENDER ? "Output" : "Input",
                         sound_flows[flow].devices[i].name, sound_flows[flow].devices[i].volume,
                         sound_flows[flow].devices[i].primary ? "  -  Default" : "");
                settings_standard_add_item(row);
            }
    } else if (current_page == PAGE_DISPLAY) {
        for (int i = 0; i < display_page.mode_count; ++i) {
            char row[96];
            snprintf(row, sizeof(row), "%lu x %lu%s", display_page.modes[i].dmPelsWidth,
                     display_page.modes[i].dmPelsHeight,
                     display_page.modes[i].dmPelsWidth == display_page.current.dmPelsWidth &&
                     display_page.modes[i].dmPelsHeight == display_page.current.dmPelsHeight ? "  -  Current" : "");
            settings_standard_add_item(row);
        }
    } else if (current_page == PAGE_FIREWALL) {
        for (unsigned i = 0; i < firewall.count && i < NOVA_WM_SETTINGS_FIREWALL_RULES; ++i)
            settings_standard_add_item(firewall.rules[i].name);
    } else if (current_page == PAGE_TIME_LANGUAGE) {
        WCHAR locale[LOCALE_NAME_MAX_LENGTH] = {0};
        if (GetUserDefaultLocaleName(locale, ARRAYSIZE(locale)))
            settings_standard_add_item("Regional format is configured for the current user.");
        settings_standard_add_item("Use the standard Windows time and keyboard controls.");
    } else if (current_page == PAGE_NETWORK) {
        for (unsigned i = 0; i < network.count; ++i) {
            char row[256];
            snprintf(row, sizeof(row), "%s  -  %s", network.rows[i].label, network.rows[i].value);
            settings_standard_add_item(row);
        }
    }
    if (SendMessageW(settings_items, LB_GETCOUNT, 0, 0) == 0) {
        const char *empty = "No items to display.";
        switch (current_page) {
        case PAGE_SOUND: empty = "No audio devices were found."; break;
        case PAGE_BLUETOOTH: empty = "No Bluetooth devices were found. Use Refresh to scan again."; break;
        case PAGE_WIFI: empty = "No wireless networks were found. Use Refresh to scan again."; break;
        case PAGE_FIREWALL: empty = "No firewall rules are configured."; break;
        case PAGE_APPS: empty = "No installed applications were found."; break;
        case PAGE_PRINTERS: empty = "No printers are installed."; break;
        case PAGE_ACCOUNTS: empty = "No additional local accounts were found."; break;
        case PAGE_DISPLAY: empty = "No display modes are available."; break;
        case PAGE_NETWORK: empty = ethernet.error[0] ? ethernet.error : "No network details are available."; break;
        default: break;
        }
        settings_standard_add_item(empty);
    }
    if (current_page == PAGE_WIFI && wifi.view.selected >= 0)
        SendMessageW(settings_items, LB_SETCURSEL, (WPARAM)wifi.view.selected, 0);
}

static void settings_standard_action(HWND window)
{
    switch (current_page) {
    case PAGE_SYSTEM: {
        if (MessageBoxW(window, L"Restart now and open Advanced startup? Save your work first.",
                        L"Advanced startup", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES)
            advanced_startup_failed = InitiateShutdownW(NULL, NULL, 0,
                SHUTDOWN_RESTART | SHUTDOWN_RESTART_BOOTOPTIONS, 0) != ERROR_SUCCESS;
        break;
    }
    case PAGE_WIFI:
        if (wifi.connected) wifi_disconnect(); else settings_submit_wifi(window);
        break;
    case PAGE_DISPLAY: {
        int selected = (int)SendMessageW(settings_items, LB_GETCURSEL, 0, 0);
        if (selected >= 0 && selected < display_page.mode_count)
            apply_display(window, &display_page.modes[selected]);
        break;
    }
    case PAGE_SOUND: {
        int selected = (int)SendMessageW(settings_items, LB_GETCURSEL, 0, 0);
        unsigned render = sound_flows[SOUND_RENDER].count;
        if (selected >= 0) {
            unsigned flow = (unsigned)selected < render ? SOUND_RENDER : SOUND_CAPTURE;
            unsigned index = flow == SOUND_RENDER ? (unsigned)selected : (unsigned)selected - render;
            if (index < sound_flows[flow].count && sound_flows[flow].devices[index].id)
                NovaSetDefaultAudioEndpoint(sound_flows[flow].devices[index].id);
        }
        break;
    }
    case PAGE_NETWORK:
        ethernet.manual = SendMessageW(settings_net_manual, BM_GETCHECK, 0, 0) == BST_CHECKED;
        for (int i = 0; i < SETTINGS_NET_FIELDS; ++i) {
            WCHAR value[24] = {0};
            GetWindowTextW(settings_net_edits[i], value, ARRAYSIZE(value));
            WideCharToMultiByte(CP_UTF8, 0, value, -1, ethernet.fields[i], sizeof(ethernet.fields[i]), NULL, NULL);
        }
        ethernet_save(window);
        refresh_network();
        break;
    case PAGE_BLUETOOTH: {
        int selected = (int)SendMessageW(settings_items, LB_GETCURSEL, 0, 0);
        if (selected >= 0 && (unsigned)selected < bluetooth.count) {
            BluetoothRow *row = &bluetooth.rows[selected];
            bluetooth_start(row->paired ? BT_REMOVE : BT_PAIR, row);
        }
        break;
    }
    case PAGE_PRINTERS: printer_add_clicked(window); break;
    case PAGE_APPS: {
        int selected = installed_app_index(installed_apps.selected);
        if (selected >= 0) confirm_installed_app(&installed_apps.rows[selected]);
        break;
    }
    case PAGE_FIREWALL: refresh_firewall(); break;
    case PAGE_ACCOUNTS:
        if (accounts.manage) account_launch(window, NOVA_WM_ACCOUNTS_ADD, 0);
        break;
    case PAGE_TIME_LANGUAGE:
        choose_time_zone(window, SETTINGS_RECT(228, 126, 180, 30));
        break;
    case PAGE_PERSONALIZATION:
        apply_personalization(window, (selected_theme + 1) % NOVA_WM_WALLPAPER_THEME_COUNT, NULL);
        break;
    default: break;
    }
    settings_standard_update_details(window);
}

static int settings_standard_check(HWND window)
{
    if (!settings_navigation || SendMessageW(settings_navigation, LB_GETCOUNT, 0, 0) != SETTINGS_PAGE_COUNT)
        return 1;
    LONG_PTR nav_style = GetWindowLongPtrW(settings_navigation, GWL_STYLE);
    if (!(nav_style & LBS_OWNERDRAWFIXED) || (nav_style & LBS_OWNERDRAWVARIABLE) ||
        SendMessageW(settings_navigation, LB_GETITEMHEIGHT, 0, 0) != px(SETTINGS_ITEM_H))
        return 1;
    LONG_PTR content_style = GetWindowLongPtrW(settings_items, GWL_STYLE);
    if (!(content_style & LBS_OWNERDRAWFIXED) || !(content_style & LBS_HASSTRINGS) ||
        (content_style & LBS_OWNERDRAWVARIABLE) ||
        SendMessageW(settings_items, LB_GETITEMHEIGHT, 0, 0) != px(56))
        return 1;
    for (SettingsPage page = PAGE_SYSTEM; page < SETTINGS_PAGE_COUNT; ++page) {
        change_page(window, page);
        if (!settings_heading || !settings_summary || !settings_canvas ||
            !settings_refresh || !settings_action) return 1;
    }
    change_page(window, PAGE_SYSTEM);
    return 0;
}


static NovaWmSettingsStorageInfo storage_status(int width)
{
    NovaWmSettingsStorageInfo storage = {0};
    MEMORYSTATUSEX mem = {.dwLength = sizeof(mem)};
    if (GlobalMemoryStatusEx(&mem) && mem.ullAvailPhys <= mem.ullTotalPhys) {
        ULONGLONG used = mem.ullTotalPhys - mem.ullAvailPhys;
        snprintf(storage.memory.text, sizeof(storage.memory.text), "%llu MB used of %llu MB",
                 used / (1024 * 1024), mem.ullTotalPhys / (1024 * 1024));
        storage.memory.fill = SettingsStorageFill(width - 32, used, mem.ullTotalPhys);
    } else strcpy(storage.memory.text, "Memory usage unavailable");

    ULARGE_INTEGER total, free_bytes;
    if (GetDiskFreeSpaceExW(L"C:\\", NULL, &total, &free_bytes) && free_bytes.QuadPart <= total.QuadPart) {
        ULONGLONG used = total.QuadPart - free_bytes.QuadPart;
        snprintf(storage.disk_text, sizeof(storage.disk_text), "%llu MB used of %llu MB",
                 used / (1024 * 1024), total.QuadPart / (1024 * 1024));
        storage.disk_fill = SettingsStorageFill(width - 32, used, total.QuadPart);
    } else strcpy(storage.disk_text, "Disk usage unavailable");
    return storage;
}

static bool matches(const char *text, const char *key, size_t length)
{
    for (; *text; ++text) if (!strnicmp(text, key, length)) return true;
    return false;
}

static const struct { const char *title, *keywords; Glyph glyph; } page_navigation[SETTINGS_PAGE_COUNT] = {
    [PAGE_SYSTEM] = {"System", "about pc processor memory uptime recovery reset advanced startup safe mode", GL_PC},
    [PAGE_BLUETOOTH] = {"Bluetooth & devices", "pair pairing mouse keyboard headset headphones wireless add remove", GL_BLUETOOTH},
    [PAGE_DISPLAY] = {"Display", "screen resolution scale monitor dpi arrange multiple displays adapter", GL_WINDOWS},
    [PAGE_SOUND] = {"Sound", "audio speakers headphones headset microphone output input device usb volume", GL_SPEAKER},
    [PAGE_PERSONALIZATION] = {"Personalization", "wallpaper background theme colors icons icon set picture", GL_PICTURES},
    [PAGE_APPS] = {"Apps", "installed uninstall remove programs packages msix appx store features", GL_CODE},
    [PAGE_STORAGE] = {"Storage", "disk drive space memory ram", GL_FOLDER},
    [PAGE_NETWORK] = {"Network", "ethernet internet ip dns certificates dhcp gateway adapter", GL_NETWORK},
    [PAGE_WIFI] = {"Wi-Fi", "wifi wireless wlan networks ssid connect join", GL_NETWORK},
    [PAGE_FIREWALL] = {"Firewall", "network security protection public private profile allow app port rule", GL_SHIELD},
    [PAGE_ACCOUNTS] = {"Accounts", "users user add other family password sign in picture administrator switch", GL_PERSON},
    [PAGE_TIME_LANGUAGE] = {"Time & language", "region regional format locale date number currency zone keyboard layout", GL_GEAR},
    [PAGE_PRINTERS] = {"Printers", "printing printer scanner ipp default add network", GL_PRINTER},
    [PAGE_ABOUT] = {"About", "version build kernel fonts licence", GL_NOVA},
};

static bool matches_navigation(SettingsPage page, const char *word)
{
    while (*word) {
        while (*word == ' ') ++word;
        size_t length = strcspn(word, " ");
        if (!length) break;
        if (!matches(page_navigation[page].title, word, length) &&
            !matches(page_navigation[page].keywords, word, length)) return false;
        word += length;
    }
    return true;
}

static unsigned navigation_pages(SettingsPage pages[SETTINGS_PAGE_COUNT])
{
    unsigned count = 0;
    for (SettingsPage page = PAGE_SYSTEM; page < SETTINGS_PAGE_COUNT; ++page)
        if (matches_navigation(page, query)) pages[count++] = page;
    return count;
}

static void settings_navigation_rebuild(void)
{
    if (!settings_navigation) return;
    SendMessageW(settings_navigation, LB_RESETCONTENT, 0, 0);
    SettingsPage pages[SETTINGS_PAGE_COUNT];
    unsigned count = navigation_pages(pages);
    int current_index = -1;
    for (unsigned i = 0; i < count; ++i) {
        SettingsPage page = pages[i];
        LRESULT row = SendMessageW(settings_navigation, LB_ADDSTRING, 0,
                                   (LPARAM)settings_page_names[page]);
        if (row < 0) continue;
        SendMessageW(settings_navigation, LB_SETITEMDATA, (WPARAM)row, (LPARAM)page);
        if (page == current_page) current_index = (int)row;
    }
    if (!count) {
        LRESULT row = SendMessageW(settings_navigation, LB_ADDSTRING, 0, (LPARAM)L"No results");
        if (row >= 0) SendMessageW(settings_navigation, LB_SETITEMDATA, (WPARAM)row, (LPARAM)-1);
    }
    SendMessageW(settings_navigation, LB_SETCURSEL, current_index, 0);
    InvalidateRect(settings_navigation, NULL, FALSE);
}

static void change_page(HWND w, SettingsPage page)
{
    if (current_page != page) {
        if (current_page == PAGE_SYSTEM) reset_confirm = false;
        if (current_page == PAGE_PRINTERS) printers.focused = 0;
        if (current_page == PAGE_PERSONALIZATION) {
            release_pictures();
            release_icon_packs();
        }
        if (current_page == PAGE_SOUND) stop_sound();
        if (current_page == PAGE_WIFI) wifi_leave();
        if (current_page == PAGE_ACCOUNTS) account_leave();
        if (current_page == PAGE_APPS) installed_apps.confirm[0] = 0;
        if (current_page == PAGE_NETWORK && !ethernet.applying) {
            ethernet.editing = false;
            ethernet.error[0] = 0;
        }
        if (page == PAGE_PERSONALIZATION) {
            load_personalization();
            if (personalization_icons) load_icon_packs();
        }
        if (page == PAGE_DISPLAY) refresh_display();
        if (page == PAGE_NETWORK) {
            start_network();
            refresh_network();
        }
        if (page == PAGE_FIREWALL) refresh_firewall();
        if (page == PAGE_BLUETOOTH) bluetooth_enter();
        if (page == PAGE_WIFI) wifi_open(w);
        if (page == PAGE_ACCOUNTS) account_read();
        if (page == PAGE_APPS) refresh_installed_apps();
        if (page == PAGE_SYSTEM || page == PAGE_ABOUT) read_system_strings();
        if (page == PAGE_SOUND) {
            start_sound();
            refresh_sound();
        }
    }
    current_page = page;
    settings_navigation_rebuild();
    content_scroll = 0;
    settings_standard_refresh(w);
    RECT client_rect;
    GetClientRect(w, &client_rect);
    settings_standard_layout(w, client_rect.right, client_rect.bottom);
    settings_standard_update_details(w);
    if (page == PAGE_WIFI && settings_canvas) SetFocus(settings_canvas);
    char page_message[80];
    snprintf(page_message, sizeof(page_message), "[SETTINGS] Page: %s\n", page_navigation[page].title);
    OutputDebugStringA(page_message);
}

static int content_maximum(const SettingsFrame *frame)
{
    int bottom = frame->py + SETTINGS_STORAGE_BODY_H;
    if (current_page == PAGE_PERSONALIZATION)
        bottom = personalization_icons ? frame->py + icons_body_height() :
                 SettingsBackgroundLayoutOf(frame->px, frame->py, frame->pw, picture_count, 1).bottom;
    if (current_page == PAGE_DISPLAY) bottom = frame->py + display_height(frame->pw);
    if (current_page == PAGE_NETWORK) bottom = frame->py + network_height();
    if (current_page == PAGE_SYSTEM) bottom = frame->py + SettingsSystemBodyHeight(advanced_startup_failed);
    if (current_page == PAGE_ABOUT) bottom = frame->py + SETTINGS_ABOUT_BODY_H;
    if (current_page == PAGE_SOUND) bottom = frame->py + sound_height();
    if (current_page == PAGE_TIME_LANGUAGE) bottom = frame->py + SettingsTimeBodyHeight(frame->pw);
    if (current_page == PAGE_PRINTERS) bottom = frame->py + SettingsPrinterBodyHeight(&printers);
    if (current_page == PAGE_FIREWALL) bottom = frame->py + (firewall_available ? SettingsFirewallBodyHeight(&firewall) : 44);
    if (current_page == PAGE_BLUETOOTH) bottom = frame->py + bluetooth_height();
    if (current_page == PAGE_WIFI) bottom = frame->py + SettingsWifiBodyHeight(&wifi.view);
    if (current_page == PAGE_ACCOUNTS)
        bottom = frame->py + SettingsAccountsBodyHeight(&accounts.view, frame->pw);
    if (current_page == PAGE_APPS)
        bottom = frame->py + SettingsAppsBodyHeight(installed_apps.count, installed_apps.note[0] != 0);
    return bottom + 24 - frame->view.y;
}

static NovaWmScrollPaint scroll_bar(GdiRect c, const SettingsFrame *f, int *position)
{
    NovaWmScrollPaint bar = {.width = UI_SB_W, .flags = NOVA_WM_SCROLL_VERTICAL};
    if (position == &content_scroll) {
        bar.x = c.w - UI_SB_W;
        bar.y = f->view.y;
        bar.max = content_maximum(f);
    } else {
        SettingsPage pages[SETTINGS_PAGE_COUNT];
        bar.x = f->side - 1 - UI_SB_W;
        bar.y = SettingsNavTop(f);
        bar.max = (int)navigation_pages(pages) * SETTINGS_ITEM_H + 8;
    }
    bar.page = bar.height = c.h > bar.y ? c.h - bar.y : 1;
    int limit = UiScrollMaxPosition(bar.max, bar.page);
    if (*position > limit) *position = limit;
    if (*position < 0) *position = 0;
    bar.pos = *position;
    if (position == scroll_drag.position) bar.held = scroll_drag.part;
    return bar;
}

static GdiRect scroll_rect(NovaWmScrollPaint bar)
{
    return SETTINGS_RECT(bar.x, bar.y, bar.width, bar.height);
}

static unsigned scroll_part(NovaWmScrollPaint bar, int x, int y)
{
    if (bar.max <= bar.page || !inside(scroll_rect(bar), x, y)) return UI_SB_NONE;
    UiScrollGeometry geo = UiScrollGeometryFor(scroll_rect(bar), true, bar.max, bar.page, bar.pos);
    int at = y - bar.y;
    if (at < geo.t0) return UI_SB_UP;
    if (at >= geo.t1) return UI_SB_DOWN;
    if (at < geo.th0) return UI_SB_PAGEUP;
    if (at >= geo.th1) return UI_SB_PAGEDOWN;
    return UI_SB_THUMB;
}

static void scroll_step(int *position, NovaWmScrollPaint bar, unsigned part)
{
    if (part == UI_SB_UP) *position -= 48;
    if (part == UI_SB_DOWN) *position += 48;
    if (part == UI_SB_PAGEUP) *position -= bar.page;
    if (part == UI_SB_PAGEDOWN) *position += bar.page;
}

static bool begin_scroll(HWND w, GdiRect c, const SettingsFrame *f, int x, int y)
{
    int *position = x < f->side ? &navigation_scroll : &content_scroll;
    NovaWmScrollPaint bar = scroll_bar(c, f, position);
    unsigned part = scroll_part(bar, x, y);
    if (!part) return false;
    scroll_drag.position = position;
    scroll_drag.part = part;
    scroll_drag.x = x;
    scroll_drag.y = y;
    SetCapture(w);
    if (part == UI_SB_THUMB) {
        UiScrollGeometry geo = UiScrollGeometryFor(scroll_rect(bar), true, bar.max, bar.page, bar.pos);
        scroll_drag.grab = y - bar.y - geo.th0;
    } else {
        scroll_step(position, bar, part);
        SetTimer(w, 2, 430, NULL);
    }
    InvalidateRect(w, NULL, FALSE);
    return true;
}

static void stop_scroll(HWND w)
{
    if (!scroll_drag.position) return;
    scroll_drag.position = NULL;
    KillTimer(w, 2);
    if (GetCapture() == w) ReleaseCapture();
    InvalidateRect(w, NULL, FALSE);
}

static void move_scroll(HWND w, int x, int y)
{
    scroll_drag.x = x;
    scroll_drag.y = y;
    if (scroll_drag.part != UI_SB_THUMB) return;
    GdiRect c = client(w);
    SettingsFrame f = SettingsFrameOf(c);
    NovaWmScrollPaint bar = scroll_bar(c, &f, scroll_drag.position);
    UiScrollGeometry geo = UiScrollGeometryFor(scroll_rect(bar), true, bar.max, bar.page, bar.pos);
    int track = geo.t1 - geo.t0 - (geo.th1 - geo.th0);
    if (track > 0) {
        *scroll_drag.position = MulDiv(y - bar.y - scroll_drag.grab - geo.t0,
                                      UiScrollMaxPosition(bar.max, bar.page), track);
        InvalidateRect(w, NULL, FALSE);
    }
}

static void personalization_click(HWND w, const SettingsFrame *f, int x, int y)
{
    int top = f->py - content_scroll;
    for (unsigned i = 0; i < 2; ++i) {
        if (!inside(SettingsPersonalizationTabRect(f->px, top, i), x, y)) continue;
        if (personalization_icons != (i != 0)) {
            personalization_icons = i != 0;
            if (personalization_icons) load_icon_packs();
            else release_icon_packs();
            content_scroll = 0;
        }
        return;
    }
    if (personalization_icons) {
        personalization_icons_click(w, f->px, top, f->pw, x, y);
        return;
    }
    SettingsBackgroundLayout a = SettingsBackgroundLayoutOf(f->px, top, f->pw, picture_count, 1);
    if (inside(SettingsVisualStyleBrowseButton(&a), x, y)) {
        choose_visual_style(w);
        return;
    }
    if (inside(SettingsVisualStyleToggleButton(&a), x, y)) {
        toggle_visual_style(w);
        return;
    }
    for (unsigned i = 0; i < NOVA_WM_WALLPAPER_THEME_COUNT; ++i) {
        if (!inside(SettingsBackgroundThemeRect(&a, i), x, y)) continue;
        if (!apply_personalization(w, i, NULL))
            MessageBoxW(w, L"The desktop theme could not be changed.", L"Personalization", MB_OK | MB_ICONWARNING);
        return;
    }
    for (unsigned i = 0; i < picture_count; ++i) {
        if (!inside(SettingsBackgroundPictureRect(&a, i), x, y)) continue;
        if (!apply_personalization(w, NOVA_WM_WALLPAPER_AURORA, pictures[i].path))
            MessageBoxW(w, L"This picture could not be set as the desktop background.",
                        L"Personalization", MB_OK | MB_ICONWARNING);
        return;
    }
    if (inside(SettingsBackgroundAddButton(a.x, a.add_y + 26, a.w), x, y)) add_picture(w);
}

static LRESULT CALLBACK settings_canvas_subclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                                 UINT_PTR id, DWORD_PTR data)
{
    (void)id;
    (void)data;
    if (current_page == PAGE_WIFI) {
        HWND parent = GetParent(hwnd);
        if (msg == WM_DRAWITEM || msg == WM_CTLCOLOREDIT || msg == WM_COMMAND)
            return SendMessageW(parent, msg, wp, lp);
        if (msg == WM_MOUSEWHEEL) {
            RECT area;
            GetClientRect(hwnd, &area);
            int limit = max(0, SettingsWifiBodyHeight(&wifi.view) - logical(area.bottom));
            int delta = (short)HIWORD(wp) * SETTINGS_WIFI_ROW_H / WHEEL_DELTA;
            content_scroll = min(limit, max(0, content_scroll - delta));
            settings_sync_wifi_controls(false);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        if (msg == WM_LBUTTONDOWN) {
            RECT rect;
            GetClientRect(hwnd, &rect);
            int selected_before = wifi.view.selected;
            wifi_click(0, -content_scroll, logical(rect.right),
                       logical((short)LOWORD(lp)), logical((short)HIWORD(lp)));
            settings_sync_wifi_controls(wifi.view.selected != selected_before);
            settings_standard_update_details(parent);
            return 0;
        }
        if (msg == WM_KEYDOWN && wp == VK_RETURN) {
            settings_submit_wifi(parent);
            return 0;
        }
        if (msg == WM_KEYDOWN && wifi_key(wp)) {
            settings_sync_wifi_controls(wp == VK_UP || wp == VK_DOWN);
            settings_standard_update_details(parent);
            return 0;
        }
    }
    if (msg == WM_LBUTTONDOWN && current_page == PAGE_PERSONALIZATION) {
        SetCapture(hwnd);
        RECT rect;
        GetClientRect(hwnd, &rect);
        int width = logical(rect.right), height = logical(rect.bottom);
        SettingsFrame frame = {
            .px = 0, .py = 0, .pw = width,
            .view = NATIVE_RECT(0, 0, width, height), .slim = false,
        };
        personalization_click(GetParent(hwnd), &frame,
                              logical((short)LOWORD(lp)), logical((short)HIWORD(lp)));
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    if (msg == WM_LBUTTONUP && current_page == PAGE_PERSONALIZATION) {
        if (GetCapture() == hwnd) ReleaseCapture();
        return 0;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK settings_wifi_edit_subclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                                   UINT_PTR id, DWORD_PTR data)
{
    (void)data;
    if (current_page == PAGE_WIFI) {
        HWND window = GetParent(GetParent(hwnd));
        if (msg == WM_MOUSEWHEEL) return SendMessageW(settings_canvas, msg, wp, lp);
        if (msg == WM_CHAR && (wp == VK_RETURN || wp == VK_TAB || wp == VK_ESCAPE)) return 0;
        if (msg == WM_KEYDOWN && wp == VK_RETURN) {
            settings_submit_wifi(window);
            return 0;
        }
        if (msg == WM_KEYDOWN && wp == VK_TAB) {
            bool reverse = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            HWND next;
            if (id == SETTINGS_WIFI_CONNECT_ID)
                next = !reverse && IsWindowVisible(settings_wifi_user) ? settings_wifi_user : settings_wifi_key;
            else if (id == SETTINGS_WIFI_USER_ID) next = reverse ? settings_wifi_connect : settings_wifi_key;
            else next = reverse && IsWindowVisible(settings_wifi_user) ?
                        settings_wifi_user : settings_wifi_connect;
            if (next && IsWindowVisible(next) && IsWindowEnabled(next)) SetFocus(next);
            return 0;
        }
        if (msg == WM_KEYDOWN && (wp == VK_UP || wp == VK_DOWN || wp == VK_ESCAPE || wp == VK_F5) &&
            wifi_key(wp)) {
            settings_sync_wifi_controls(wp == VK_UP || wp == VK_DOWN);
            settings_standard_update_details(window);
            return 0;
        }
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK window_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        font = CreateFontW(-px(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH, L"Segoe UI");
        bold = CreateFontW(-px(14), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH, L"Segoe UI");
        heading = CreateFontW(-px(22), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH, L"Segoe UI");
        settings_nav_brush = CreateSolidBrush(SETTINGS_NAV_PANEL);
        settings_nav_divider_brush = CreateSolidBrush(UI_LINE);
        settings_window_brush = CreateSolidBrush(RGB(0x27, 0x27, 0x27));
        settings_card_brush = CreateSolidBrush(UI_CARD);
        if (!settings_nav_brush || !settings_nav_divider_brush || !settings_window_brush || !settings_card_brush) return -1;
        settings_nav_font = CreateFontW(-px(20), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                        DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                                        DEFAULT_PITCH, L"Segoe UI");
        settings_nav_title = settings_control(w, L"STATIC", L"Settings", SS_LEFT,
                                              20, 16, 180, 30, SETTINGS_NAV_TITLE_ID);
        settings_nav_search = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            px(12), px(58), px(176), px(32), w, (HMENU)(INT_PTR)SETTINGS_NAV_SEARCH_ID, settings_instance, NULL);
        settings_nav_search_icon = settings_control(w, L"STATIC", NULL, SS_OWNERDRAW,
                                                    164, 58, 24, 32, SETTINGS_NAV_SEARCH_ICON_ID);
        settings_navigation = CreateWindowExW(0, L"LISTBOX", NULL,
            WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED,
            px(0), px(104), px(200), px(476), w, (HMENU)(INT_PTR)SETTINGS_NAV_ID, settings_instance, NULL);
        if (!settings_nav_title || !settings_nav_search || !settings_nav_search_icon || !settings_navigation ||
            !SetWindowSubclass(settings_navigation, settings_navigation_subclass, SETTINGS_NAV_ID, 0))
            return -1;
        if (settings_nav_font) SendMessageW(settings_nav_title, WM_SETFONT, (WPARAM)settings_nav_font, TRUE);
        SendMessageW(settings_nav_search, EM_SETLIMITTEXT, sizeof(query) - 1, 0);
        SendMessageW(settings_nav_search, EM_SETCUEBANNER, TRUE, (LPARAM)L"Find a setting");
        settings_navigation_rebuild();
        return 0;
    }
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *measure = (MEASUREITEMSTRUCT *)lp;
        if (measure && measure->CtlID == SETTINGS_NAV_ID) {
            measure->itemHeight = px(SETTINGS_ITEM_H);
            OutputDebugStringA("[SETTINGS] Owner-draw navigation row measured\n");
            return TRUE;
        }
        if (measure && measure->CtlID == SETTINGS_ITEMS_ID) {
            measure->itemHeight = px(56);
            return TRUE;
        }
        break;
    }
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *draw = (DRAWITEMSTRUCT *)lp;
        if (!draw) break;
        HDC previous_dc = dc;
        dc = draw->hDC;
        if (draw->CtlID == SETTINGS_NAV_SEARCH_ICON_ID) {
            int x = logical(draw->rcItem.left) + 4;
            int y = logical(draw->rcItem.top) + 8;
            AppDrawGlyph(GL_SEARCH, x, y, 16, UI_TEXT2);
            dc = previous_dc;
            return TRUE;
        }
        if (draw->CtlID == SETTINGS_DETAILS_ID) {
            int width = logical(draw->rcItem.right - draw->rcItem.left);
            int height = logical(draw->rcItem.bottom - draw->rcItem.top);
            GdiRect card = NATIVE_RECT(0, 0, width, height);
            GdiRoundRect(card, 8, UI_CARD, GDI_TRANSPARENT);
            GdiRoundBorderAlpha(card, 8, UI_LINE, 130);
            WCHAR text[512] = {0};
            GetWindowTextW(draw->hwndItem, text, ARRAYSIZE(text));
            RECT content = draw->rcItem;
            content.left += px(16);
            content.top += px(12);
            content.right -= px(16);
            content.bottom -= px(12);
            SetBkMode(draw->hDC, TRANSPARENT);
            SetTextColor(draw->hDC, UI_TEXT);
            DrawTextW(draw->hDC, text, -1, &content,
                      DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS);
            dc = previous_dc;
            return TRUE;
        }
        if (draw->CtlID == SETTINGS_CANVAS_ID) {
            settings_paint_page_canvas(draw);
            dc = previous_dc;
            return TRUE;
        }
        if (draw->CtlID == SETTINGS_REFRESH_ID || draw->CtlID == SETTINGS_ACTION_ID ||
            draw->CtlID == SETTINGS_WIFI_CONNECT_ID) {
            int width = logical(draw->rcItem.right - draw->rcItem.left);
            int height = logical(draw->rcItem.bottom - draw->rcItem.top);
            GdiRect button = NATIVE_RECT(0, 0, width, height);
            unsigned state = draw->itemState;
            unsigned opacity = state & ODS_DISABLED ? 0x12u :
                               state & ODS_SELECTED ? 0x44u :
                               state & (ODS_HOTLIGHT | ODS_FOCUS) ? 0x30u : NOVA_QUICK_LINK_OPACITY;
            /* Owner-drawn buttons repaint in place on hover and focus. */
            if (draw->CtlID == SETTINGS_WIFI_CONNECT_ID)
                FillRect(draw->hDC, &draw->rcItem, settings_card_brush);
            else FillRect(draw->hDC, &draw->rcItem, settings_window_brush);
            settings_quick_link_fill(button, opacity, UI_BG);
            WCHAR text[128] = {0};
            GetWindowTextW(draw->hwndItem, text, ARRAYSIZE(text));
            RECT label = draw->rcItem;
            label.left += px(8);
            label.right -= px(8);
            SetBkMode(draw->hDC, TRANSPARENT);
            SetTextColor(draw->hDC, state & ODS_DISABLED ? UI_TEXT3 : UI_TEXT);
            DrawTextW(draw->hDC, text, -1, &label,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            dc = previous_dc;
            return TRUE;
        }
        if (draw->CtlID == SETTINGS_ITEMS_ID) {
            int y = logical(draw->rcItem.top);
            int height = logical(draw->rcItem.bottom) - y;
            int width = logical(draw->rcItem.right - draw->rcItem.left);
            bool selected = (draw->itemState & ODS_SELECTED) != 0;
            GdiRect card = NATIVE_RECT(6, y + 3, width - 12, height - 6);
            if (selected) settings_quick_link_fill(card, NOVA_QUICK_LINK_OPACITY, UI_CARD);
            else GdiRoundRect(card, 8, UI_CARD, GDI_TRANSPARENT);
            GdiColor color = selected ? UI_TEXT : UI_TEXT2;
            AppDrawGlyph(page_navigation[current_page].glyph, 18, y + (height - 16) / 2, 16, color);
            WCHAR wide[320] = {0};
            char utf8[384] = {0};
            if (SendMessageW(settings_items, LB_GETTEXT, draw->itemID, (LPARAM)wide) != LB_ERR)
                WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, sizeof(utf8), NULL, NULL);
            SetBkMode(draw->hDC, TRANSPARENT);
            RECT label = draw->rcItem;
            label.left += px(42);
            label.right -= px(16);
            SetTextColor(draw->hDC, color);
            DrawTextW(draw->hDC, wide, -1, &label,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            if (draw->itemState & ODS_FOCUS) {
                InflateRect(&label, -px(3), -px(4));
                DrawFocusRect(draw->hDC, &label);
            }
            dc = previous_dc;
            return TRUE;
        }
        if (draw->CtlID != SETTINGS_NAV_ID) {
            dc = previous_dc;
            break;
        }
        if (!settings_drawitem_seen) {
            settings_drawitem_seen = true;
            OutputDebugStringA("[SETTINGS] Owner-draw navigation WM_DRAWITEM received\n");
        }
        int y = logical(draw->rcItem.top);
        GdiFillRect(NATIVE_RECT(0, y, SETTINGS_SIDE_W, logical(draw->rcItem.bottom) - y), UI_PANEL);
        bool selected = (draw->itemState & ODS_SELECTED) != 0;
        GdiRect active = NATIVE_RECT(8, y + 2, SETTINGS_SIDE_W - 16, SETTINGS_ITEM_H - 4);
        if (selected) settings_quick_link_fill(active, NOVA_QUICK_LINK_OPACITY, UI_PANEL);
        INT_PTR page = (INT_PTR)draw->itemData;
        if (page >= PAGE_SYSTEM && page < SETTINGS_PAGE_COUNT) {
            GdiColor color = selected ? UI_TEXT : UI_TEXT2;
            AppDrawGlyph(page_navigation[page].glyph, 22, y + 8, 16, color);
            GdiTextT(48, y + 8, page_navigation[page].title, color);
        } else {
            GdiTextT(20, y + 8, "No results", UI_TEXT3);
        }
        dc = previous_dc;
        return TRUE;
    }
    case WM_CTLCOLORLISTBOX:
        if ((HWND)lp == settings_navigation) {
            SetBkColor((HDC)wp, SETTINGS_NAV_PANEL);
            SetTextColor((HDC)wp, SETTINGS_NAV_TEXT);
            SetBkMode((HDC)wp, OPAQUE);
            return (LRESULT)settings_nav_brush;
        }
        if ((HWND)lp == settings_items) {
            SetBkColor((HDC)wp, UI_CARD);
            SetTextColor((HDC)wp, UI_TEXT);
            SetBkMode((HDC)wp, TRANSPARENT);
            return (LRESULT)settings_card_brush;
        }
        break;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == settings_nav_search_icon) {
            SetBkColor((HDC)wp, RGB(0x27, 0x27, 0x27));
            SetTextColor((HDC)wp, SETTINGS_NAV_TEXT_ACTIVE);
            SetBkMode((HDC)wp, OPAQUE);
            return (LRESULT)settings_window_brush;
        }
        if ((HWND)lp == settings_nav_title) {
            SetBkColor((HDC)wp, SETTINGS_NAV_PANEL);
            SetTextColor((HDC)wp, SETTINGS_NAV_TEXT_ACTIVE);
            SetBkMode((HDC)wp, OPAQUE);
            return (LRESULT)settings_nav_brush;
        }
        SetBkColor((HDC)wp, RGB(0x27, 0x27, 0x27));
        SetTextColor((HDC)wp, UI_TEXT);
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)settings_window_brush;
    case WM_CTLCOLOREDIT:
        if ((HWND)lp == settings_nav_search) {
            SetBkColor((HDC)wp, RGB(0x27, 0x27, 0x27));
            SetTextColor((HDC)wp, SETTINGS_NAV_TEXT_ACTIVE);
            SetBkMode((HDC)wp, OPAQUE);
            return (LRESULT)settings_window_brush;
        }
        SetBkColor((HDC)wp, UI_CARD);
        SetTextColor((HDC)wp, UI_TEXT);
        SetBkMode((HDC)wp, OPAQUE);
        return (LRESULT)settings_card_brush;
        break;
    case WM_COMMAND:
        if ((int)LOWORD(wp) == SETTINGS_NAV_SEARCH_ID && HIWORD(wp) == EN_CHANGE) {
            WCHAR wide[ARRAYSIZE(query)] = {0};
            char text[sizeof(query)] = {0};
            GetWindowTextW(settings_nav_search, wide, ARRAYSIZE(wide));
            WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, sizeof(text), NULL, NULL);
            strncpy(query, text, sizeof(query) - 1);
            finding = query[0] != 0;
            settings_navigation_rebuild();
            return 0;
        }
        if ((int)LOWORD(wp) == SETTINGS_NAV_ID && HIWORD(wp) == LBN_SELCHANGE) {
            LRESULT index = SendMessageW(settings_navigation, LB_GETCURSEL, 0, 0);
            if (index >= 0) {
                LRESULT selected = SendMessageW(settings_navigation, LB_GETITEMDATA, (WPARAM)index, 0);
                if (selected >= PAGE_SYSTEM && selected < SETTINGS_PAGE_COUNT)
                    change_page(w, (SettingsPage)selected);
            }
            return 0;
        }
        if ((int)LOWORD(wp) == SETTINGS_ITEMS_ID && HIWORD(wp) == LBN_SELCHANGE) {
            int selected = (int)SendMessageW(settings_items, LB_GETCURSEL, 0, 0);
            if (selected >= 0 && current_page == PAGE_WIFI && (unsigned)selected < wifi.view.count) {
                wifi_choose(selected);
                wifi_build_view();
                settings_sync_wifi_controls(true);
                settings_standard_update_details(w);
            }
            if (selected >= 0 && current_page == PAGE_BLUETOOTH && (unsigned)selected < bluetooth.count) {
                bluetooth_selected = bluetooth.rows[selected].address;
                SetWindowTextW(settings_action, bluetooth.rows[selected].paired ? L"Remove device" : L"Pair device");
            }
            if (selected >= 0 && current_page == PAGE_APPS && (unsigned)selected < installed_apps.count) {
                lstrcpyW(installed_apps.selected, installed_apps.rows[selected].full);
            }
            if (selected >= 0 && current_page == PAGE_PRINTERS) printers.focused = (unsigned)selected;
            if (current_page == PAGE_WIFI)
                SetWindowTextW(settings_action, wifi.connected ? L"Disconnect" : L"Connect selected");
            if (current_page == PAGE_APPS)
                SetWindowTextW(settings_action, selected >= 0 ? L"Uninstall selected app" : L"Select an app");
            return 0;
        }
        if (current_page == PAGE_WIFI && (HWND)lp == settings_wifi_connect &&
            LOWORD(wp) == SETTINGS_WIFI_CONNECT_ID && HIWORD(wp) == BN_CLICKED) {
            settings_submit_wifi(w);
            return 0;
        }
        if ((int)LOWORD(wp) == SETTINGS_NET_MANUAL_ID && HIWORD(wp) == BN_CLICKED) {
            ethernet.manual = SendMessageW(settings_net_manual, BM_GETCHECK, 0, 0) == BST_CHECKED;
            for (int i = 0; i < SETTINGS_NET_FIELDS; ++i)
                EnableWindow(settings_net_edits[i], ethernet.manual && !ethernet.applying);
            return 0;
        }
        if ((int)LOWORD(wp) == SETTINGS_REFRESH_ID && HIWORD(wp) == BN_CLICKED) {
            settings_standard_reload(w);
            return 0;
        }
        if ((int)LOWORD(wp) == SETTINGS_ACTION_ID && HIWORD(wp) == BN_CLICKED) {
            settings_standard_action(w);
            return 0;
        }
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(w, &ps);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_ERASEBKGND: {
        RECT area;
        GetClientRect(w, &area);
        FillRect((HDC)wp, &area, settings_window_brush);
        RECT sidebar = {0, 0, px(SETTINGS_SIDE_W), area.bottom};
        FillRect((HDC)wp, &sidebar, settings_nav_brush);
        RECT divider = {px(SETTINGS_SIDE_W - 1), 0, px(SETTINGS_SIDE_W), area.bottom};
        FillRect((HDC)wp, &divider, settings_nav_divider_brush);
        return 1;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_MOUSEMOVE:
    case WM_MOUSEWHEEL:
    case WM_KEYDOWN:
    case WM_CHAR:
        /* Standard child controls own navigation and input. */
        return 0;
    case WM_SETTINGCHANGE:
        if (current_page == PAGE_PERSONALIZATION) {
            load_personalization();
            settings_standard_update_details(w);
        }
        if (current_page == PAGE_DISPLAY) {
            cancel_display_drag(w);
            refresh_display();
            settings_standard_update_details(w);
        }
        return 0;
    case WM_THEMECHANGED:
        if (current_page == PAGE_PERSONALIZATION) {
            load_visual_style_selection();
            settings_standard_update_details(w);
        }
        return 0;
    case WM_DISPLAYCHANGE:
        if (current_page == PAGE_DISPLAY) {
            cancel_display_drag(w);
            refresh_display();
            settings_standard_update_details(w);
        }
        return 0;
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        cancel_display_drag(w);
        if (current_page == PAGE_DISPLAY) refresh_display();
        SetWindowPos(w, NULL, r->left, r->top, r->right-r->left, r->bottom-r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE:
        settings_standard_layout(w, LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_TIMER: {
        poll_icon_install(w);
        poll_reset();
        printer_poll();
        bool applied = ethernet_poll();
        bool firewall_applied = firewall_poll();
        bool bluetooth_changed = bluetooth_tick(current_page == PAGE_BLUETOOTH);
        bool wifi_changed = current_page == PAGE_WIFI && wifi_tick();
        bool accounts_changed = current_page == PAGE_ACCOUNTS && account_tick();
        bool apps_changed = poll_installed_apps(current_page == PAGE_APPS);
        bool network_changed = current_page == PAGE_NETWORK && refresh_network();
        bool firewall_changed = current_page == PAGE_FIREWALL && refresh_firewall();
        if (current_page == PAGE_STORAGE || current_page == PAGE_SYSTEM || current_page == PAGE_TIME_LANGUAGE ||
            current_page == PAGE_PRINTERS ||
            (current_page == PAGE_FIREWALL && (firewall_changed || firewall_applied)) ||
            (current_page == PAGE_BLUETOOTH && bluetooth_changed) ||
            wifi_changed || accounts_changed || apps_changed ||
            (current_page == PAGE_NETWORK && (network_changed || applied)) ||
            (current_page == PAGE_SOUND && refresh_sound()))
            settings_standard_update_details(w);
        return 0;
    }
    case SETTINGS_WIFI_EVENT:
        if (wifi_event(wp, lp)) settings_standard_update_details(w);
        return 0;
    case WM_DESTROY:
        KillTimer(w, 1);
        wifi_close();
        account_close();
        if (installed_apps.job) CloseHandle(installed_apps.job);
        if (settings_navigation) RemoveWindowSubclass(settings_navigation, settings_navigation_subclass,
                                                       SETTINGS_NAV_ID);
        if (settings_nav_brush) DeleteObject(settings_nav_brush);
        if (settings_nav_divider_brush) DeleteObject(settings_nav_divider_brush);
        if (settings_window_brush) DeleteObject(settings_window_brush);
        if (settings_card_brush) DeleteObject(settings_card_brush);
        if (font) DeleteObject(font);
        if (bold) DeleteObject(bold);
        if (heading) DeleteObject(heading);
        if (settings_nav_font) DeleteObject(settings_nav_font);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

#include "settings_discovery.h"

static bool command_page(const char *arg, SettingsPage *page)
{
    if (!strnicmp(arg, "ms-settings:", 12)) arg += 12;
    if (!stricmp(arg, "accounts") || !stricmp(arg, "yourinfo") || !stricmp(arg, "otherusers") ||
        !stricmp(arg, "signinoptions") || !stricmp(arg, "accounts-add")) {
        *page = PAGE_ACCOUNTS;
        return true;
    }
    if (!stricmp(arg, "appsfeatures") || !stricmp(arg, "installed-apps") || !stricmp(arg, "appsforwebsites")) {
        *page = PAGE_APPS;
        return true;
    }
    if (!*arg || !stricmp(arg, "system") || !stricmp(arg, "recovery")) {
        *page = PAGE_SYSTEM;
        return true;
    }
    if (!stricmp(arg, "about")) {
        *page = PAGE_ABOUT;
        return true;
    }
    if (!stricmp(arg, "printers")) {
        *page = PAGE_PRINTERS;
        return true;
    }
    if (!stricmp(arg, "bluetooth") || !stricmp(arg, "connecteddevices") || !stricmp(arg, "devices")) {
        *page = PAGE_BLUETOOTH;
        return true;
    }
    if (!stricmp(arg, "network-wifi") || !stricmp(arg, "network-wifisettings") ||
        !stricmp(arg, "availablenetworks")) {
        *page = PAGE_WIFI;
        return true;
    }
    if (!stricmp(arg, "firewall") || !stricmp(arg, "network-firewall") || !stricmp(arg, "windowsdefender")) {
        *page = PAGE_FIREWALL;
        return true;
    }
    if (!stricmp(arg, "dateandtime") || !stricmp(arg, "regionformatting") ||
        !stricmp(arg, "regionlanguage") || !stricmp(arg, "keyboard")) {
        *page = PAGE_TIME_LANGUAGE;
        return true;
    }
    if (!stricmp(arg, "storage") || !stricmp(arg, "storagesense") || !stricmp(arg, "savelocations")) {
        *page = PAGE_STORAGE;
        return true;
    }
    if (!stricmp(arg, "display") || !stricmp(arg, "screenrotation")) {
        *page = PAGE_DISPLAY;
        return true;
    }
    if (!stricmp(arg, "sound") || !stricmp(arg, "sound-devices") || !stricmp(arg, "apps-volume")) {
        *page = PAGE_SOUND;
        return true;
    }
    if (!stricmp(arg, "network") || !stricmp(arg, "network-status") ||
        !stricmp(arg, "network-ethernet") || !stricmp(arg, "network-advancedsettings")) {
        *page = PAGE_NETWORK;
        return true;
    }
    if (!stricmp(arg, "personalization") || !stricmp(arg, "personalization-background") ||
        !stricmp(arg, "personalization-colors") || !stricmp(arg, "background") ||
        !stricmp(arg, "colors") || !stricmp(arg, "themes")) {
        *page = PAGE_PERSONALIZATION;
        return true;
    }
    return false;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "--accept-network-discovery")) return discovery_apply_command(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "--install-icon-set")) return icon_install_command();
    if (argc == 3 && !strcmp(argv[1], "--printer-add")) return (int)add_printer(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "--printer-remove")) return (int)remove_printer();
    if (argc > 1 && !strcmp(argv[1], "--apply-ethernet")) return ethernet_apply_command(argc, argv);
    if (argc > 1 && !strcmp(argv[1], "--firewall-change")) return firewall_apply_command(argc, argv);
    if (argc == 2 && !strcmp(argv[1], "--reset-keep-files"))
        return (int)InitiateShutdownW(NULL, NULL, 0, SHUTDOWN_RESTART | SHUTDOWN_NOVA_RESET_KEEP_FILES, 0);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SettingsPage initial = PAGE_SYSTEM;
    bool check = argc == 2 && !strcmp(argv[1], "check");
    unsigned account_admin_form = NOVA_WM_ACCOUNTS_OVERVIEW;
    DWORD account_rid = 0;
    if (argc == 2 && !strcmp(argv[1], "--admin-account-add")) {
        account_admin_form = NOVA_WM_ACCOUNTS_ADD;
        initial = PAGE_ACCOUNTS;
    } else if (argc == 3 && (!strcmp(argv[1], "--admin-account-remove") || !strcmp(argv[1], "--admin-account-type"))) {
        char *end;
        account_rid = (DWORD)strtoul(argv[2], &end, 10);
        if (!account_rid || *end) return ERROR_INVALID_PARAMETER;
        account_admin_form = !strcmp(argv[1], "--admin-account-type") ? NOVA_WM_ACCOUNTS_TYPE : NOVA_WM_ACCOUNTS_REMOVE;
        initial = PAGE_ACCOUNTS;
    } else if (argc == 2 && !stricmp(argv[1], "ms-settings:network-tray")) {
        if (show_discovery_prompt()) return 0;
        initial = PAGE_NETWORK;
    } else if (argc > 1 && !check && !command_page(argv[1], &initial)) return 1;
    HINSTANCE instance = GetModuleHandleW(NULL);
    settings_instance = instance;
    WNDCLASSW cls = {
        .lpfnWndProc = window_proc, .hInstance = instance,
        .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)), .lpszClassName = L"NovaSettings",
    };
    if (!RegisterClassW(&cls)) return 1;
    UINT system_dpi = GetDpiForSystem();
    if (system_dpi) dpi = system_dpi;
    RECT frame = {0, 0, px(860), px(580)};
    AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    HWND w = CreateWindowExW(0, cls.lpszClassName, L"Settings", WS_OVERLAPPEDWINDOW,
                            CW_USEDEFAULT, CW_USEDEFAULT, frame.right-frame.left, frame.bottom-frame.top,
                            NULL, NULL, instance, NULL);
    if (!w) return 1;
    change_page(w, initial);
    if (account_admin_form != NOVA_WM_ACCOUNTS_OVERVIEW && !account_begin_admin(account_admin_form, account_rid)) {
        DestroyWindow(w);
        return ERROR_ACCESS_DENIED;
    }
    SetTimer(w, 1, 1000, NULL);
    ShowWindow(w, SW_SHOW);
    if (argc == 2 && !stricmp(argv[1], "ms-settings:accounts-add") && accounts.manage)
        account_launch(w, NOVA_WM_ACCOUNTS_ADD, 0);
    UpdateWindow(w);
    int check_exit = 0;
    if (check) {
        check_exit = settings_standard_check(w);
        change_page(w, PAGE_SYSTEM);
        DestroyWindow(w);
    }
    MSG msg;
    BOOL result;
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    release_personalization();
    release_icon_packs();
    if (icon_install_worker) CloseHandle(icon_install_worker);
    stop_sound();
    if (ethernet.applying) CloseHandle(ethernet.applying);
    if (reset_worker) CloseHandle(reset_worker);
    if (printer_worker) CloseHandle(printer_worker);
    if (firewall_worker) CloseHandle(firewall_worker);
    if (bluetooth_worker) CloseHandle(bluetooth_worker);
    if (network_iphelper) FreeLibrary(network_iphelper);
    return result < 0 ? 1 : check ? check_exit : (int)accounts.exit_code;
}
