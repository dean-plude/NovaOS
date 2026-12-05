/* Explorer's dock owns an ordinary Win32 surface and its app-bar reservation. */
#include "dock.h"
#include "preview.h"
#include "../explorer/icon_set.h"
#include "launch_directory.h"
#include "wallpaper.h"
#ifdef NOVA_SHELL_RING3
#include "../calendar/shell_calendar.h"
#endif
#include <shellapi.h>
#include <nova_uxtheme.h>
#include <string.h>
#include <limits.h>
#include <winsock2.h>
#include "../../../include/nova_shell_dock_geometry.h"
#include "../../../include/nova_shell_glass.h"

#define DOCK_APPBAR (WM_APP + 8)
#define DOCK_ICON 28
#define DOCK_REFRESH_TIMER 1
#define DOCK_ICON_MAX_SCALE 156
#define DOCK_GLASS_KEY NOVA_SHELL_GLASS_KEY
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000
#define ICON_PATH L"C:\\Windows\\Web\\Icons\\Beam\\"

__declspec(dllimport) BOOL WINAPI QueryFullProcessImageNameW(HANDLE, DWORD, LPWSTR, PDWORD);

static const WCHAR dock_class[] = L"NovaExplorerDock";
static const WCHAR tray_class[] = L"NovaExplorerTray";
static const WCHAR tip_class[] = L"NovaExplorerTrayTip";
static const WCHAR settings_application[] = L"C:\\Windows\\System32\\settings.exe";
static const WCHAR calendar_application[] = L"C:\\Windows\\System32\\calendar.exe";

typedef struct {
    LPCWSTR icon;
    LPCWSTR application;
} DockProgram;

static const DockProgram programs[] = {
    {ICON_PATH L"terminal.ico", L"C:\\Windows\\System32\\terminal.exe"},
    {ICON_PATH L"file-explorer.ico", L"C:\\Windows\\System32\\fileexplorer.exe"},
    {ICON_PATH L"notepad.ico", L"C:\\Windows\\System32\\notepad.exe"},
    {ICON_PATH L"settings.ico", settings_application},
    {ICON_PATH L"calendar.ico", calendar_application},
    {ICON_PATH L"web.ico", L"C:\\Programs\\Mozilla Firefox\\core\\firefox.exe"},
    {ICON_PATH L"app-store.ico", L"C:\\Windows\\System32\\appstore.exe"},
};

enum { PROGRAMS = sizeof(programs) / sizeof(programs[0]), ITEMS = PROGRAMS + 2, MAX_TASKS = 8 };

typedef struct {
    HWND window;
    DWORD pid;
    HICON icon;
} DockTask;

typedef struct {
    HWND pinned[PROGRAMS];
    BOOL retained[MAX_TASKS];
    DockTask added[MAX_TASKS];
    unsigned count;
} DockScan;

static HICON icons[PROGRAMS], generic_icon;
static WCHAR dock_icon_set[MAX_PATH];
static HWND g_pinned[PROGRAMS], g_foreground;
static DockTask g_tasks[MAX_TASKS];
static unsigned g_task_count, g_shown_tasks;
static HWND g_dock, g_desktop, g_tray, g_tray_tip;
static BOOL g_fullscreen;
static void (*g_toggle_start)(HWND);
static BOOL g_registered;
static int g_hover = -1;
static int g_hover_screen_x = -1;
static int g_expand_px;
static NovaWmTrayRect g_panel;

typedef enum { TRAY_NONE, TRAY_NETWORK, TRAY_CLOCK } TrayItem;
static TrayItem g_tray_hover;
static WCHAR g_tray_time[16], g_tray_date[16], g_tray_long_date[64], g_tray_network[64];
static BOOL g_tray_connected;
static HFONT g_clock_bold, g_clock_regular;
static HTHEME g_dock_theme;

/* The prefix of the Win32 IP_ADAPTER_ADDRESSES_LH and its unicast entry. */
typedef struct TrayUnicast {
    ULONGLONG alignment;
    struct TrayUnicast *next;
    struct sockaddr *address;
    int address_length;
} TrayUnicast;

typedef struct TrayAdapter {
    ULONGLONG alignment;
    struct TrayAdapter *next;
    char *name;
    TrayUnicast *unicast;
    void *anycast, *multicast, *dns;
    WCHAR *dns_suffix, *description, *friendly_name;
    BYTE physical_address[8];
    ULONG physical_address_length, flags, mtu, type;
    int oper_status;
} TrayAdapter;

typedef ULONG (WINAPI *GetAdaptersAddressesFn)(ULONG, ULONG, PVOID, PVOID, PULONG);
static HMODULE g_iphelper;
static GetAdaptersAddressesFn g_get_adapters;

