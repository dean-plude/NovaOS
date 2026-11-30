/* Explorer's dock owns an ordinary Win32 surface and its app-bar reservation. */
#include "dock.h"
#include <shellapi.h>
#include "../../../include/nova_shell_dock_geometry.h"

#define DOCK_APPBAR (WM_APP + 8)
#define DOCK_ICON 28
#define ICON_PATH L"C:\\Windows\\Web\\Icons\\Beam\\"

static const WCHAR dock_class[] = L"NovaExplorerDock";

typedef struct {
    LPCWSTR icon;
    LPCWSTR application;
} DockProgram;

static const DockProgram programs[] = {
    {ICON_PATH L"terminal.ico", L"C:\\Windows\\System32\\terminal.exe"},
    {ICON_PATH L"file-explorer.ico", L"C:\\Windows\\System32\\fileexplorer.exe"},
    {ICON_PATH L"notepad.ico", L"C:\\Windows\\System32\\notepad.exe"},
    {ICON_PATH L"settings.ico", L"C:\\Windows\\System32\\settings.exe"},
    {ICON_PATH L"calendar.ico", L"C:\\Windows\\System32\\calendar.exe"},
    {ICON_PATH L"web.ico", L"C:\\Programs\\Mozilla Firefox\\core\\firefox.exe"},
    {ICON_PATH L"app-store.ico", L"C:\\Windows\\System32\\store.exe"},
};

enum { PROGRAMS = sizeof(programs) / sizeof(programs[0]), ITEMS = PROGRAMS + 2 };
static HICON icons[PROGRAMS];
static HWND g_dock, g_desktop;
static void (*g_toggle_start)(HWND);
static BOOL g_registered;
static int g_hover = -1;
static NovaWmTrayRect g_panel;

static BOOL enabled(void)
{
    DWORD value, bytes = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\NovaOS\\Personalization",
                        L"ExplorerDockPreview", RRF_RT_REG_DWORD, NULL, &value, &bytes)
           == ERROR_SUCCESS && value == 1;
}

static RECT item_rect(int index)
{
    NovaWmTrayRect item = NovaDockItem(g_panel, index, ITEMS);
    int x = item.x - g_panel.x, y = item.y - g_panel.y;
    return (RECT){x, y, x + item.w, y + item.h};
}

static int item_at(LPARAM lp)
{
    POINT cursor = {(short)LOWORD(lp), (short)HIWORD(lp)};
    for (int i = 0; i < ITEMS; ++i) {
        RECT item = item_rect(i);
        if (PtInRect(&item, cursor)) return i;
    }
    return -1;
}

static void glyph(HDC dc, RECT item, BOOL start)
{
    int side = start ? 22 : 20;
    int x = (item.left + item.right - side) / 2, y = (item.top + item.bottom - side) / 2;
    COLORREF color = start ? RGB(0x4C, 0xC2, 0xFF) : RGB(0xF3, 0xF3, 0xF5);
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
    HBRUSH background = CreateSolidBrush(RGB(19, 25, 42));
    HBRUSH hover = CreateSolidBrush(RGB(55, 60, 74));
    if (background) {
        FillRect(dc, &client, background);
        DeleteObject(background);
    }
    for (int i = 0; i < ITEMS; ++i) {
        RECT item = item_rect(i);
        if (i == g_hover && hover) FillRect(dc, &item, hover);
        if (i < 2) glyph(dc, item, i == 0);
        else if (icons[i - 2])
            DrawIconEx(dc, (item.left + item.right - DOCK_ICON) / 2,
                       (item.top + item.bottom - DOCK_ICON) / 2, icons[i - 2],
                       DOCK_ICON, DOCK_ICON, 0, NULL, DI_NORMAL);
    }
    if (hover) DeleteObject(hover);
    EndPaint(window, &ps);
}

