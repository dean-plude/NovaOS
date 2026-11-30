/* Explorer-owned Start preview. The compositor sees an ordinary popup HWND. */
#include "start.h"
#include "preview.h"
#include "wallpaper.h"
#include <shellapi.h>
#include <winsec.h>
#include <wchar.h>

#define START_WIDTH 640
#define START_HEIGHT 620
#define START_PADDING 28
#define START_QUERY_CAPACITY 48
#define START_HOTKEY 1
#define START_KEY 2
#define START_SEARCH 3
#define START_PINNED_COUNT 7
#define START_PROGRAM_LIMIT 256
#define START_ROW_HEIGHT 48
#define START_RESULTS_TOP 108
#define START_FOOTER_HEIGHT 62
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
    {L"Calculator", SYSTEM_DIR L"calc.exe", NULL},
    {L"Device Manager", SYSTEM_DIR L"devmgmt.exe", NULL},
    {L"Event Viewer", SYSTEM_DIR L"eventvwr.exe", NULL},
    {L"Disk Management", SYSTEM_DIR L"diskmgmt.exe", NULL},
};
#define APP_COUNT (sizeof(apps) / sizeof(apps[0]))
#define RESULT_LIMIT (APP_COUNT + START_PROGRAM_LIMIT)

typedef struct {
    WCHAR name[MAX_PATH];
    WCHAR path[MAX_PATH];
} StartProgram;

static const WCHAR start_class[] = L"NovaExplorerStart";
static HWND popup;
static BOOL hotkey_registered, shell_key_registered, search_key_registered;
static ATOM window_class_atom;
static HICON icons[APP_COUNT];
static BOOL installed[APP_COUNT];
static StartProgram programs[START_PROGRAM_LIMIT];
static unsigned program_count;
static WCHAR query[START_QUERY_CAPACITY];
static unsigned query_length, selected;

static BOOL preview_enabled(HWND desktop)
{
    return IsWindowVisible(desktop) &&
           ExplorerPreviewEnabled(L"ExplorerStartPreview");
}

static BOOL is_program(LPCWSTR path)
{
    DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

static void scan_shortcuts(LPCWSTR folder, BOOL allow_subfolder)
{
    WCHAR pattern[MAX_PATH];
    int written = swprintf(pattern, MAX_PATH, L"%ls\\*", folder);
    if (written <= 0 || written >= MAX_PATH) return;
    WIN32_FIND_DATAW entry;
    HANDLE entries = FindFirstFileW(pattern, &entry);
    if (entries == INVALID_HANDLE_VALUE) return;
    do {
        const WCHAR *name = entry.cFileName;
        if (name[0] == L'.') continue;
        if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            WCHAR child[MAX_PATH];
            if (allow_subfolder) {
                written = swprintf(child, MAX_PATH, L"%ls\\%ls", folder, name);
                if (written > 0 && written < MAX_PATH) scan_shortcuts(child, FALSE);
            }
            continue;
        }
        int length = lstrlenW(name);
        if (length < 5 || lstrcmpiW(name + length - 4, L".lnk")) continue;
        StartProgram *program = &programs[program_count];
        written = swprintf(program->path, MAX_PATH, L"%ls\\%ls", folder, name);
        if (written <= 0 || written >= MAX_PATH) continue;
        lstrcpynW(program->name, name, length - 3);
        ++program_count;
    } while (program_count < START_PROGRAM_LIMIT && FindNextFileW(entries, &entry));
    FindClose(entries);
}

static BOOL registry_text(HKEY key, LPCWSTR subkey, LPCWSTR value, WCHAR text[MAX_PATH])
{
    DWORD bytes = MAX_PATH * sizeof(WCHAR);
    return RegGetValueW(key, subkey, value, RRF_RT_REG_SZ, NULL, text, &bytes) == ERROR_SUCCESS;
}