static BOOL scan_network(WCHAR text[64])
{
    lstrcpyW(text, L"No network adapter");
    if (!g_get_adapters) return FALSE;
    union { ULONGLONG alignment; BYTE bytes[1024]; } initial;
    void *buffer = initial.bytes;
    ULONG size = sizeof(initial);
    ULONG error = g_get_adapters(AF_INET, 0, NULL, buffer, &size);
    if (error == ERROR_BUFFER_OVERFLOW) {
        buffer = HeapAlloc(GetProcessHeap(), 0, size);
        if (!buffer) return FALSE;
        error = g_get_adapters(AF_INET, 0, NULL, buffer, &size);
    }

    BOOL connected = FALSE, link = FALSE;
    if (error == ERROR_SUCCESS) {
        lstrcpyW(text, L"Ethernet: cable unplugged");
        for (const TrayAdapter *adapter = buffer; adapter && !connected; adapter = adapter->next) {
            if (adapter->type == 24 || adapter->oper_status != 1) continue;  /* skip loopback and link down */
            link = TRUE;
            for (const TrayUnicast *ip = adapter->unicast; ip; ip = ip->next) {
                if (!ip->address || ip->address_length < (int)sizeof(struct sockaddr_in) ||
                    ip->address->sa_family != AF_INET) continue;
                const struct sockaddr_in *address = (const struct sockaddr_in *)ip->address;
                if (!address->sin_addr.s_addr) continue;
                WCHAR number[16];
                lstrcpyW(text, L"Ethernet: connected");
                if (InetNtopW(AF_INET, &address->sin_addr, number, 16)) {
                    lstrcatW(text, L" (");
                    lstrcatW(text, number);
                    lstrcatW(text, L")");
                }
                connected = TRUE;
                break;
            }
        }
        if (!connected && link) lstrcpyW(text, L"Ethernet: getting an address...");
    }
    if (buffer != initial.bytes) HeapFree(GetProcessHeap(), 0, buffer);
    return connected;
}

static BOOL refresh_tray(void)
{
    SYSTEMTIME now;
    GetLocalTime(&now);
    WCHAR time[16] = {0}, date[16] = {0}, long_date[64] = {0}, network[64];
    GetTimeFormatW(0x0409, 0, &now, L"h:mm tt", time, 16);
    GetDateFormatW(0x0409, 0, &now, L"MM/dd/yyyy", date, 16);
    GetDateFormatW(0x0409, 0, &now, L"dddd, MMMM d, yyyy", long_date, 64);
    BOOL connected = scan_network(network);
    if (connected == g_tray_connected && !lstrcmpW(time, g_tray_time) && !lstrcmpW(date, g_tray_date) &&
        !lstrcmpW(long_date, g_tray_long_date) && !lstrcmpW(network, g_tray_network)) return FALSE;
    g_tray_connected = connected;
    lstrcpyW(g_tray_time, time);
    lstrcpyW(g_tray_date, date);
    lstrcpyW(g_tray_long_date, long_date);
    lstrcpyW(g_tray_network, network);
    return TRUE;
}

static RECT tray_item(TrayItem item)
{
    if (item == TRAY_NETWORK) return (RECT){6, 8, 46, NOVA_DOCK_HEIGHT - 8};
    return (RECT){50, 6, NOVA_DOCK_TRAY_WIDTH - 6, NOVA_DOCK_HEIGHT - 6};
}

static TrayItem tray_item_at(LPARAM lp)
{
    POINT cursor = {(short)LOWORD(lp), (short)HIWORD(lp)};
    RECT network = tray_item(TRAY_NETWORK), clock = tray_item(TRAY_CLOCK);
    if (PtInRect(&network, cursor)) return TRAY_NETWORK;
    if (PtInRect(&clock, cursor)) return TRAY_CLOCK;
    return TRAY_NONE;
}

static LPCWSTR image_name(LPCWSTR image)
{
    LPCWSTR name = image;
    for (const WCHAR *p = image; *p; ++p)
        if (*p == L'\\' || *p == L'/') name = p + 1;
    return name;
}

static int pinned_program(LPCWSTR image)
{
    LPCWSTR name = image_name(image);
    if (!lstrcmpiW(name, L"netsurf.exe")) name = L"firefox.exe";
    for (int i = 0; i < PROGRAMS; ++i)
        if (!lstrcmpiW(name, image_name(programs[i].application))) return i;
    return -1;
}