static void launch(int index)
{
    if (index < 2) {
        if (index >= 0 && g_toggle_start) g_toggle_start(g_desktop);
        return;
    }
    LPCWSTR application = programs[index - 2].application;
    if (GetFileAttributesW(application) == INVALID_FILE_ATTRIBUTES) return;
    STARTUPINFOW startup = {.cb = sizeof(startup)};
    PROCESS_INFORMATION process;
    if (CreateProcessW(application, NULL, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
}

static BOOL place(HWND window)
{
    HMONITOR monitor = MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info = {.cbSize = sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) return FALSE;
    RECT area = info.rcMonitor;
    int width = area.right - area.left, height = area.bottom - area.top;
    NovaWmTrayRect panel = NovaDockPanel(width, height, ITEMS, FALSE);
    if (panel.x + panel.w > width || panel.y < NOVA_DOCK_WORK_GAP) return FALSE;

    APPBARDATA bar = {sizeof(bar), window, DOCK_APPBAR, ABE_BOTTOM, area, 0};
    bar.rc.top = bar.rc.bottom - (NOVA_DOCK_HEIGHT + NOVA_DOCK_SCREEN_MARGIN + NOVA_DOCK_WORK_GAP);
    if (!SHAppBarMessage(ABM_QUERYPOS, &bar) || !SHAppBarMessage(ABM_SETPOS, &bar)) return FALSE;
    panel.x += area.left;
    panel.y = bar.rc.top + NOVA_DOCK_WORK_GAP;
    g_panel = panel;
    return SetWindowPos(window, HWND_TOPMOST, panel.x, panel.y, panel.w, panel.h,
                        SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static LRESULT CALLBACK DockProc(HWND window, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT:
        paint(window);
        return 0;
    case WM_DISPLAYCHANGE:
    case DOCK_APPBAR:
        if (msg == WM_DISPLAYCHANGE || wp == ABN_POSCHANGED)
            if (!place(window)) ExplorerDockRelease();
        return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT tracking = {sizeof(tracking), TME_LEAVE, window, 0};
        TrackMouseEvent(&tracking);
        int item = item_at(lp);
        if (g_hover != item) {
            g_hover = item;
            InvalidateRect(window, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_hover = -1;
        InvalidateRect(window, NULL, FALSE);
        return 0;
    case WM_LBUTTONUP:
        launch(item_at(lp));
        return 0;
    case WM_DESTROY: {
        APPBARDATA bar = {sizeof(bar), window, DOCK_APPBAR, ABE_BOTTOM, {0}, 0};
        SHAppBarMessage(ABM_REMOVE, &bar);
        if (g_dock == window) g_dock = NULL;
        return 0;
    }
    default:
        return DefWindowProcW(window, msg, wp, lp);
    }
}

void ExplorerDockRefresh(HWND desktop, void (*toggle_start)(HWND))
{
    g_desktop = desktop;
    g_toggle_start = toggle_start;
    if (!IsWindowVisible(desktop) || !enabled()) {
        ExplorerDockRelease();
        return;
    }
    if (g_dock) {
        if (!place(g_dock)) ExplorerDockRelease();
        return;
    }
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW cls = {
        .lpfnWndProc = DockProc, .hInstance = instance, .lpszClassName = dock_class,
        .hCursor = LoadCursorA(NULL, IDC_ARROW),
    };
    if (!g_registered) {
        if (!RegisterClassW(&cls)) return;
        g_registered = TRUE;
    }
    for (unsigned i = 0; i < PROGRAMS; ++i)
        icons[i] = LoadImageW(NULL, programs[i].icon, IMAGE_ICON, DOCK_ICON, DOCK_ICON, LR_LOADFROMFILE);
    g_dock = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                            dock_class, L"Dock", WS_POPUP, 0, 0, 1, 1, NULL, NULL, instance, NULL);
    if (g_dock) {
        APPBARDATA bar = {sizeof(bar), g_dock, DOCK_APPBAR, ABE_BOTTOM, {0}, 0};
        if (SHAppBarMessage(ABM_NEW, &bar) && place(g_dock)) return;
    }
    ExplorerDockRelease();
}

void ExplorerDockRelease(void)
{
    if (g_dock) DestroyWindow(g_dock);
    g_hover = -1;
    for (unsigned i = 0; i < PROGRAMS; ++i) {
        if (icons[i]) DestroyIcon(icons[i]);
        icons[i] = NULL;
    }
}