static void scan_package_apps(HKEY package)
{
    DWORD framework = 0, bytes = sizeof(framework);
    if (RegGetValueW(package, NULL, L"Framework", RRF_RT_REG_DWORD, NULL, &framework, &bytes) == ERROR_SUCCESS &&
        framework) return;
    WCHAR root[MAX_PATH];
    if (!registry_text(package, NULL, L"PackageRootFolder", root)) return;

    HKEY applications;
    if (RegOpenKeyExW(package, L"Applications", 0, KEY_READ, &applications) != ERROR_SUCCESS) return;
    for (DWORD index = 0; program_count < START_PROGRAM_LIMIT; ++index) {
        WCHAR name[MAX_PATH], executable[MAX_PATH], show[MAX_PATH];
        DWORD length = MAX_PATH;
        LONG status = RegEnumKeyExW(applications, index, name, &length, NULL, NULL, NULL, NULL);
        if (status == ERROR_MORE_DATA) continue;
        if (status != ERROR_SUCCESS) break;
        if ((registry_text(applications, name, L"AppListEntry", show) && !lstrcmpiW(show, L"none")) ||
            !registry_text(applications, name, L"Executable", executable)) continue;
        StartProgram *program = &programs[program_count];
        int written = swprintf(program->path, MAX_PATH, L"%ls\\%ls", root, executable);
        if (written <= 0 || written >= MAX_PATH || !is_program(program->path)) continue;
        if (!registry_text(applications, name, L"DisplayName", program->name))
            lstrcpyW(program->name, name);
        ++program_count;
    }
    RegCloseKey(applications);
}

static void scan_packages(void)
{
    static const WCHAR repository[] = L"Software\\Classes\\Local Settings\\Software\\Microsoft"
                                      L"\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages";
    HKEY packages;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, repository, 0, KEY_READ, &packages) != ERROR_SUCCESS) return;
    for (DWORD index = 0; program_count < START_PROGRAM_LIMIT; ++index) {
        WCHAR name[MAX_PATH];
        DWORD length = MAX_PATH;
        LONG status = RegEnumKeyExW(packages, index, name, &length, NULL, NULL, NULL, NULL);
        if (status == ERROR_MORE_DATA) continue;
        if (status != ERROR_SUCCESS) break;
        HKEY package;
        if (RegOpenKeyExW(packages, name, 0, KEY_READ, &package) == ERROR_SUCCESS) {
            scan_package_apps(package);
            RegCloseKey(package);
        }
    }
    RegCloseKey(packages);
}

static void scan_programs(void)
{
    static const WCHAR program_folder[] = L"C:\\Programs\\";
    WIN32_FIND_DATAW entry;
    program_count = 0;
    WCHAR appdata[MAX_PATH], shortcuts[MAX_PATH];
    DWORD length = GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    if (length && length < MAX_PATH) {
        int written = swprintf(shortcuts, MAX_PATH, L"%ls\\Start Menu\\Programs", appdata);
        if (written > 0 && written < MAX_PATH) scan_shortcuts(shortcuts, TRUE);
    }
    scan_packages();
    if (program_count == START_PROGRAM_LIMIT) return;
    HANDLE entries = FindFirstFileW(L"C:\\Programs\\*", &entry);
    if (entries == INVALID_HANDLE_VALUE) return;
    do {
        const WCHAR *name = entry.cFileName;
        int length = lstrlenW(name);
        if (!length || name[0] == L'.') continue;
        StartProgram *program = &programs[program_count];
        int written;
        if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            written = swprintf(program->path, MAX_PATH, L"%ls%ls\\%ls.exe", program_folder, name, name);
        } else {
            if (length < 5 || lstrcmpiW(name + length - 4, L".exe")) continue;
            written = swprintf(program->path, MAX_PATH, L"%ls%ls", program_folder, name);
            length -= 4;
        }
        if (written <= 0 || written >= MAX_PATH || !is_program(program->path)) continue;
        BOOL pinned = FALSE;
        for (unsigned i = 0; i < APP_COUNT; ++i)
            if (!lstrcmpiW(apps[i].executable, program->path)) { pinned = TRUE; break; }
        if (pinned) continue;
        lstrcpynW(program->name, name, length + 1);
        ++program_count;
    } while (program_count < START_PROGRAM_LIMIT && FindNextFileW(entries, &entry));
    FindClose(entries);
}

static LPCWSTR result_name(unsigned app)
{
    return app < APP_COUNT ? apps[app].name : programs[app - APP_COUNT].name;
}