static BOOL CALLBACK discover_window(HWND window, LPARAM data)
{
    DockScan *scan = (DockScan *)data;
    DWORD pid;
    if (!GetWindowThreadProcessId(window, &pid) || pid == GetCurrentProcessId() ||
        (!IsWindowVisible(window) && !IsIconic(window)) || GetWindow(window, GW_OWNER)) return TRUE;

    for (unsigned i = 0; i < g_task_count; ++i) {
        if (g_tasks[i].window == window && g_tasks[i].pid == pid) {
            scan->retained[i] = TRUE;
            return TRUE;
        }
    }

    WCHAR image[MAX_PATH];
    DWORD chars = MAX_PATH;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    BOOL known = process && QueryFullProcessImageNameW(process, 0, image, &chars);
    if (process) CloseHandle(process);

    int pinned = known ? pinned_program(image) : -1;
    if (pinned >= 0) {
        if (!scan->pinned[pinned]) scan->pinned[pinned] = window;
    } else if (scan->count < MAX_TASKS) {
        SHFILEINFOW info;
        HICON icon = known && SHGetFileInfoW(image, 0, &info, sizeof(info), SHGFI_ICON) ? info.hIcon : NULL;
        scan->added[scan->count++] = (DockTask){window, pid, icon};
    }
    return TRUE;
}

static BOOL refresh_tasks(void)
{
    DockScan scan = {0};
    if (!EnumWindows(discover_window, (LPARAM)&scan)) {
        for (unsigned i = 0; i < scan.count; ++i)
            if (scan.added[i].icon) DestroyIcon(scan.added[i].icon);
        return FALSE;
    }

    /* Keep windows in discovery order even when the foreground changes. */
    BOOL changed = memcmp(g_pinned, scan.pinned, sizeof(g_pinned)) != 0;
    memcpy(g_pinned, scan.pinned, sizeof(g_pinned));
    unsigned count = 0;
    for (unsigned i = 0; i < g_task_count; ++i) {
        if (scan.retained[i]) g_tasks[count++] = g_tasks[i];
        else {
            if (g_tasks[i].icon) DestroyIcon(g_tasks[i].icon);
            changed = TRUE;
        }
    }
    for (unsigned i = 0; i < scan.count; ++i) {
        if (count < MAX_TASKS) {
            g_tasks[count++] = scan.added[i];
            changed = TRUE;
        } else if (scan.added[i].icon) DestroyIcon(scan.added[i].icon);
    }
    g_task_count = count;
    HWND foreground = GetForegroundWindow();
    if (foreground != g_foreground) {
        g_foreground = foreground;
        changed = TRUE;
    }
    return changed;
}

static HWND item_window(int index)
{
    if (index < 2) return NULL;
    if (index < ITEMS) return g_pinned[index - 2];
    return g_tasks[index - ITEMS].window;
}

static RECT item_rect(int index)
{
    NovaWmTrayRect item = NovaDockItem(g_panel, index, ITEMS);
    int x = item.x - g_panel.x + g_expand_px / 2, y = item.y - g_panel.y;
    return (RECT){x, y, x + item.w, y + item.h};
}

static int item_at(LPARAM lp)
{
    POINT cursor = {(short)LOWORD(lp), (short)HIWORD(lp)};
    for (int i = 0; i < ITEMS + (int)g_shown_tasks; ++i) {
        RECT item = item_rect(i);
        if (PtInRect(&item, cursor)) return i;
    }
    return -1;
}

static int hover_item_at(LPARAM lp)
{
    POINT cursor = {(short)LOWORD(lp), (short)HIWORD(lp)};
    if (cursor.y < 0 || cursor.y >= NOVA_DOCK_HEIGHT) return -1;
    int closest = -1, distance = INT_MAX;
    for (int i = 0; i < ITEMS + (int)g_shown_tasks; ++i) {
        RECT item = item_rect(i);
        int delta = cursor.x - (item.left + item.right) / 2;
        if (delta < 0) delta = -delta;
        if (delta < distance) { distance = delta; closest = i; }
    }
    return closest;
}

static void refresh_dock_theme(HWND window)
{
    if (g_dock_theme) CloseThemeData(g_dock_theme);
    UINT dpi = GetDpiForWindow(window);
    if (!dpi) dpi = 96;
    g_dock_theme = OpenThemeDataForDpi(window, L"WINDOW", dpi);
}

static COLORREF dock_sys_color(int index)
{
    return g_dock_theme ? GetThemeSysColor(g_dock_theme, index) : GetSysColor(index);
}

static int icon_scale(int index)
{
    if (g_hover < 0 || g_hover_screen_x < 0) return 100;
    RECT item = item_rect(index);
    int center = g_panel.x + (item.left + item.right) / 2;
    int distance = g_hover_screen_x - center;
    if (distance < 0) distance = -distance;
    const int radius = 138;
    if (distance >= radius) return 100;
    return 100 + (DOCK_ICON_MAX_SCALE - 100) * (radius - distance) * (radius - distance) /
                 (radius * radius);
}

