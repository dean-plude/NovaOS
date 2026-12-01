/* The standalone Settings process owns its pages and Win32 window. */
#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>
#include <winspool.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "native_window_paint.h"
#define SETTINGS_RECT NATIVE_RECT
#include "../../kernel/apps/settings_view.h"

static HFONT bold, heading;
static int content_scroll, navigation_scroll;
static struct {
    int *position;
    unsigned part;
    int grab, x, y;
} scroll_drag;
static bool finding;
static char query[32];
static struct {
    bool active, drawn, content_drawn;
    NovaWmScrollPaint bar;
} paint_check;
typedef enum {
    PAGE_SYSTEM, PAGE_BLUETOOTH, PAGE_DISPLAY, PAGE_SOUND, PAGE_PERSONALIZATION, PAGE_APPS,
    PAGE_STORAGE, PAGE_NETWORK, PAGE_WIFI, PAGE_FIREWALL, PAGE_ACCOUNTS, PAGE_TIME_LANGUAGE,
    PAGE_PRINTERS, PAGE_ABOUT, SETTINGS_PAGE_COUNT,
} SettingsPage;
static SettingsPage current_page = SETTINGS_PAGE_COUNT;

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
#include "../../kernel/apps/glyph_view.h"
#include "../../kernel/apps/file_browser_glyph_points.h"

