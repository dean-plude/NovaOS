/* Explorer-owned Start preview. The compositor sees an ordinary popup HWND. */
#include "start.h"

#define START_WIDTH 640
#define START_HEIGHT 620
#define START_PADDING 28
#define START_QUERY_CAPACITY 48
#define START_HOTKEY 1
#define START_PINNED_COUNT 7
#define ICON_DIR L"C:\\Windows\\Web\\Icons\\Beam\\"
#define SYSTEM_DIR L"C:\\Windows\\System32\\"

typedef struct {
    const WCHAR *name, *executable, *icon;
} StartApp;

static const StartApp apps[] = {
    {L"Terminal", SYSTEM_DIR L"terminal.exe", ICON_DIR L"terminal.ico"},
    {L"Files", SYSTEM_DIR L"fileexplorer.exe", ICON_DIR L"file-explorer.ico"},
    {L"Notepad", SYSTEM_DIR L"notepad.exe", ICON_DIR L"notepad.ico"},
    {L"Settings", SYSTEM_DIR L"settings.exe", ICON_DIR L"settings.ico"},
    {L"Calendar", SYSTEM_DIR L"calendar.exe", ICON_DIR L"calendar.ico"},
    {L"Firefox", L"C:\\Programs\\Mozilla Firefox\\core\\firefox.exe", ICON_DIR L"web.ico"},
    {L"Store", SYSTEM_DIR L"appstore.exe", ICON_DIR L"app-store.ico"},
    {L"Photos", SYSTEM_DIR L"photos.exe", ICON_DIR L"photos.ico"},
};
#define APP_COUNT (sizeof(apps) / sizeof(apps[0]))

static const WCHAR start_class[] = L"NovaExplorerStart";
static HWND popup;
static BOOL hotkey_registered;
static ATOM window_class_atom;
static HICON icons[APP_COUNT];
static BOOL installed[APP_COUNT];
static WCHAR query[START_QUERY_CAPACITY];
static unsigned query_length, selected;

static BOOL preview_enabled(HWND desktop)
{
    DWORD enabled = 0, bytes = sizeof(enabled);
    return IsWindowVisible(desktop) &&
           RegGetValueW(HKEY_CURRENT_USER, L"Software\\NovaOS\\Personalization", L"ExplorerStartPreview",
                        RRF_RT_REG_DWORD, NULL, &enabled, &bytes) == ERROR_SUCCESS && enabled == 1;
}

static unsigned search_results(unsigned results[APP_COUNT])
{
    unsigned count = 0;
    for (unsigned i = 0; i < APP_COUNT; ++i) {
        const WCHAR *name = apps[i].name;
        int length = lstrlenW(name);
        if (!installed[i] || (unsigned)length < query_length) continue;
        for (unsigned p = 0; p <= (unsigned)length - query_length; ++p) {
            if (CompareStringOrdinal(name + p, (int)query_length, query,
                                     (int)query_length, TRUE) == CSTR_EQUAL) {
                results[count++] = i;
                break;
            }
        }
    }
    return count;
}

static void launch_app(HWND hwnd, unsigned app)
{
    if (app >= APP_COUNT || !installed[app]) return;
    STARTUPINFOW startup = {.cb = sizeof(startup)};
    PROCESS_INFORMATION process = {0};
    if (CreateProcessW(apps[app].executable, NULL, NULL, NULL, FALSE, 0, NULL, NULL,
                       &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        ShowWindow(hwnd, SW_HIDE);
    }
}

static void fill(HDC dc, RECT rect, COLORREF color)
{
    HBRUSH brush = CreateSolidBrush(color);
    if (!brush) return;
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

static void paint_start(HWND hwnd)
{
    PAINTSTRUCT paint;
    HDC dc = BeginPaint(hwnd, &paint);
    if (!dc) return;
    RECT client;
    if (!GetClientRect(hwnd, &client)) {
        EndPaint(hwnd, &paint);
        return;
    }
    fill(dc, client, RGB(19, 25, 42));
    int body_width = client.right - 2 * START_PADDING;
    RECT search = {START_PADDING, 22, client.right - START_PADDING, 60};
    fill(dc, search, RGB(22, 22, 26));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(243, 243, 245));
    RECT field = {search.left + 36, search.top, search.right - 8, search.bottom};
    DrawTextW(dc, query_length ? query : L"Type to search apps, programs, settings and files", -1,
              &field, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);

    if (!query_length) {
        TextOutW(dc, START_PADDING, 82, L"Pinned", 6);
        int column = body_width / START_PINNED_COUNT;
        for (unsigned i = 0; i < START_PINNED_COUNT; ++i) {
            int x = START_PADDING + (int)i * column;
            if (icons[i]) DrawIconEx(dc, x + (column - 44) / 2, 112, icons[i], 44, 44, 0, NULL, DI_NORMAL);
            RECT label = {x, 163, x + column, 184};
            SetTextColor(dc, installed[i] ? RGB(243, 243, 245) : RGB(176, 176, 184));
            DrawTextW(dc, apps[i].name, -1, &label, DT_SINGLELINE | DT_CENTER | DT_END_ELLIPSIS);
        }
    } else {
        unsigned results[APP_COUNT];
        unsigned count = search_results(results);
        SetTextColor(dc, RGB(243, 243, 245));
        if (!count) TextOutW(dc, START_PADDING, 82, L"No results", 10);
        else TextOutW(dc, START_PADDING, 82, L"Best matches", 12);
        for (unsigned i = 0; i < count; ++i) {
            int y = 108 + (int)i * 48;
            if (y + 46 > client.bottom) break;
            RECT row = {START_PADDING - 8, y, client.right - START_PADDING + 8, y + 46};
            if (i == selected) fill(dc, row, RGB(64, 64, 72));
            unsigned app = results[i];
            if (icons[app]) DrawIconEx(dc, START_PADDING, y + 7, icons[app], 32, 32, 0, NULL, DI_NORMAL);
            TextOutW(dc, START_PADDING + 44, y + 6, apps[app].name, lstrlenW(apps[app].name));
        }
    }
    EndPaint(hwnd, &paint);
}

static LRESULT CALLBACK StartWindowProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    switch (message) {
    case WM_PAINT:
        paint_start(hwnd);
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && IsWindowVisible(hwnd)) ShowWindow(hwnd, SW_HIDE);
        return 0;
    case WM_NCDESTROY:
        if (popup == hwnd) popup = NULL;
        break;
    case WM_KEYDOWN: {
        unsigned results[APP_COUNT];
        unsigned count = query_length ? search_results(results) : 0;
        if (wp == VK_ESCAPE) {
            if (!query_length) ShowWindow(hwnd, SW_HIDE);
            else {
                query[0] = 0;
                query_length = 0;
                selected = 0;
            }
        } else if (wp == VK_RETURN && selected < count) {
            launch_app(hwnd, results[selected]);
        } else if (wp == VK_UP && selected) {
            --selected;
        } else if (wp == VK_DOWN && selected + 1 < count) {
            ++selected;
        } else {
            break;
        }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_CHAR:
        if (wp == VK_BACK && query_length) {
            query[--query_length] = 0;
        } else if (wp >= 32 && wp < 0x10000 && query_length + 1 < START_QUERY_CAPACITY) {
            query[query_length++] = (WCHAR)wp;
            query[query_length] = 0;
        }
        selected = 0;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_LBUTTONUP: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        RECT client;
        if (!GetClientRect(hwnd, &client)) return 0;
        if (x < START_PADDING || x >= client.right - START_PADDING) return 0;
        if (!query_length && y >= 106 && y < 184) {
            int column = (client.right - 2 * START_PADDING) / START_PINNED_COUNT;
            if (column > 0) {
                unsigned app = (x - START_PADDING) / column;
                if (app < START_PINNED_COUNT) launch_app(hwnd, app);
            }
        } else if (query_length && y >= 108) {
            unsigned results[APP_COUNT];
            unsigned count = search_results(results);
            unsigned item = (y - 108) / 48;
            if (item < count) launch_app(hwnd, results[item]);
        }
        return 0;
    }
    }
    return DefWindowProcW(hwnd, message, wp, lp);
}