static int dock_expansion(NovaWmTrayRect base, int count)
{
    if (g_hover < 0 || g_hover_screen_x < 0) return 0;
    int extra = 0;
    for (int i = 0; i < count; ++i) {
        NovaWmTrayRect item = NovaDockItem(base, i, ITEMS);
        int delta = g_hover_screen_x - (item.x + item.w / 2);
        if (delta < 0) delta = -delta;
        const int radius = 138;
        int scale = delta >= radius ? 100 :
            100 + (DOCK_ICON_MAX_SCALE - 100) * (radius - delta) * (radius - delta) /
                  (radius * radius);
        int width = DOCK_ICON * scale / 100;
        if (width > DOCK_ICON) extra += width - DOCK_ICON;
    }
    /* Expand the panel around the centered icon row while keeping gaps clear. */
    extra = extra * 3 / 4;
    return extra > 96 ? 96 : extra;
}

static void glyph(HDC dc, RECT item, BOOL start, int scale,
                  COLORREF accent, COLORREF text)
{
    int side = (start ? 22 : 20) * scale / 100;
    int x = (item.left + item.right - side) / 2, y = item.bottom - side - 3;
    COLORREF color = start ? accent : text;
    HPEN pen = CreatePen(PS_SOLID, start ? 1 : 2, color);
    HBRUSH fill = start ? CreateSolidBrush(color) : NULL;
    if (pen && (!start || fill)) {
        HGDIOBJ old_pen = SelectObject(dc, pen);
        HGDIOBJ old_brush = SelectObject(dc, start ? (HGDIOBJ)fill : GetStockObject(NULL_BRUSH));
        if (start) {
            static const POINT points[] = {{50,4},{60,40},{96,50},{60,60},{50,96},{40,60},{4,50},{40,40}};
            POINT star[sizeof(points) / sizeof(points[0])];
            for (unsigned i = 0; i < sizeof(star) / sizeof(star[0]); ++i)
                star[i] = (POINT){x + points[i].x * side / 100, y + points[i].y * side / 100};
            Polygon(dc, star, sizeof(star) / sizeof(star[0]));
        } else {
            Ellipse(dc, x + 18 * side / 100, y + 18 * side / 100,
                    x + 70 * side / 100, y + 70 * side / 100);
            MoveToEx(dc, x + 62 * side / 100, y + 62 * side / 100, NULL);
            LineTo(dc, x + 84 * side / 100, y + 84 * side / 100);
        }
        SelectObject(dc, old_brush);
        SelectObject(dc, old_pen);
    }
    if (fill) DeleteObject(fill);
    if (pen) DeleteObject(pen);
}

static void paint(HWND window)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(window, &ps);
    if (!dc) return;
    RECT client;
    GetClientRect(window, &client);
    if (!g_dock_theme) refresh_dock_theme(window);
    COLORREF accent_color = dock_sys_color(COLOR_HIGHLIGHT);
    COLORREF text_color = dock_sys_color(COLOR_WINDOWTEXT);
    COLORREF muted_color = dock_sys_color(COLOR_GRAYTEXT);
    COLORREF line_color = dock_sys_color(COLOR_3DSHADOW);
    HBRUSH background = CreateSolidBrush(DOCK_GLASS_KEY);
    HBRUSH hover = CreateSolidBrush(DOCK_GLASS_KEY);
    HBRUSH running = CreateSolidBrush(muted_color);
    HBRUSH focused = CreateSolidBrush(accent_color);
    if (background) {
        FillRect(dc, &client, background);
        DeleteObject(background);
    }
    for (int i = 0; i < ITEMS + (int)g_shown_tasks; ++i) {
        RECT item = item_rect(i);
        if (i == g_hover && hover) FillRect(dc, &item, hover);
        int scale = icon_scale(i);
        if (i < 2) glyph(dc, item, i == 0, scale, accent_color, text_color);
        else {
            HICON icon = i < ITEMS ? icons[i - 2] : g_tasks[i - ITEMS].icon;
            if (!icon) icon = generic_icon;
            int side = DOCK_ICON * scale / 100;
            if (icon) DrawIconEx(dc, (item.left + item.right - side) / 2,
                                 item.bottom - side - 2, icon, side, side, 0, NULL, DI_NORMAL);
            HWND window = item_window(i);
            if (window) {
                BOOL active = window == g_foreground;
                int width = active ? 14 : 5, x = (item.left + item.right - width) / 2;
                RECT dot = {x, item.bottom + 1, x + width, item.bottom + 4};
                HBRUSH brush = active ? focused : running;
                if (brush) FillRect(dc, &dot, brush);
            }
        }
        if (i == ITEMS - 1 && g_shown_tasks) {
            int x = item.right + NOVA_DOCK_GAP / 2 + 6;
            RECT separator = {x, 14, x + 1, NOVA_DOCK_HEIGHT - 14};
            HBRUSH line = CreateSolidBrush(line_color);
            if (line) {
                FillRect(dc, &separator, line);
                DeleteObject(line);
            }
        }
    }
    if (focused) DeleteObject(focused);
    if (running) DeleteObject(running);
    if (hover) DeleteObject(hover);
    EndPaint(window, &ps);
}