static unsigned search_results(unsigned results[RESULT_LIMIT])
{
    unsigned count = 0;
    for (unsigned i = 0; i < APP_COUNT + program_count; ++i) {
        if (i < APP_COUNT && !installed[i]) continue;
        LPCWSTR name = result_name(i);
        int length = lstrlenW(name);
        if ((unsigned)length < query_length) continue;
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
    if (app >= APP_COUNT + program_count || (app < APP_COUNT && !installed[app])) return;
    LPCWSTR executable = app < APP_COUNT ? apps[app].executable : programs[app - APP_COUNT].path;
    SHELLEXECUTEINFOW request = {.cbSize = sizeof(request), .hwnd = hwnd, .lpVerb = L"open",
                                .lpFile = executable, .nShow = SW_SHOWNORMAL};
    if (ShellExecuteExW(&request))
        ShowWindow(hwnd, SW_HIDE);
}

static unsigned first_result(const RECT *client)
{
    int available = client->bottom - START_FOOTER_HEIGHT - START_RESULTS_TOP;
    unsigned rows = available > 0 ? available / START_ROW_HEIGHT : 0;
    return rows && selected >= rows ? selected - rows + 1 : 0;
}

static void fill(HDC dc, RECT rect, COLORREF color)
{
    HBRUSH brush = CreateSolidBrush(color);
    if (!brush) return;
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

enum StartControl { START_ACCOUNT, START_FILES, START_SETTINGS, START_POWER };

static RECT footer_control(const RECT *client, enum StartControl control)
{
    int top = client->bottom - START_FOOTER_HEIGHT;
    if (control == START_ACCOUNT) return (RECT){START_PADDING - 6, top + 8, START_PADDING + 200, top + 54};
    int x = client->right - START_PADDING - 36 - (START_POWER - control) * 44;
    return (RECT){x, top + 13, x + 36, top + 49};
}

static void paint_footer(HDC dc, const RECT *client)
{
    int top = client->bottom - START_FOOTER_HEIGHT;
    fill(dc, (RECT){1, top, client->right - 1, top + 1}, RGB(66, 71, 85));
    WCHAR user[96] = L"";
    DWORD length = sizeof(user) / sizeof(user[0]);
    GetUserNameW(user, &length);
    WCHAR initials[3] = {0};
    for (int i = 0, n = 0; user[i] && n < 2; ++i)
        if (user[i] != L' ' && (i == 0 || user[i - 1] == L' ')) initials[n++] = user[i];
    CharUpperBuffW(initials, lstrlenW(initials));
    HBRUSH avatar = CreateSolidBrush(RGB(106, 74, 200));
    if (avatar) {
        HGDIOBJ old = SelectObject(dc, avatar);
        HGDIOBJ pen = SelectObject(dc, GetStockObject(NULL_PEN));
        Ellipse(dc, START_PADDING + 1, top + 14, START_PADDING + 35, top + 48);
        SelectObject(dc, pen);
        SelectObject(dc, old);
        DeleteObject(avatar);
    }
    RECT avatar_text = {START_PADDING + 1, top + 14, START_PADDING + 35, top + 48};
    SetTextColor(dc, RGB(243, 243, 245));
    DrawTextW(dc, initials, -1, &avatar_text, DT_VCENTER | DT_CENTER | DT_SINGLELINE);
    SYSTEMTIME local;
    GetLocalTime(&local);
    LPCWSTR greeting = local.wHour < 12 ? L"Good morning" :
                       local.wHour < 18 ? L"Good afternoon" : L"Good evening";
    SetTextColor(dc, RGB(180, 184, 196));
    TextOutW(dc, START_PADDING + 46, top + 14, greeting, lstrlenW(greeting));
    SetTextColor(dc, RGB(243, 243, 245));
    RECT account = footer_control(client, START_ACCOUNT);
    RECT display = {START_PADDING + 46, top + 31, account.right, account.bottom};
    DrawTextW(dc, user, -1, &display, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    for (enum StartControl control = START_FILES; control <= START_SETTINGS; ++control) {
        RECT rect = footer_control(client, control);
        HICON icon = icons[control == START_FILES ? 1 : 3];
        if (icon) DrawIconEx(dc, rect.left + 8, rect.top + 8, icon, 20, 20, 0, NULL, DI_NORMAL);
    }
    RECT power = footer_control(client, START_POWER);
    HPEN pen = CreatePen(PS_SOLID, 2, RGB(243, 243, 245));
    if (pen) {
        HGDIOBJ old_pen = SelectObject(dc, pen);
        HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Ellipse(dc, power.left + 10, power.top + 11, power.left + 26, power.top + 27);
        fill(dc, (RECT){power.left + 15, power.top + 9, power.left + 21, power.top + 17}, RGB(19, 25, 42));
        MoveToEx(dc, power.left + 18, power.top + 8, NULL);
        LineTo(dc, power.left + 18, power.top + 19);
        SelectObject(dc, old_brush);
        SelectObject(dc, old_pen);
        DeleteObject(pen);
    }
}

static void footer_menu(HWND hwnd, RECT origin, enum StartControl control)
{
    enum { ACCOUNT_SETTINGS = 1, LOCK, SIGN_OUT, SLEEP, RESTART, SHUT_DOWN };
    typedef BOOLEAN (WINAPI *Capabilities)(PVOID);
    typedef BOOLEAN (WINAPI *Suspend)(BOOLEAN, BOOLEAN, BOOLEAN);
    HMODULE power = NULL;
    Suspend suspend = NULL;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    if (control == START_ACCOUNT) {
        AppendMenuW(menu, MF_STRING, ACCOUNT_SETTINGS, L"Change account settings");
        AppendMenuW(menu, MF_STRING, LOCK, L"Lock");
        AppendMenuW(menu, MF_STRING, SIGN_OUT, L"Sign out");
    } else {
        power = LoadLibraryW(L"powrprof.dll");
        Capabilities capabilities = power ? (Capabilities)GetProcAddress(power, "GetPwrCapabilities") : NULL;
        if (power) suspend = (Suspend)GetProcAddress(power, "SetSuspendState");
        BOOLEAN caps[76];
        if (suspend && capabilities && capabilities(caps) && caps[5])
            AppendMenuW(menu, MF_STRING, SLEEP, L"Sleep");
        AppendMenuW(menu, MF_STRING, RESTART, L"Restart");
        AppendMenuW(menu, MF_STRING, SHUT_DOWN, L"Shut down");
    }
    POINT point = {origin.left, origin.top - 6};
    UINT command = ClientToScreen(hwnd, &point)
        ? (UINT)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_BOTTOMALIGN, point.x, point.y, 0, hwnd, NULL) : 0;
    DestroyMenu(menu);
    if (command == ACCOUNT_SETTINGS) launch_app(hwnd, 3);
    if (command == LOCK) LockWorkStation();
    if (command == SIGN_OUT) ExitWindowsEx(EWX_LOGOFF, 0);
    if (command == SLEEP && suspend) suspend(FALSE, FALSE, FALSE);
    if (command == RESTART) ExitWindowsEx(EWX_REBOOT, 0);
    if (command == SHUT_DOWN) ExitWindowsEx(EWX_POWEROFF, 0);
    if (power) FreeLibrary(power);
    if (command) ShowWindow(hwnd, SW_HIDE);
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
        unsigned results[RESULT_LIMIT];
        unsigned count = search_results(results);
        SetTextColor(dc, RGB(243, 243, 245));
        if (!count) TextOutW(dc, START_PADDING, 82, L"No results", 10);
        else TextOutW(dc, START_PADDING, 82, L"Best matches", 12);
        unsigned first = first_result(&client);
        for (unsigned i = first; i < count; ++i) {
            int y = START_RESULTS_TOP + (int)(i - first) * START_ROW_HEIGHT;
            if (y + START_ROW_HEIGHT > client.bottom - START_FOOTER_HEIGHT) break;
            RECT row = {START_PADDING - 8, y, client.right - START_PADDING + 8, y + 46};
            if (i == selected) fill(dc, row, RGB(64, 64, 72));
            unsigned app = results[i];
            if (app < APP_COUNT && icons[app])
                DrawIconEx(dc, START_PADDING, y + 7, icons[app], 32, 32, 0, NULL, DI_NORMAL);
            LPCWSTR name = result_name(app);
            RECT label = {START_PADDING + 44, y + 6, row.right, row.bottom};
            DrawTextW(dc, name, -1, &label, DT_SINGLELINE | DT_END_ELLIPSIS);
        }
    }
    paint_footer(dc, &client);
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
        unsigned results[RESULT_LIMIT];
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
        if (y >= client.bottom - START_FOOTER_HEIGHT) {
            for (enum StartControl control = START_ACCOUNT; control <= START_POWER; ++control) {
                RECT rect = footer_control(&client, control);
                if (!PtInRect(&rect, (POINT){x, y})) continue;
                if (control == START_FILES || control == START_SETTINGS)
                    launch_app(hwnd, control == START_FILES ? 1 : 3);
                else
                    footer_menu(hwnd, rect, control);
                break;
            }
            return 0;
        }
        if (x < START_PADDING || x >= client.right - START_PADDING) return 0;
        if (!query_length && y >= 106 && y < 184) {
            int column = (client.right - 2 * START_PADDING) / START_PINNED_COUNT;
            if (column > 0) {
                unsigned app = (x - START_PADDING) / column;
                if (app < START_PINNED_COUNT) launch_app(hwnd, app);
            }
        } else if (query_length && y >= START_RESULTS_TOP) {
            unsigned results[RESULT_LIMIT];
            unsigned count = search_results(results);
            unsigned item = first_result(&client) + (y - START_RESULTS_TOP) / START_ROW_HEIGHT;
            if (item < count) launch_app(hwnd, results[item]);
        }
        return 0;
    }
    }
    return DefWindowProcW(hwnd, message, wp, lp);
}