void ExplorerStartToggle(HWND desktop)
{
    if (!preview_enabled(desktop)) return;
    if (popup && IsWindowVisible(popup)) {
        ShowWindow(popup, SW_HIDE);
        return;
    }

    MONITORINFO monitor = {.cbSize = sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY), &monitor)) return;
    int width = monitor.rcMonitor.right - monitor.rcMonitor.left - 40;
    int height = monitor.rcWork.bottom - monitor.rcWork.top - 24;
    if (width > START_WIDTH) width = START_WIDTH;
    if (height > START_HEIGHT) height = START_HEIGHT;
    if (width <= 2 * START_PADDING + START_PINNED_COUNT || height < 184) return;
    int x = monitor.rcMonitor.left + (monitor.rcMonitor.right - monitor.rcMonitor.left - width) / 2;
    int y = monitor.rcWork.bottom - height - 4;
    if (y < monitor.rcMonitor.top + 12) y = monitor.rcMonitor.top + 12;

    HINSTANCE instance = GetModuleHandleW(NULL);
    if (!popup) {
        WNDCLASSW window_class = {
            .lpfnWndProc = StartWindowProc, .hInstance = instance, .lpszClassName = start_class,
            .hCursor = LoadCursorA(NULL, IDC_ARROW),
        };
        if (!window_class_atom) window_class_atom = RegisterClassW(&window_class);
        if (!window_class_atom) return;
        popup = CreateWindowExW(WS_EX_TOOLWINDOW, start_class, L"Start", WS_POPUP,
                               x, y, width, height, desktop, NULL, instance, NULL);
        if (!popup) return;
    }
    for (unsigned i = 0; i < APP_COUNT; ++i) {
        DWORD attrs = GetFileAttributesW(apps[i].executable);
        installed[i] = attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
        if (!icons[i]) icons[i] = LoadImageW(NULL, apps[i].icon, IMAGE_ICON, 44, 44, LR_LOADFROMFILE);
    }
    query[0] = 0;
    query_length = 0;
    selected = 0;
    if (!SetWindowPos(popup, HWND_TOP, x, y, width, height, SWP_SHOWWINDOW)) return;
    SetForegroundWindow(popup);
    InvalidateRect(popup, NULL, FALSE);
}

void ExplorerStartRefresh(HWND desktop)
{
    if (preview_enabled(desktop)) {
        if (!hotkey_registered)
            hotkey_registered = RegisterHotKey(desktop, START_HOTKEY, MOD_WIN | MOD_NOREPEAT, 'S');
    } else {
        ExplorerStartRelease(desktop);
    }
}

BOOL ExplorerStartHotkey(HWND desktop, WPARAM id)
{
    if (!hotkey_registered || id != START_HOTKEY) return FALSE;
    ExplorerStartToggle(desktop);
    return TRUE;
}

void ExplorerStartRelease(HWND desktop)
{
    if (hotkey_registered) UnregisterHotKey(desktop, START_HOTKEY);
    hotkey_registered = FALSE;
    if (popup) DestroyWindow(popup);
    popup = NULL;
    for (unsigned i = 0; i < APP_COUNT; ++i) {
        if (icons[i]) DestroyIcon(icons[i]);
        icons[i] = NULL;
    }
}