static void launch_program(LPCWSTR application)
{
    SHELLEXECUTEINFOW request = {.cbSize = sizeof(request), .hwnd = g_dock,
                                 .lpVerb = L"open", .lpFile = application, .nShow = SW_SHOWNORMAL};
    WCHAR directory[MAX_PATH];
    ExplorerSetLaunchDirectory(&request, directory);
    ShellExecuteExW(&request);
}

static void toggle_calendar(void)
{
#ifdef NOVA_SHELL_RING3
    NovaShellCalendarToggle(g_tray);
#else
    launch_program(calendar_application);
#endif
}

static void launch(int index)
{
    if (index < 2) {
        if (index >= 0 && g_toggle_start) g_toggle_start(g_desktop);
        return;
    }
    if (index - 2 == 4) {
        toggle_calendar();
        return;
    }
    HWND window = item_window(index);
    if (window && (IsWindowVisible(window) || IsIconic(window))) {
        if (window == GetForegroundWindow() && !IsIconic(window))
            ShowWindowAsync(window, SW_MINIMIZE);
        else
            SetForegroundWindow(window);
        return;
    }
    if (index >= ITEMS) return;

    launch_program(programs[index - 2].application);
}

static void solid_fill(HDC dc, const RECT *rect, COLORREF color)
{
    HBRUSH brush = CreateSolidBrush(color);
    if (brush) {
        FillRect(dc, rect, brush);
        DeleteObject(brush);
    }
}

static void draw_network(HDC dc, RECT item)
{
    int x = (item.left + item.right - 20) / 2, y = (item.top + item.bottom - 20) / 2;
    COLORREF color = g_tray_connected ? dock_sys_color(COLOR_WINDOWTEXT) : dock_sys_color(COLOR_GRAYTEXT);
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    if (!pen) return;
    HGDIOBJ old_pen = SelectObject(dc, pen), old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Ellipse(dc, x + 3, y + 3, x + 17, y + 17);
    Ellipse(dc, x + 7, y + 3, x + 13, y + 17);
    MoveToEx(dc, x + 3, y + 10, NULL);
    LineTo(dc, x + 17, y + 10);
    if (!g_tray_connected) {
        MoveToEx(dc, x + 3, y + 17, NULL);
        LineTo(dc, x + 17, y + 3);
    }
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(pen);
}

static void paint_tray(HWND window)
{
    PAINTSTRUCT paint;
    HDC dc = BeginPaint(window, &paint);
    if (!dc) return;
    RECT client;
    GetClientRect(window, &client);
    solid_fill(dc, &client, DOCK_GLASS_KEY);
    if (g_tray_hover != TRAY_NONE) {
        RECT hover = tray_item(g_tray_hover);
        solid_fill(dc, &hover, DOCK_GLASS_KEY);
    }
    draw_network(dc, tray_item(TRAY_NETWORK));
    RECT clock = tray_item(TRAY_CLOCK);
    RECT time = {clock.left, clock.top + 5, clock.right - 10, clock.top + 24};
    RECT date = {clock.left, clock.top + 23, clock.right - 10, clock.bottom};
    SetBkMode(dc, TRANSPARENT);
    /* Imported styles can expose a saturated system window text color.
     * The tray is dark glass; keep the clock neutral and high contrast. */
    SetTextColor(dc, RGB(242, 242, 242));
    HGDIOBJ old = g_clock_bold ? SelectObject(dc, g_clock_bold) : NULL;
    DrawTextW(dc, g_tray_time, -1, &time, DT_RIGHT | DT_SINGLELINE | DT_NOPREFIX);
    if (old) SelectObject(dc, old);
    SetTextColor(dc, RGB(184, 184, 184));
    old = g_clock_regular ? SelectObject(dc, g_clock_regular) : NULL;
    DrawTextW(dc, g_tray_date, -1, &date, DT_RIGHT | DT_SINGLELINE | DT_NOPREFIX);
    if (old) SelectObject(dc, old);
    EndPaint(window, &paint);
}

static LPCWSTR tray_tip_text(void)
{
    return g_tray_hover == TRAY_CLOCK ? g_tray_long_date : g_tray_network;
}