void ExplorerStartOpen(HWND desktop)
{
    if (!preview_enabled(desktop) || (popup && IsWindowVisible(popup))) return;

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
        installed[i] = is_program(apps[i].executable);
        if (!icons[i] && apps[i].icon)
            icons[i] = LoadImageW(NULL, apps[i].icon, IMAGE_ICON, 44, 44, LR_LOADFROMFILE);
    }
    scan_programs();
    query[0] = 0;
    query_length = 0;
    selected = 0;
    if (!SetWindowPos(popup, HWND_TOP, x, y, width, height, SWP_SHOWWINDOW)) return;
    SetForegroundWindow(popup);
    InvalidateRect(popup, NULL, FALSE);
}

void ExplorerStartToggle(HWND desktop)
{
    if (popup && IsWindowVisible(popup)) ShowWindow(popup, SW_HIDE);
    else ExplorerStartOpen(desktop);
}

void ExplorerStartRefresh(HWND desktop)
{
    if (preview_enabled(desktop)) {
        if (!hotkey_registered)
            hotkey_registered = RegisterHotKey(desktop, START_HOTKEY, MOD_WIN | MOD_NOREPEAT, 'S');
        if (!shell_key_registered)
            shell_key_registered = RegisterHotKey(desktop, START_KEY, MOD_NOREPEAT, VK_LWIN);
        if (ExplorerWallpaperIsAurora()) {
            if (!search_key_registered)
                search_key_registered = RegisterHotKey(desktop, START_SEARCH, MOD_CONTROL | MOD_NOREPEAT, 'K');
        } else if (search_key_registered) {
            UnregisterHotKey(desktop, START_SEARCH);
            search_key_registered = FALSE;
        }
    } else {
        ExplorerStartRelease(desktop);
    }
}

BOOL ExplorerStartHotkey(HWND desktop, WPARAM id)
{
    if (search_key_registered && id == START_SEARCH) {
        ExplorerStartOpen(desktop);
        return TRUE;
    }
    if (!((hotkey_registered && id == START_HOTKEY) || (shell_key_registered && id == START_KEY)))
        return FALSE;
    ExplorerStartToggle(desktop);
    return TRUE;
}

void ExplorerStartRelease(HWND desktop)
{
    if (hotkey_registered) UnregisterHotKey(desktop, START_HOTKEY);
    if (shell_key_registered) UnregisterHotKey(desktop, START_KEY);
    if (search_key_registered) UnregisterHotKey(desktop, START_SEARCH);
    hotkey_registered = FALSE;
    shell_key_registered = FALSE;
    search_key_registered = FALSE;
    if (popup) DestroyWindow(popup);
    popup = NULL;
    for (unsigned i = 0; i < APP_COUNT; ++i) {
        if (icons[i]) DestroyIcon(icons[i]);
        icons[i] = NULL;
    }
}