static void AppDrawGlyph(Glyph g, int x, int y, int s, GdiColor c)
{
    switch (g) {
#include "../../kernel/apps/file_browser_glyphs.inc"
#include "../../kernel/apps/printer_glyph.inc"
#include "../../kernel/apps/bluetooth_glyph.inc"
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
#include "../../kernel/apps/ui_scroll_view.h"
#include "../../kernel/apps/ui_scroll_view.inc"
#undef GDI_PT
#undef GdiPoint
#undef RECT
#undef NOVA_UI_SCROLL_WIN32

#include "../../kernel/apps/settings_navigation.inc"
#include "../../kernel/apps/settings_storage.inc"
#include "settings_personalization.h"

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
    content_scroll = 0;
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

static void paint(HWND w)
{
    PAINTSTRUCT ps;
    dc = BeginPaint(w, &ps);
    update = ps.rcPaint;
    GdiRect c = client(w);
    GdiSetClip(c);
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ old = SelectObject(dc, font);
    GdiFillRect(c, UI_BG);
    if (SettingsClientPaintFits(c)) {
        SettingsFrame frame = SettingsFrameOf(c);
        NovaWmSettingsNavigation nav = { .find = finding };
        strcpy(nav.query, query);
        SettingsPage pages[SETTINGS_PAGE_COUNT];
        nav.count = navigation_pages(pages);
        nav.bar = scroll_bar(c, &frame, &navigation_scroll);
        for (unsigned i = 0; i < nav.count; ++i) {
            nav.rows[i].glyph = page_navigation[pages[i]].glyph;
            nav.rows[i].current = pages[i] == current_page;
            strcpy(nav.rows[i].label, page_navigation[pages[i]].title);
        }
        SettingsPaintSidebar(&nav, c, &frame);
        GdiTextLarge(frame.px, 20, page_navigation[current_page].title, UI_TEXT);
        if (current_page == PAGE_PRINTERS) refresh_printers();
        NovaWmScrollPaint bar = scroll_bar(c, &frame, &content_scroll);
        GdiSetClip(frame.view);
        int top = frame.py - content_scroll;
        if (current_page == PAGE_PERSONALIZATION) {
            for (unsigned i = 0; i < 2; ++i)
                SettingsPaintPersonalizationTab(SettingsPersonalizationTabRect(frame.px, top, i),
                                                i, personalization_icons == (i != 0));
            if (personalization_icons) paint_personalization_icons(frame.px, top, frame.pw);
            else paint_personalization(SettingsBackgroundLayoutOf(frame.px, top, frame.pw, picture_count, 1));
        } else if (current_page == PAGE_DISPLAY) {
            paint_display(frame.px, top, frame.pw);
        } else if (current_page == PAGE_NETWORK) {
            paint_network(frame.px, top, frame.pw);
        } else if (current_page == PAGE_SYSTEM) {
            paint_system(frame.px, top, frame.pw);
        } else if (current_page == PAGE_ABOUT) {
            paint_about(frame.px, top, frame.pw);
        } else if (current_page == PAGE_SOUND) {
            paint_sound(frame.px, top, frame.pw);
        } else if (current_page == PAGE_TIME_LANGUAGE) {
            paint_time_language(frame.px, top, frame.pw);
        } else if (current_page == PAGE_PRINTERS) {
            SettingsPaintPrinters(&printers, frame.px, top, frame.pw);
        } else if (current_page == PAGE_FIREWALL) {
            if (firewall_available) SettingsPaintFirewall(&firewall, frame.px, top, frame.pw);
            else GdiTextT(frame.px, top, "Firewall settings are unavailable.", UI_TEXT2);
        } else if (current_page == PAGE_BLUETOOTH) {
            bluetooth_paint(frame.px, top, frame.pw);
        } else if (current_page == PAGE_WIFI) {
            SettingsPaintWifi(&wifi.view, frame.px, top, frame.pw);
        } else if (current_page == PAGE_ACCOUNTS) {
            account_paint(frame.px, top, frame.pw);
        } else if (current_page == PAGE_APPS) {
            paint_installed_apps(frame.px, top, frame.pw);
        } else {
            NovaWmSettingsStorageInfo storage = storage_status(frame.pw);
            SettingsPaintStorage(&storage, frame.px, top, frame.pw);
        }
        if (paint_check.active) {
            paint_check.drawn = true;
            paint_check.bar = bar;
            /* Sample the page body while its paint DC still owns the surface. */
            if (!bar.pos) {
                int bottom = min(frame.py + 120, frame.view.y + frame.view.h);
                int right = frame.px + min(frame.pw, 160);
                for (int y = frame.py; y < bottom && !paint_check.content_drawn; y += 4) {
                    for (int x = frame.px; x < right; x += 4) {
                        COLORREF pixel = GetPixel(dc, px(x), px(y));
                        if (pixel != (COLORREF)-1 && pixel != UI_BG) {
                            paint_check.content_drawn = true;
                            break;
                        }
                    }
                }
            }
        }
        GdiSetClip(c);
        UiPaintScrollbar(&bar,c);
    }
    SelectObject(dc, old);
    EndPaint(w, &ps);
}

static void fonts(HWND w)
{
    UINT current = GetDpiForWindow(w);
    dpi = current ? current : 96;
    if (font) DeleteObject(font);
    if (bold) DeleteObject(bold);
    if (heading) DeleteObject(heading);
    font = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       0, 0, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Inter");
    bold = CreateFontW(-px(13), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       0, 0, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Inter");
    heading = CreateFontW(-px(24), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          0, 0, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Inter");
}

static bool navigation_key(HWND w, WPARAM key)
{
    GdiRect c = client(w);
    SettingsFrame frame = SettingsFrameOf(c);
    if (finding) {
        if (key == VK_ESCAPE || key == VK_TAB || key == VK_RETURN ||
            key == VK_UP || key == VK_DOWN) {
            SettingsPage pages[SETTINGS_PAGE_COUNT];
            unsigned count = navigation_pages(pages);
            int selected = -1;
            for (unsigned i = 0; i < count; ++i)
                if (pages[i] == current_page) selected = (int)i;
            if (count && key == VK_RETURN) change_page(w, pages[selected < 0 ? 0 : selected]);
            if (key == VK_UP || key == VK_DOWN) {
                if (!count) return true;
                if (key == VK_UP) selected = selected > 0 ? selected - 1 : 0;
                if (key == VK_DOWN && selected + 1 < (int)count) ++selected;
                change_page(w, pages[selected]);
                return true;
            }
            finding = false;
            query[0] = 0;
            navigation_scroll = 0;
            return true;
        }
        return false;
    }
    if (key == 'F' && !frame.slim && !accounts.elevated_form &&
        GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) {
        finding = true;
        return true;
    }
    if (!accounts.elevated_form && key == VK_UP && current_page > PAGE_SYSTEM) {
        change_page(w, current_page - 1);
        return true;
    }
    if (!accounts.elevated_form && key == VK_DOWN && current_page < PAGE_ABOUT) {
        change_page(w, current_page + 1);
        return true;
    }
    NovaWmScrollPaint bar = scroll_bar(c, &frame, &content_scroll);
    if (key == VK_PRIOR) content_scroll -= bar.page > 48 ? bar.page - 48 : bar.page;
    else if (key == VK_NEXT) content_scroll += bar.page > 48 ? bar.page - 48 : bar.page;
    else if (key == VK_HOME) content_scroll = 0;
    else if (key == VK_END) content_scroll = UiScrollMaxPosition(bar.max, bar.page);
    else return false;
    return true;
}

static LRESULT CALLBACK window_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: paint(w); return 0;
    case WM_LBUTTONDOWN: {
        int x = logical((short)LOWORD(lp)), y = logical((short)HIWORD(lp));
        GdiRect c = client(w);
        SettingsFrame f = SettingsFrameOf(c);
        if (accounts.elevated_form && !inside(f.view, x, y)) return 0;
        if (begin_scroll(w, c, &f, x, y)) return 0;
        finding = !f.slim && x > 12 && x < f.side - 12 && y >= SETTINGS_FIND_Y &&
                  y < SETTINGS_FIND_Y + SETTINGS_FIND_H;
        if (x >= 0 && x < f.side && y >= SettingsNavTop(&f)) {
            SettingsPage pages[SETTINGS_PAGE_COUNT];
            unsigned count = navigation_pages(pages);
            unsigned row = (unsigned)(y - SettingsNavTop(&f) + navigation_scroll) / SETTINGS_ITEM_H;
            if (row < count) {
                cancel_display_drag(w);
                change_page(w, pages[row]);
                query[0] = 0;
            }
        } else if (current_page == PAGE_PERSONALIZATION && inside(f.view, x, y)) {
            personalization_click(w, &f, x, y);
        } else if (current_page == PAGE_DISPLAY && inside(f.view, x, y)) {
            display_mouse_down(w, f.px, f.py - content_scroll, f.pw, x, y);
        } else if (current_page == PAGE_SOUND && inside(f.view, x, y)) {
            sound_click(x - f.px, y - f.py + content_scroll, f.pw);
        } else if (current_page == PAGE_NETWORK && inside(f.view, x, y)) {
            ethernet_click(w, f.px, f.py - content_scroll, f.pw, x, y);
        } else if (current_page == PAGE_TIME_LANGUAGE && inside(f.view, x, y)) {
            time_language_click(w, f.px, f.py - content_scroll, f.pw, x, y);
        } else if (current_page == PAGE_PRINTERS && inside(f.view, x, y)) {
            printers_click(w, f.px, f.py - content_scroll, f.pw, x, y);
        } else if (current_page == PAGE_FIREWALL && inside(f.view, x, y)) {
            firewall_click(w, f.px, f.py - content_scroll, f.pw, x, y);
        } else if (current_page == PAGE_BLUETOOTH && inside(f.view, x, y)) {
            bluetooth_mouse(f.px, f.py - content_scroll, f.pw, x, y);
        } else if (current_page == PAGE_WIFI && inside(f.view, x, y)) {
            wifi_click(f.px, f.py - content_scroll, f.pw, x, y);
        } else if (current_page == PAGE_ACCOUNTS && inside(f.view, x, y)) {
            account_click(w, x, y);
        } else if (current_page == PAGE_APPS && inside(f.view, x, y)) {
            installed_apps_click(f.px, f.py - content_scroll, f.pw, x, y);
        }
        InvalidateRect(w, NULL, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (scroll_drag.position) {
            move_scroll(w, logical((short)LOWORD(lp)), logical((short)HIWORD(lp)));
            return 0;
        }
        if (display_drag.active) {
            display_drag.x = logical((short)LOWORD(lp)) - display_drag.offset_x;
            display_drag.y = logical((short)HIWORD(lp)) - display_drag.offset_y;
            InvalidateRect(w, NULL, FALSE);
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (scroll_drag.position) {
            stop_scroll(w);
            return 0;
        }
        if (display_drag.active) {
            SettingsFrame f = SettingsFrameOf(client(w));
            display_mouse_up(w, f.px, f.py - content_scroll, f.pw,
                             logical((short)LOWORD(lp)), logical((short)HIWORD(lp)));
            return 0;
        }
        if (current_page == PAGE_SYSTEM) {
            SettingsFrame frame = SettingsFrameOf(client(w));
            int x = logical((short)LOWORD(lp)), y = logical((short)HIWORD(lp));
            if (inside(frame.view, x, y)) system_click(w, &frame, x, y);
            InvalidateRect(w, NULL, FALSE);
            return 0;
        }
        break;
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
        stop_scroll(w);
        cancel_display_drag(w);
        break;
    case WM_KEYDOWN:
        if (!finding && ((current_page == PAGE_NETWORK && ethernet_key(w, wp)) ||
                         (current_page == PAGE_BLUETOOTH && bluetooth_key(wp)) ||
                         (current_page == PAGE_WIFI && wifi_key(wp)) ||
                         (current_page == PAGE_ACCOUNTS && account_key(w, wp)) ||
                         (current_page == PAGE_APPS && installed_apps_key(wp)))) {
            InvalidateRect(w, NULL, FALSE);
            return 0;
        }
        if (navigation_key(w, wp)) {
            InvalidateRect(w, NULL, FALSE);
            return 0;
        }
        break;
    case WM_CHAR:
        if (finding) {
            size_t n = strlen(query);
            if (wp == '\b' && n) query[n-1] = 0;
            else if (wp >= ' ' && wp <= '~' && n + 1 < sizeof(query)) {
                query[n] = (char)wp;
                query[n+1] = 0;
            }
            navigation_scroll = 0;
            InvalidateRect(w, NULL, FALSE);
        } else if (current_page == PAGE_NETWORK && ethernet_char(wp)) {
            InvalidateRect(w, NULL, FALSE);
        } else if (current_page == PAGE_PRINTERS && printers_char(w, wp)) {
            InvalidateRect(w, NULL, FALSE);
        } else if (current_page == PAGE_WIFI && wifi_char(wp)) {
            InvalidateRect(w, NULL, FALSE);
        } else if (current_page == PAGE_ACCOUNTS && account_char(wp)) {
            InvalidateRect(w, NULL, FALSE);
        }
        return 0;
    case WM_MOUSEWHEEL: {
        POINT p = {(short)LOWORD(lp), (short)HIWORD(lp)};
        ScreenToClient(w, &p);
        SettingsFrame frame = SettingsFrameOf(client(w));
        int *position = logical(p.x) < frame.side && !accounts.elevated_form ?
                        &navigation_scroll : &content_scroll;
        cancel_display_drag(w);
        *position -= 48 * (short)HIWORD(wp) / WHEEL_DELTA;
        InvalidateRect(w, NULL, FALSE);
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (current_page == PAGE_PERSONALIZATION) {
            load_personalization();
            InvalidateRect(w, NULL, FALSE);
        }
        if (current_page == PAGE_DISPLAY) {
            cancel_display_drag(w);
            refresh_display();
            InvalidateRect(w, NULL, FALSE);
        }
        return 0;
    case WM_THEMECHANGED:
        if (current_page == PAGE_PERSONALIZATION) {
            load_visual_style_selection();
            InvalidateRect(w, NULL, FALSE);
        }
        return 0;
    case WM_DISPLAYCHANGE:
        if (current_page == PAGE_DISPLAY) {
            cancel_display_drag(w);
            refresh_display();
            InvalidateRect(w, NULL, FALSE);
        }
        return 0;
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        cancel_display_drag(w);
        if (current_page == PAGE_DISPLAY) refresh_display();
        fonts(w);
        SetWindowPos(w, NULL, r->left, r->top, r->right-r->left, r->bottom-r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE:
        cancel_display_drag(w);
        InvalidateRect(w, NULL, FALSE);
        break;
    case WM_TIMER: {
        if (wp == 2) {
            if (scroll_drag.position) {
                GdiRect c = client(w);
                SettingsFrame f = SettingsFrameOf(c);
                NovaWmScrollPaint bar = scroll_bar(c, &f, scroll_drag.position);
                if (scroll_part(bar, scroll_drag.x, scroll_drag.y) == scroll_drag.part) {
                    scroll_step(scroll_drag.position, bar, scroll_drag.part);
                    InvalidateRect(w, NULL, FALSE);
                }
                SetTimer(w, 2, 62, NULL);
            }
            return 0;
        }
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
            InvalidateRect(w, NULL, FALSE);
        return 0;
    }
    case SETTINGS_WIFI_EVENT:
        if (wifi_event(wp, lp)) InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_DESTROY:
        KillTimer(w, 1);
        stop_scroll(w);
        wifi_close();
        account_close();
        if (installed_apps.job) CloseHandle(installed_apps.job);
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

static void check_paint(HWND w)
{
    paint_check.drawn = paint_check.content_drawn = false;
    InvalidateRect(w, NULL, FALSE);
    UpdateWindow(w);
}

static void check_result(unsigned counts[2], bool ok, SettingsPage page, GdiRect size, const char *assertion)
{
    counts[ok ? 0 : 1]++;
    if (ok) return;
    char line[160];
    snprintf(line, sizeof(line), "[SETTINGS] check: FAILED %s at %d x %d: %s\n",
             page_navigation[page].title, size.w, size.h, assertion);
    OutputDebugStringA(line);
}

static int run_paint_check(HWND w)
{
    static const char *const uris[SETTINGS_PAGE_COUNT] = {
        [PAGE_SYSTEM] = "ms-settings:system", [PAGE_BLUETOOTH] = "ms-settings:bluetooth",
        [PAGE_DISPLAY] = "ms-settings:display", [PAGE_SOUND] = "ms-settings:sound",
        [PAGE_PERSONALIZATION] = "ms-settings:personalization", [PAGE_APPS] = "ms-settings:appsfeatures",
        [PAGE_STORAGE] = "ms-settings:storage", [PAGE_NETWORK] = "ms-settings:network",
        [PAGE_WIFI] = "ms-settings:network-wifi", [PAGE_FIREWALL] = "ms-settings:firewall",
        [PAGE_ACCOUNTS] = "ms-settings:accounts", [PAGE_TIME_LANGUAGE] = "ms-settings:dateandtime",
        [PAGE_PRINTERS] = "ms-settings:printers", [PAGE_ABOUT] = "ms-settings:about",
    };
    static const GdiRect sizes[] = {{0, 0, 400, 300}, {0, 0, 860, 580}, {0, 0, 1200, 720}};
    unsigned counts[2] = {0, 0};
    paint_check.active = true;
    for (unsigned i = 0; i < ARRAYSIZE(sizes); ++i) {
        GdiRect target = sizes[i];
        RECT outer = {0, 0, px(target.w), px(target.h)};
        BOOL adjusted = AdjustWindowRectExForDpi(&outer, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
        BOOL resized = adjusted && SetWindowPos(w, NULL, 0, 0, outer.right - outer.left, outer.bottom - outer.top,
                                               SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        GdiRect size = client(w);
        check_result(counts, resized && size.w == target.w && size.h == target.h,
                     PAGE_SYSTEM, target, "client size was not applied");
        for (SettingsPage page = PAGE_SYSTEM; page < SETTINGS_PAGE_COUNT; ++page) {
            if (!i) {
                SettingsPage found = SETTINGS_PAGE_COUNT;
                check_result(counts, command_page(uris[page], &found) && found == page,
                             page, target, "not found by its ms-settings: name");
                check_result(counts, matches_navigation(page, page_navigation[page].title),
                             page, target, "not found by searching for its name");
            }
            change_page(w, page);
            check_paint(w);
            check_result(counts, paint_check.drawn && paint_check.content_drawn,
                         page, target, "nothing drawn in the page body");
            check_result(counts, SettingsFrameOf(size).slim == (target.w < SETTINGS_SLIM_BELOW),
                         page, target, "wrong sidebar");
            navigation_key(w, VK_END);
            check_paint(w);
            NovaWmScrollPaint bar = paint_check.bar;
            check_result(counts, paint_check.drawn && bar.pos + bar.page >= bar.max,
                         page, target, "its end cannot be scrolled into view");
        }
    }
    paint_check.active = false;
    char line[96];
    snprintf(line, sizeof(line), "settings check: %u passed, %u failed\n", counts[0], counts[1]);
    OutputDebugStringA(line);
    return counts[1] != 0;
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
    fonts(w);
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
        check_exit = run_paint_check(w);
        change_page(w, PAGE_SYSTEM);
        DestroyWindow(w);
    }
    MSG msg;
    BOOL result;
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (font) DeleteObject(font);
    if (bold) DeleteObject(bold);
    if (heading) DeleteObject(heading);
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