static void update_tray_tip(void)
{
    if (!g_tray_tip) return;
    if (g_tray_hover == TRAY_NONE || !IsWindowVisible(g_tray)) {
        ShowWindow(g_tray_tip, SW_HIDE);
        return;
    }
    LPCWSTR text = tray_tip_text();
    SIZE measured = {0};
    HDC dc = GetDC(g_tray);
    if (dc) {
        GetTextExtentPoint32W(dc, text, lstrlenW(text), &measured);
        ReleaseDC(g_tray, dc);
    }
    MONITORINFO primary = {.cbSize = sizeof(primary)};
    if (!GetMonitorInfoW(MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY), &primary)) return;
    RECT tray, item = tray_item(g_tray_hover);
    if (!GetWindowRect(g_tray, &tray)) return;
    int width = measured.cx + 20, height = 28;
    int x = tray.left + (item.left + item.right - width) / 2;
    if (x < primary.rcMonitor.left + 4) x = primary.rcMonitor.left + 4;
    if (x + width > primary.rcMonitor.right - 4) x = primary.rcMonitor.right - width - 4;
    SetWindowPos(g_tray_tip, HWND_TOPMOST, x, tray.top - 8 - height, width, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_tray_tip, NULL, FALSE);
}

static LRESULT CALLBACK TrayTipProc(HWND window, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(window, &paint);
        if (dc) {
            RECT client;
            GetClientRect(window, &client);
            solid_fill(dc, &client, RGB(43, 43, 43));
            InflateRect(&client, -10, 0);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(242, 242, 242));
            DrawTextW(dc, tray_tip_text(), -1, &client,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            EndPaint(window, &paint);
        }
        return 0;
    }
    return DefWindowProcW(window, msg, wp, lp);
}

static LRESULT CALLBACK TrayProc(HWND window, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT:
        paint_tray(window);
        return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT tracking = {sizeof(tracking), TME_LEAVE, window, 0};
        TrackMouseEvent(&tracking);
        TrayItem item = tray_item_at(lp);
        if (g_tray_hover == item) return 0;
        g_tray_hover = item;
        break;
    }
    case WM_MOUSELEAVE:
        g_tray_hover = TRAY_NONE;
        break;
    case WM_LBUTTONUP: {
        TrayItem item = tray_item_at(lp);
        g_tray_hover = TRAY_NONE;
        if (item == TRAY_CLOCK) toggle_calendar();
        if (item == TRAY_NETWORK) {
            SHELLEXECUTEINFOW request = {.cbSize = sizeof(request), .hwnd = window, .lpVerb = L"open",
                                         .lpFile = L"ms-settings:network-tray",
                                         .nShow = SW_SHOWNORMAL};
            ShellExecuteExW(&request);
        }
        break;
    }
    default:
        return DefWindowProcW(window, msg, wp, lp);
    }
    InvalidateRect(window, NULL, FALSE);
    update_tray_tip();
    return 0;
}

static void create_tray(HINSTANCE instance)
{
    if (g_tray) return;
    static ATOM tray_atom, tip_atom;
    WNDCLASSW cls = {.hInstance = instance, .hCursor = LoadCursorA(NULL, IDC_ARROW)};
    if (!tray_atom) {
        cls.lpfnWndProc = TrayProc;
        cls.lpszClassName = tray_class;
        tray_atom = RegisterClassW(&cls);
    }
    if (!tray_atom) return;
    DWORD style = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE;
    g_tray = CreateWindowExW(style, tray_class, L"System Tray", WS_POPUP, 0, 0, 1, 1,
                             g_dock, NULL, instance, NULL);
    if (!g_tray) return;

    if (!tip_atom) {
        cls.lpfnWndProc = TrayTipProc;
        cls.lpszClassName = tip_class;
        tip_atom = RegisterClassW(&cls);
    }
    if (tip_atom)
        g_tray_tip = CreateWindowExW(style, tip_class, L"", WS_POPUP, 0, 0, 1, 1,
                                     g_tray, NULL, instance, NULL);
    g_clock_bold = CreateFontW(-13, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Inter");
    g_clock_regular = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Inter");
    g_iphelper = LoadLibraryW(L"C:\\Windows\\System32\\iphlpapi.dll");
    if (g_iphelper)
        g_get_adapters = (GetAdaptersAddressesFn)GetProcAddress(g_iphelper, "GetAdaptersAddresses");
    refresh_tray();
}

static BOOL place(HWND window, BOOL update_appbar)
{
    HMONITOR monitor = MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info = {.cbSize = sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) return FALSE;
    RECT area = info.rcMonitor;
    int width = area.right - area.left, height = area.bottom - area.top;
    int tray_x = width - NOVA_DOCK_TRAY_WIDTH - NOVA_DOCK_SCREEN_MARGIN;
    unsigned tasks = g_task_count;
    NovaWmTrayRect base = NovaDockPanel(width, height, ITEMS + (int)tasks, tasks != 0);
    int expansion = dock_expansion(base, ITEMS + (int)tasks);
    NovaWmTrayRect panel = {base.x - expansion / 2, base.y, base.w + expansion, base.h};
    int panel_limit = g_tray ? tray_x - NOVA_DOCK_SCREEN_MARGIN : width;
    while (tasks && (panel.x + panel.w > panel_limit || panel.x < NOVA_DOCK_SCREEN_MARGIN)) {
        --tasks;
        base = NovaDockPanel(width, height, ITEMS + (int)tasks, tasks != 0);
        expansion = dock_expansion(base, ITEMS + (int)tasks);
        panel = (NovaWmTrayRect){base.x - expansion / 2, base.y, base.w + expansion, base.h};
    }
    if (panel.x < NOVA_DOCK_SCREEN_MARGIN) {
        int shift = NOVA_DOCK_SCREEN_MARGIN - panel.x;
        panel.x += shift;
        base.x += shift;
    }
    if (panel.x + panel.w > panel_limit) {
        int shift = panel.x + panel.w - panel_limit;
        panel.x -= shift;
        base.x -= shift;
    }
    if (panel.x < 0 || panel.x + panel.w > width || panel.y < NOVA_DOCK_WORK_GAP) return FALSE;
    g_shown_tasks = tasks;
    if (g_hover >= ITEMS + (int)tasks) g_hover = -1;

    APPBARDATA bar = {sizeof(bar), window, DOCK_APPBAR, ABE_BOTTOM, area, 0};
    if (update_appbar) {
        bar.rc.top = bar.rc.bottom - (NOVA_DOCK_HEIGHT + NOVA_DOCK_SCREEN_MARGIN + NOVA_DOCK_WORK_GAP);
        if (!SHAppBarMessage(ABM_QUERYPOS, &bar) || !SHAppBarMessage(ABM_SETPOS, &bar)) return FALSE;
    }
    panel.x += area.left;
    base.x += area.left;
    panel.y = update_appbar ? bar.rc.top + NOVA_DOCK_WORK_GAP : g_panel.y;
    g_expand_px = expansion;
    g_panel = panel;
    if (g_fullscreen) return TRUE;
    if (!SetWindowPos(window, HWND_TOPMOST, panel.x, panel.y, panel.w, panel.h,
                      SWP_NOACTIVATE | SWP_SHOWWINDOW)) return FALSE;
    if (g_tray) {
        g_tray_hover = TRAY_NONE;
        update_tray_tip();
        if (panel.x + panel.w > area.left + panel_limit)
            ShowWindow(g_tray, SW_HIDE);
        else {
            SetWindowPos(g_tray, HWND_TOPMOST, area.left + tray_x, panel.y, NOVA_DOCK_TRAY_WIDTH, NOVA_DOCK_HEIGHT,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW);
            InvalidateRect(g_tray, NULL, FALSE);
        }
    }
    return TRUE;
}

static LRESULT CALLBACK DockProc(HWND window, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT:
        paint(window);
        return 0;
    case WM_THEMECHANGED:
        refresh_dock_theme(window);
        InvalidateRect(window, NULL, FALSE);
        return 0;
    case WM_TIMER:
        if (wp == DOCK_REFRESH_TIMER) {
            unsigned previous = g_task_count;
            if (refresh_tasks()) {
                if (previous != g_task_count && !place(window, TRUE)) ExplorerDockRelease();
                else InvalidateRect(window, NULL, FALSE);
            }
            if (g_tray && refresh_tray()) {
                InvalidateRect(g_tray, NULL, FALSE);
                update_tray_tip();
            }
            return 0;
        }
        break;
    case WM_DISPLAYCHANGE:
    case DOCK_APPBAR:
        if (msg == DOCK_APPBAR && wp == ABN_FULLSCREENAPP && g_fullscreen != (lp != 0)) {
            g_fullscreen = lp != 0;
            if (g_fullscreen) {
                g_hover = -1;
                g_hover_screen_x = -1;
                g_tray_hover = TRAY_NONE;
                update_tray_tip();
                if (g_tray) ShowWindow(g_tray, SW_HIDE);
                ShowWindow(window, SW_HIDE);
            } else if (!place(window, TRUE)) {
                ExplorerDockRelease();
            }
        } else if (msg == WM_DISPLAYCHANGE || wp == ABN_POSCHANGED) {
            if (!place(window, TRUE)) ExplorerDockRelease();
        }
        return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT tracking = {sizeof(tracking), TME_LEAVE, window, 0};
        TrackMouseEvent(&tracking);
        int item = hover_item_at(lp);
        POINT pointer = {(short)LOWORD(lp), (short)HIWORD(lp)};
        ClientToScreen(window, &pointer);
        if (g_hover != item || (item >= 0 && g_hover_screen_x != pointer.x)) {
            g_hover = item;
            g_hover_screen_x = item >= 0 ? pointer.x : -1;
            if (!place(window, FALSE)) ExplorerDockRelease();
            InvalidateRect(window, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_hover = -1;
        g_hover_screen_x = -1;
        if (!place(window, FALSE)) ExplorerDockRelease();
        InvalidateRect(window, NULL, FALSE);
        return 0;
    case WM_LBUTTONUP:
        launch(item_at(lp));
        return 0;
    case WM_DESTROY: {
        KillTimer(window, DOCK_REFRESH_TIMER);
        APPBARDATA bar = {sizeof(bar), window, DOCK_APPBAR, ABE_BOTTOM, {0}, 0};
        SHAppBarMessage(ABM_REMOVE, &bar);
        if (g_dock == window) {
            g_dock = NULL;
            g_fullscreen = FALSE;
        }
        return 0;
    }
    }
    return DefWindowProcW(window, msg, wp, lp);
}

static void clear_dock_icons(void)
{
    if (generic_icon) DestroyIcon(generic_icon);
    generic_icon = NULL;
    for (unsigned i = 0; i < PROGRAMS; ++i) {
        if (icons[i]) DestroyIcon(icons[i]);
        icons[i] = NULL;
    }
}

static void load_dock_icons(void)
{
    clear_dock_icons();
    for (unsigned i = 0; i < PROGRAMS; ++i)
        icons[i] = ShellIconSetStock(dock_icon_set, programs[i].icon, DOCK_ICON);
    generic_icon = ShellIconSetStock(dock_icon_set, ICON_PATH L"file.ico", DOCK_ICON);
}

void ExplorerDockRefresh(HWND desktop, void (*toggle_start)(HWND))
{
    g_desktop = desktop;
    g_toggle_start = toggle_start;
    if (!IsWindowVisible(desktop) || !ExplorerPreviewEnabled(L"ExplorerDockPreview")) {
        ExplorerDockRelease();
        return;
    }
    BOOL changed = ShellIconSetTrack(dock_icon_set);
    HINSTANCE instance = GetModuleHandleW(NULL);
    if (g_dock) {
        if (changed) {
            load_dock_icons();
            InvalidateRect(g_dock, NULL, FALSE);
        }
        create_tray(instance);
        if (!place(g_dock, TRUE)) ExplorerDockRelease();
        return;
    }
    WNDCLASSW cls = {
        .lpfnWndProc = DockProc, .hInstance = instance, .lpszClassName = dock_class,
        .hCursor = LoadCursorA(NULL, IDC_ARROW),
    };
    if (!g_registered) {
        if (!RegisterClassW(&cls)) return;
        g_registered = TRUE;
    }
    load_dock_icons();
    refresh_tasks();
    g_dock = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                            dock_class, L"Dock", WS_POPUP, 0, 0, 1, 1, NULL, NULL, instance, NULL);
    if (g_dock) {
        APPBARDATA bar = {sizeof(bar), g_dock, DOCK_APPBAR, ABE_BOTTOM, {0}, 0};
        if (SHAppBarMessage(ABM_NEW, &bar)) {
            create_tray(instance);
            if (place(g_dock, TRUE)) {
                SetTimer(g_dock, DOCK_REFRESH_TIMER, 500, NULL);
                return;
            }
        }
    }
    ExplorerDockRelease();
}

void ExplorerDockRelease(void)
{
    if (g_tray_tip) DestroyWindow(g_tray_tip);
    if (g_tray) DestroyWindow(g_tray);
    g_tray_tip = g_tray = NULL;
    g_tray_hover = TRAY_NONE;
    if (g_dock_theme) CloseThemeData(g_dock_theme);
    g_dock_theme = NULL;
    if (g_clock_bold) DeleteObject(g_clock_bold);
    g_clock_bold = NULL;
    if (g_iphelper) FreeLibrary(g_iphelper);
    g_iphelper = NULL;
    g_get_adapters = NULL;
    if (g_dock) DestroyWindow(g_dock);
    g_hover = -1;
    g_hover_screen_x = -1;
    g_expand_px = 0;
    for (unsigned i = 0; i < g_task_count; ++i)
        if (g_tasks[i].icon) DestroyIcon(g_tasks[i].icon);
    g_task_count = g_shown_tasks = 0;
    memset(g_pinned, 0, sizeof(g_pinned));
    g_foreground = NULL;
    clear_dock_icons();
}
