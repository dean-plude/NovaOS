/* Nova Start panel and search, hosted in an ordinary popup HWND. */
#include "start.h"
#include "preview.h"
#include "../explorer/icon_set.h"
#include "launch_directory.h"
#include "wallpaper.h"
#include "../native_account_picture.h"
#include <lmaccess.h>
#include <objbase.h>
#include <shellapi.h>
#include <winsec.h>
#include <winternl.h>
#include <string.h>
#include <wchar.h>
#include "../../../include/nova_shell_glass.h"

#define START_WIDTH 640
#define START_HEIGHT 620
#define START_PADDING 28
#define START_QUERY_CAPACITY 48
#define START_HOTKEY 1
#define START_KEY 2
#define START_SEARCH 3
#define START_QUERY_EDIT 4
#define START_PINNED_COUNT 7
#define START_PROGRAM_LIMIT 256
#define START_ROW_HEIGHT 48
#define START_RESULTS_TOP 108
#define START_FOOTER_HEIGHT 62
#define START_HOME_PROGRAMS_PER_ROW 6
#define START_HOME_PROGRAM_LIMIT (2 * START_HOME_PROGRAMS_PER_ROW)
#define ICON_DIR L"C:\\Windows\\Web\\Icons\\Beam\\"
#define SYSTEM_DIR L"C:\\Windows\\System32\\"

typedef struct {
    const WCHAR *name, *executable, *icon;
    const WCHAR *search_alias;
} StartApp;

static const StartApp apps[] = {
    {L"Terminal", SYSTEM_DIR L"terminal.exe", ICON_DIR L"terminal.ico"},
    {L"Files", SYSTEM_DIR L"fileexplorer.exe", ICON_DIR L"file-explorer.ico", L"File Explorer"},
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

typedef struct {
    WCHAR name[MAX_PATH];
    WCHAR path[MAX_PATH];
    WCHAR aumid[MAX_PATH], logo[MAX_PATH];
    HICON package_icon;
    BOOL icon_loaded;
    BOOL hidden;
} StartProgram;

WINBASEAPI LONG WINAPI PackageFamilyNameFromFullName(PCWSTR full, UINT32 *length, PWSTR family);

typedef struct ApplicationActivationManager ApplicationActivationManager;
typedef struct {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(ApplicationActivationManager *, REFIID, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(ApplicationActivationManager *);
    ULONG (STDMETHODCALLTYPE *Release)(ApplicationActivationManager *);
    HRESULT (STDMETHODCALLTYPE *ActivateApplication)(ApplicationActivationManager *, LPCWSTR, LPCWSTR,
                                                      DWORD, DWORD *);
} ApplicationActivationManagerVtable;
struct ApplicationActivationManager { const ApplicationActivationManagerVtable *lpVtbl; };

static const WCHAR start_class[] = L"NovaExplorerStart";
static HWND popup;
static HWND search_edit;
static WNDPROC search_edit_proc;
static HBRUSH search_background;
static BOOL hotkey_registered, shell_key_registered, search_key_registered;
static ATOM window_class_atom;
static HICON icons[APP_COUNT];
static WCHAR start_icon_set[MAX_PATH];
static BOOL installed[APP_COUNT];
static StartProgram programs[START_PROGRAM_LIMIT];
static unsigned program_count;
static unsigned home_program_count, home_programs[START_HOME_PROGRAM_LIMIT];
static HICON home_program_icons[START_HOME_PROGRAM_LIMIT];
static HICON search_folder_icon, search_file_icon;
static HICON start_account_picture;
static int home_hover = -1;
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

static BOOL ends_with(LPCWSTR text, LPCWSTR suffix)
{
    int length = lstrlenW(text), tail = lstrlenW(suffix);
    return length >= tail && !lstrcmpiW(text + length - tail, suffix);
}

static BOOL hidden_program(LPCWSTR name)
{
    return ends_with(name, L"test") || !lstrcmpiW(name, L"crash") ||
           !lstrcmpiW(name, L"spin") || !lstrcmpiW(name, L"threads");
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
        program->hidden = lstrlenW(program->name) >= 9 &&
                          CompareStringOrdinal(program->name, 9, L"Uninstall", 9, TRUE) == CSTR_EQUAL;
        ++program_count;
    } while (program_count < START_PROGRAM_LIMIT && FindNextFileW(entries, &entry));
    FindClose(entries);
}

static BOOL registry_text(HKEY key, LPCWSTR subkey, LPCWSTR value, WCHAR text[MAX_PATH])
{
    DWORD bytes = MAX_PATH * sizeof(WCHAR);
    return RegGetValueW(key, subkey, value, RRF_RT_REG_SZ | RRF_ZEROONFAILURE, NULL, text, &bytes) == ERROR_SUCCESS;
}

static void scan_package_apps(HKEY package, LPCWSTR full)
{
    DWORD framework = 0, bytes = sizeof(framework);
    if (RegGetValueW(package, NULL, L"Framework", RRF_RT_REG_DWORD, NULL, &framework, &bytes) == ERROR_SUCCESS &&
        framework) return;
    WCHAR root[MAX_PATH];
    if (!registry_text(package, NULL, L"PackageRootFolder", root)) return;
    WCHAR family[MAX_PATH];
    UINT32 family_length = ARRAYSIZE(family);
    if (PackageFamilyNameFromFullName(full, &family_length, family) != ERROR_SUCCESS) return;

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
        written = swprintf(program->aumid, MAX_PATH, L"%ls!%ls", family, name);
        if (written <= 0 || written >= MAX_PATH) {
            program->aumid[0] = 0;
            continue;
        }
        if (!registry_text(applications, name, L"DisplayName", program->name))
            lstrcpyW(program->name, name);
        if (!registry_text(applications, name, L"Logo", program->logo))
            registry_text(package, NULL, L"Logo", program->logo);
        program->hidden = FALSE;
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
            scan_package_apps(package, name);
            RegCloseKey(package);
        }
    }
    RegCloseKey(packages);
}

static void scan_programs(unsigned *registered_count)
{
    static const WCHAR program_folder[] = L"C:\\Programs\\";
    WIN32_FIND_DATAW entry;
    for (unsigned i = 0; i < program_count; ++i) {
        if (programs[i].package_icon) DestroyIcon(programs[i].package_icon);
        programs[i] = (StartProgram){0};
    }
    program_count = 0;
    WCHAR appdata[MAX_PATH], shortcuts[MAX_PATH];
    DWORD length = GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    if (length && length < MAX_PATH) {
        int written = swprintf(shortcuts, MAX_PATH, L"%ls\\Start Menu\\Programs", appdata);
        if (written > 0 && written < MAX_PATH) scan_shortcuts(shortcuts, TRUE);
    }
    scan_packages();
    *registered_count = program_count;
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
        program->hidden = hidden_program(program->name);
        ++program_count;
    } while (program_count < START_PROGRAM_LIMIT && FindNextFileW(entries, &entry));
    FindClose(entries);
}

static HICON path_icon(LPCWSTR path)
{
    SHFILEINFOW info;
    return SHGetFileInfoW(path, 0, &info, sizeof(info), SHGFI_ICON) ? info.hIcon : NULL;
}

static HICON package_icon(StartProgram *program)
{
    if (!program->icon_loaded) {
        program->icon_loaded = TRUE;
        if (program->logo[0]) program->package_icon = ShellIconSetFile(program->logo, 40);
    }
    return program->package_icon;
}

static void free_home_programs(void)
{
    for (unsigned i = 0; i < home_program_count; ++i) {
        if (home_program_icons[i]) DestroyIcon(home_program_icons[i]);
        home_program_icons[i] = NULL;
    }
    home_program_count = 0;
}

static void add_home_program(unsigned app, LPCWSTR path)
{
    if (home_program_count == START_HOME_PROGRAM_LIMIT) return;
    unsigned slot = home_program_count++;
    home_programs[slot] = app;
    home_program_icons[slot] = path_icon(path);
}

static void scan_home_programs(void)
{
    unsigned registered;
    free_home_programs();
    scan_programs(&registered);
    for (unsigned i = 0; i < registered; ++i)
        if (!programs[i].hidden) add_home_program(APP_COUNT + i, programs[i].path);
    /* The built-in tools come between registered apps and loose executables. */
    for (unsigned i = START_PINNED_COUNT + 1; i < APP_COUNT; ++i)
        if (installed[i]) add_home_program(i, apps[i].executable);
    for (unsigned i = registered; i < program_count; ++i)
        if (!programs[i].hidden) add_home_program(APP_COUNT + i, programs[i].path);
}

#include "start_recent.h"

static LPCWSTR result_name(unsigned app)
{
    return app < APP_COUNT ? apps[app].name : programs[app - APP_COUNT].name;
}

static int search_match(LPCWSTR name, LPCWSTR value)
{
    int length = lstrlenW(name), wanted = lstrlenW(value);
    if (!wanted) return -1;
    for (int at = 0; at <= length - wanted; ++at) {
        if (CompareStringOrdinal(name + at, wanted, value, wanted, TRUE) != CSTR_EQUAL) continue;
        if (!at) return 0;
        WCHAR before = name[at - 1];
        return (before == L' ' || before == L'-' || before == L'_' || before == L'.') ? 1 : 2;
    }
    return -1;
}

#include "start_search_files.h"

static const struct { LPCWSTR name, keys, uri; } settings_results[] = {
    {L"System", L"pc processor memory uptime recovery reset advanced startup safe mode", L"ms-settings:system"},
    {L"Display", L"screen resolution scale monitor dpi arrange multiple displays adapter", L"ms-settings:display"},
    {L"Sound", L"audio playback recording microphone speakers volume mute", L"ms-settings:sound"},
    {L"Network", L"ethernet internet ip dns certificates dhcp gateway adapter connection", L"ms-settings:network"},
    {L"Personalization", L"wallpaper background theme color icons picture", L"ms-settings:personalization"},
    {L"Storage", L"disk drive space memory ram", L"ms-settings:storagesense"},
    {L"About", L"version build kernel fonts licence", L"ms-settings:about"},
    {L"Time & language", L"time language region regional format date time zone keyboard layout", L"ms-settings:dateandtime"},
    {L"Printers", L"printing printer scanner ipp default printer", L"ms-settings:printers"},
    {L"Wi-Fi", L"wifi wireless wlan networks ssid", L"ms-settings:network-wifi"},
    {L"Firewall", L"firewall security public private profile allow rule", L"ms-settings:network-firewall"},
    {L"Bluetooth", L"bluetooth pairing nearby wireless devices", L"ms-settings:bluetooth"},
    {L"Apps", L"appsfeatures installed-apps appsforwebsites", L"ms-settings:appsfeatures"},
    {L"Accounts", L"account profile users password picture", L"ms-settings:accounts"},
    {L"Add an account", L"add account user other new", L"ms-settings:accounts-add"},
};

enum { START_SETTING_COUNT = sizeof(settings_results) / sizeof(settings_results[0]) };
#define RESULT_LIMIT (APP_COUNT + START_PROGRAM_LIMIT + START_SETTING_COUNT + START_FILE_RESULTS)

typedef enum { RESULT_APP, RESULT_SETTING, RESULT_FILE } ResultKind;
typedef struct { ResultKind kind; unsigned index; } StartResult;

static unsigned search_results(StartResult results[RESULT_LIMIT])
{
    unsigned count = 0;
    for (int quality = 0; quality < 3; ++quality)
        for (unsigned i = 0; i < APP_COUNT; ++i) {
            if (!installed[i]) continue;
            int match = search_match(apps[i].name, query);
            if (match < 0 && apps[i].search_alias) match = search_match(apps[i].search_alias, query);
            if (match == quality) results[count++] = (StartResult){RESULT_APP, i};
        }

    for (int quality = 0; quality < 3; ++quality)
        for (unsigned i = 0; i < program_count; ++i)
            if (search_match(programs[i].name, query) == quality)
                results[count++] = (StartResult){RESULT_APP, APP_COUNT + i};

    for (int quality = 0; quality < 3; ++quality)
        for (unsigned i = 0; i < START_SETTING_COUNT; ++i) {
            int match = search_match(settings_results[i].name, query);
            if (match < 0 && search_match(settings_results[i].keys, query) >= 0) match = 2;
            if (match == quality) results[count++] = (StartResult){RESULT_SETTING, i};
        }
    for (unsigned i = 0; i < file_result_count; ++i)
        results[count++] = (StartResult){RESULT_FILE, i};
    return count;
}

static void launch_with_parameters(HWND hwnd, LPCWSTR executable, LPCWSTR parameters)
{
    SHELLEXECUTEINFOW request = {.cbSize = sizeof(request), .hwnd = hwnd, .lpVerb = L"open",
                                .lpFile = executable, .lpParameters = parameters, .nShow = SW_SHOWNORMAL};
    WCHAR directory[MAX_PATH];
    ExplorerSetLaunchDirectory(&request, directory);
    if (ShellExecuteExW(&request))
        ShowWindow(hwnd, SW_HIDE);
}

static BOOL activate_package(LPCWSTR aumid)
{
    static const CLSID clsid = {0x45BA127D, 0x10A8, 0x46EA, {0x8A, 0xB7, 0x56, 0xEA, 0x90, 0x78, 0x94, 0x3C}};
    static const IID iid = {0x2E941141, 0x7F97, 0x4756, {0xBA, 0x1D, 0x9D, 0xEC, 0xDE, 0x89, 0x4A, 0x3D}};
    HRESULT initialized = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) return FALSE;
    ApplicationActivationManager *manager = NULL;
    HRESULT status = CoCreateInstance(&clsid, NULL, CLSCTX_INPROC_SERVER, &iid, (void **)&manager);
    DWORD pid = 0;
    if (SUCCEEDED(status) && manager) {
        status = manager->lpVtbl->ActivateApplication(manager, aumid, NULL, 0, &pid);
        manager->lpVtbl->Release(manager);
    }
    if (SUCCEEDED(initialized)) CoUninitialize();
    return SUCCEEDED(status) && pid;
}

static void launch_app(HWND hwnd, unsigned app)
{
    if (app >= APP_COUNT + program_count || (app < APP_COUNT && !installed[app])) return;
    if (app < APP_COUNT) {
        launch_with_parameters(hwnd, apps[app].executable, NULL);
        return;
    }
    StartProgram *program = &programs[app - APP_COUNT];
    if (!program->aumid[0]) launch_with_parameters(hwnd, program->path, NULL);
    else if (activate_package(program->aumid)) ShowWindow(hwnd, SW_HIDE);
}

static void launch_result(HWND hwnd, StartResult result)
{
    switch (result.kind) {
    case RESULT_APP: launch_app(hwnd, result.index); break;
    case RESULT_SETTING: launch_with_parameters(hwnd, settings_results[result.index].uri, NULL); break;
    case RESULT_FILE: launch_user_item(hwnd, file_results[result.index].path); break;
    }
}

static unsigned visible_result_rows(const RECT *client)
{
    int available = client->bottom - START_FOOTER_HEIGHT - START_RESULTS_TOP;
    return available > 0 ? (unsigned)available / START_ROW_HEIGHT : 0;
}

static unsigned first_result(const RECT *client)
{
    unsigned rows = visible_result_rows(client);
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
    if (start_account_picture) {
        DrawIconEx(dc, START_PADDING + 1, top + 14, start_account_picture, 34, 34, 0, NULL, DI_NORMAL);
    } else {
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
    }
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
        fill(dc, (RECT){power.left + 15, power.top + 9, power.left + 21, power.top + 17}, NOVA_SHELL_GLASS_KEY);
        MoveToEx(dc, power.left + 18, power.top + 8, NULL);
        LineTo(dc, power.left + 18, power.top + 19);
        SelectObject(dc, old_brush);
        SelectObject(dc, old_pen);
        DeleteObject(pen);
    }
}

static void fill_account_menu(HMENU menu, UINT first, DWORD *accounts, unsigned capacity)
{
    WCHAR current[96];
    DWORD length = ARRAYSIZE(current);
    if (!GetUserNameW(current, &length)) return;
    USER_INFO_20 *users;
    DWORD count, available;
    if (NetUserEnum(NULL, 20, 0, (BYTE **)&users, MAX_PREFERRED_LENGTH, &count, &available, NULL)) return;
    DWORD signed_in[32];
    ULONG bytes = 0;
    NtNovaAccount(NOVA_ACCOUNT_SESSIONS, NULL, 0, signed_in, sizeof(signed_in), &bytes);
    unsigned appended = 0;
    for (DWORD i = 0; i < count && appended < capacity; ++i) {
        const USER_INFO_20 *user = &users[i];
        if (user->usri20_flags & UF_ACCOUNTDISABLE || !lstrcmpiW(user->usri20_name, current)) continue;
        if (!appended) AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        BOOL active = FALSE;
        for (unsigned j = 0; j < bytes / sizeof(DWORD) && j < ARRAYSIZE(signed_in); ++j)
            if (signed_in[j] == user->usri20_user_id) active = TRUE;
        WCHAR label[88];
        LPCWSTR name = user->usri20_full_name[0] ? user->usri20_full_name : user->usri20_name;
        _snwprintf(label, ARRAYSIZE(label) - 1, L"%ls%ls", name, active ? L" (signed in)" : L"");
        label[ARRAYSIZE(label) - 1] = 0;
        if (AppendMenuW(menu, MF_STRING, first + appended, label)) accounts[appended++] = user->usri20_user_id;
    }
    NetApiBufferFree(users);
}

static void footer_menu(HWND hwnd, RECT origin, enum StartControl control)
{
    enum { ACCOUNT_SETTINGS = 1, LOCK, SIGN_OUT, SLEEP, RESTART, SHUT_DOWN, FIRST_ACCOUNT };
    typedef BOOLEAN (WINAPI *Capabilities)(PVOID);
    typedef BOOLEAN (WINAPI *Suspend)(BOOLEAN, BOOLEAN, BOOLEAN);
    HMODULE power = NULL;
    Suspend suspend = NULL;
    DWORD accounts[16] = {0};
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    if (control == START_ACCOUNT) {
        AppendMenuW(menu, MF_STRING, ACCOUNT_SETTINGS, L"Change account settings");
        AppendMenuW(menu, MF_STRING, LOCK, L"Lock");
        AppendMenuW(menu, MF_STRING, SIGN_OUT, L"Sign out");
        fill_account_menu(menu, FIRST_ACCOUNT, accounts, ARRAYSIZE(accounts));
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
    if (command == ACCOUNT_SETTINGS) launch_with_parameters(hwnd, L"ms-settings:accounts", NULL);
    if (command == LOCK) LockWorkStation();
    if (command == SIGN_OUT) ExitWindowsEx(EWX_LOGOFF, 0);
    if (command == SLEEP && suspend) suspend(FALSE, FALSE, FALSE);
    if (command == RESTART) ExitWindowsEx(EWX_REBOOT, 0);
    if (command == SHUT_DOWN) ExitWindowsEx(EWX_POWEROFF, 0);
    if (command >= FIRST_ACCOUNT && command < FIRST_ACCOUNT + ARRAYSIZE(accounts)) {
        NOVA_ACCOUNT_REQUEST request = {.Rid = accounts[command - FIRST_ACCOUNT]};
        if (request.Rid) NtNovaAccount(NOVA_ACCOUNT_SELECT_SIGN_IN, &request, sizeof(request), NULL, 0, NULL);
    }
    if (power) FreeLibrary(power);
    if (command) ShowWindow(hwnd, SW_HIDE);
}

typedef struct {
    int width, column, bottom, programs_y, recent_y;
    unsigned programs, recents;
} StartHomeLayout;

static StartHomeLayout home_layout(const RECT *client)
{
    int width = client->right - 2 * START_PADDING;
    StartHomeLayout layout = {.width = width, .column = width / START_PINNED_COUNT,
                              .bottom = client->bottom - START_FOOTER_HEIGHT - 10};
    int next = 206;
    int program_rows = (layout.bottom - next - 28 + 8) / 72;
    if (home_program_count && program_rows > 0) {
        unsigned slots = (unsigned)program_rows * START_HOME_PROGRAMS_PER_ROW;
        layout.programs = slots < home_program_count ? slots : home_program_count;
        layout.programs_y = next + 28;
        next = layout.programs_y + (int)((layout.programs + START_HOME_PROGRAMS_PER_ROW - 1) /
                                         START_HOME_PROGRAMS_PER_ROW) * 72 + 14;
    }
    if (next + 28 <= layout.bottom) {
        layout.recent_y = next + 28;
        int rows = (layout.bottom - layout.recent_y + 4) / 44;
        unsigned slots = (unsigned)rows * 2;
        layout.recents = slots < recent_count ? slots : recent_count;
    }
    return layout;
}

static RECT home_program_rect(StartHomeLayout layout, unsigned index)
{
    int x = START_PADDING + (int)(index % START_HOME_PROGRAMS_PER_ROW) * layout.column;
    int y = layout.programs_y + (int)(index / START_HOME_PROGRAMS_PER_ROW) * 72;
    return (RECT){x, y - 4, x + layout.column, y + 64};
}

static RECT home_recent_rect(StartHomeLayout layout, unsigned index)
{
    int x = START_PADDING - 6 + (int)(index % 2) * (layout.width / 2);
    int y = layout.recent_y - 4 + (int)(index / 2) * 44;
    return (RECT){x, y, x + layout.width / 2 - 8, y + 42};
}

static int home_tile_at(StartHomeLayout layout, POINT point)
{
    for (unsigned i = 0; i < layout.programs; ++i) {
        RECT tile = home_program_rect(layout, i);
        if (PtInRect(&tile, point)) return (int)i;
    }
    for (unsigned i = 0; i < layout.recents; ++i) {
        RECT tile = home_recent_rect(layout, i);
        if (PtInRect(&tile, point)) return START_HOME_PROGRAM_LIMIT + (int)i;
    }
    return -1;
}

static void home_label(HDC dc, RECT rect, LPCWSTR text, UINT align, BOOL muted)
{
    SetTextColor(dc, muted ? RGB(176, 176, 184) : RGB(243, 243, 245));
    DrawTextW(dc, text, -1, &rect, align | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
}

static void paint_home(HDC dc, const RECT *client)
{
    StartHomeLayout layout = home_layout(client);
    int saved = SaveDC(dc);
    if (saved) IntersectClipRect(dc, 0, 82, client->right, layout.bottom);
    TextOutW(dc, START_PADDING, 82, L"Pinned", 6);
    for (unsigned i = 0; i < START_PINNED_COUNT; ++i) {
        int x = START_PADDING + (int)i * layout.column;
        if (icons[i]) DrawIconEx(dc, x + (layout.column - 44) / 2, 112, icons[i], 44, 44, 0, NULL, DI_NORMAL);
        RECT label = {x, 162, x + layout.column, 184};
        home_label(dc, label, apps[i].name, DT_CENTER, !installed[i]);
    }

    if (layout.programs) {
        int top = layout.programs_y - 28;
        RECT heading = {START_PADDING, top, client->right - START_PADDING, top + 24};
        home_label(dc, heading, L"Programs", DT_LEFT, FALSE);
        home_label(dc, heading, L"installed", DT_RIGHT, TRUE);
        for (unsigned i = 0; i < layout.programs; ++i) {
            RECT tile = home_program_rect(layout, i);
            if ((int)i == home_hover) fill(dc, tile, RGB(55, 60, 74));
            unsigned app = home_programs[i];
            HICON icon = app < APP_COUNT ? NULL : package_icon(&programs[app - APP_COUNT]);
            if (!icon) icon = home_program_icons[i];
            if (icon) DrawIconEx(dc, tile.left + (layout.column - 36) / 2, tile.top + 6,
                                 icon, 36, 36, 0, NULL, DI_NORMAL);
            RECT label = {tile.left + 4, tile.top + 46, tile.right - 4, tile.bottom};
            home_label(dc, label, result_name(home_programs[i]), DT_CENTER, FALSE);
        }
    }

    if (layout.recent_y) {
        RECT heading = {START_PADDING, layout.recent_y - 28, client->right - START_PADDING, layout.recent_y - 4};
        home_label(dc, heading, L"Recent", DT_LEFT, FALSE);
        if (!recent_count) {
            RECT hint = {START_PADDING, layout.recent_y, client->right - START_PADDING, layout.recent_y + 22};
            home_label(dc, hint, L"Apps, folders and documents you open will show up here.", DT_LEFT, TRUE);
        }
        for (unsigned i = 0; i < layout.recents; ++i) {
            RECT tile = home_recent_rect(layout, i);
            if (START_HOME_PROGRAM_LIMIT + (int)i == home_hover) fill(dc, tile, RGB(55, 60, 74));
            if (recent[i].icon) DrawIconEx(dc, tile.left + 6, tile.top + 6, recent[i].icon, 30, 30, 0, NULL, DI_NORMAL);
            LPCWSTR path = recent[i].target, slash = wcsrchr(path, L'\\');
            RECT title = {tile.left + 46, tile.top + 6, tile.right, tile.top + 23};
            RECT detail = {tile.left + 46, tile.top + 23, tile.right, tile.bottom};
            home_label(dc, title, slash && slash[1] ? slash + 1 : path, DT_LEFT, FALSE);
            WCHAR folder[MAX_PATH];
            if (slash && slash[1]) {
                int keep = (int)(slash - path);
                if (keep == 2 && path[1] == L':') ++keep;
                lstrcpynW(folder, path, keep + 1);
                home_label(dc, detail, folder, DT_LEFT, TRUE);
            }
        }
    }
    if (saved) RestoreDC(dc, saved);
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
    fill(dc, client, NOVA_SHELL_GLASS_KEY);
    RECT search = {START_PADDING, 22, client.right - START_PADDING, 60};
    FrameRect(dc, &search, GetSysColorBrush(COLOR_3DSHADOW));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(243, 243, 245));
    RECT field = {search.left + 36, search.top, search.right - 8, search.bottom};
    if (!search_edit)
        DrawTextW(dc, query_length ? query : L"Type to search apps, programs, settings and files", -1,
                  &field, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);

    if (!query_length) {
        paint_home(dc, &client);
    } else {
        StartResult results[RESULT_LIMIT];
        unsigned count = search_results(results);
        SetTextColor(dc, RGB(243, 243, 245));
        LPCWSTR heading = count ? L"Best matches" : file_query || file_search_pending ? L"Searching files..." : L"No results";
        TextOutW(dc, START_PADDING, 82, heading, lstrlenW(heading));
        unsigned first = first_result(&client);
        for (unsigned i = first; i < count; ++i) {
            int y = START_RESULTS_TOP + (int)(i - first) * START_ROW_HEIGHT;
            if (y + START_ROW_HEIGHT > client.bottom - START_FOOTER_HEIGHT) break;
            RECT row = {START_PADDING - 8, y, client.right - START_PADDING + 8, y + 46};
            if (i == selected) fill(dc, row, RGB(64, 64, 72));
            StartResult result = results[i];
            unsigned index = result.index;
            HICON icon = search_file_icon;
            LPCWSTR name, detail;
            if (result.kind == RESULT_SETTING) {
                name = settings_results[index].name;
                detail = L"Settings";
                icon = icons[3];
            } else if (result.kind == RESULT_FILE) {
                detail = file_results[index].path;
                name = path_name(detail);
                if (file_results[index].directory) icon = search_folder_icon;
            } else {
                name = result_name(index);
                if (index < APP_COUNT) {
                    detail = L"App";
                    if (icons[index]) icon = icons[index];
                } else {
                    StartProgram *program = &programs[index - APP_COUNT];
                    detail = program->aumid[0] ? L"Packaged app" : program->path;
                    HICON logo = package_icon(program);
                    if (logo) icon = logo;
                }
            }
            if (icon) DrawIconEx(dc, START_PADDING, y + 7, icon, 32, 32, 0, NULL, DI_NORMAL);
            RECT label = {START_PADDING + 44, y + 5, row.right - 8, y + 24};
            RECT subtitle = {label.left, y + 24, label.right, row.bottom};
            home_label(dc, label, name, DT_LEFT, FALSE);
            home_label(dc, subtitle, detail, DT_LEFT, TRUE);
        }
    }
    paint_footer(dc, &client);
    EndPaint(hwnd, &paint);
}

static LRESULT CALLBACK SearchEditProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_GETDLGCODE)
        return CallWindowProcW(search_edit_proc, hwnd, message, wp, lp) | DLGC_WANTALLKEYS;
    if (message == WM_KEYDOWN &&
        (wp == VK_UP || wp == VK_DOWN || wp == VK_RETURN || wp == VK_ESCAPE))
        return SendMessageW(GetParent(hwnd), message, wp, lp);
    if (message == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE)) return 0;
    return CallWindowProcW(search_edit_proc, hwnd, message, wp, lp);
}

static LRESULT CALLBACK StartWindowProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    switch (message) {
    case WM_PAINT:
        paint_start(hwnd);
        return 0;
    case WM_CTLCOLOREDIT:
        if (search_edit && (HWND)lp == search_edit) {
            SetTextColor((HDC)wp, RGB(243, 243, 245));
            SetBkColor((HDC)wp, NOVA_SHELL_GLASS_KEY);
            return (LRESULT)search_background;
        }
        break;
    case WM_COMMAND:
        if (LOWORD(wp) == START_QUERY_EDIT && HIWORD(wp) == EN_CHANGE && (HWND)lp == search_edit) {
            query_length = GetWindowTextW(search_edit, query, ARRAYSIZE(query));
            selected = 0;
            home_hover = -1;
            reset_file_search(hwnd, query_length != 0);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        break;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && IsWindowVisible(hwnd)) ShowWindow(hwnd, SW_HIDE);
        return 0;
    case WM_SHOWWINDOW:
        if (!wp) reset_file_search(hwnd, FALSE);
        break;
    case WM_TIMER:
        if (wp == START_FILE_SEARCH_TIMER) {
            poll_file_search(hwnd);
            return 0;
        }
        break;
    case WM_NCDESTROY:
        destroy_file_search(hwnd);
        search_edit = NULL;
        search_edit_proc = NULL;
        if (search_background) DeleteObject(search_background);
        search_background = NULL;
        if (popup == hwnd) popup = NULL;
        break;
    case WM_MOUSEMOVE: {
        if (query_length) break;
        RECT client;
        if (!GetClientRect(hwnd, &client)) return 0;
        TRACKMOUSEEVENT track = {.cbSize = sizeof(track), .dwFlags = TME_LEAVE, .hwndTrack = hwnd};
        TrackMouseEvent(&track);
        int hover = home_tile_at(home_layout(&client), (POINT){(short)LOWORD(lp), (short)HIWORD(lp)});
        if (home_hover != hover) {
            home_hover = hover;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (home_hover >= 0) {
            home_hover = -1;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_KEYDOWN: {
        StartResult results[RESULT_LIMIT];
        unsigned count = query_length ? search_results(results) : 0;
        if (wp == VK_ESCAPE) {
            if (!query_length) ShowWindow(hwnd, SW_HIDE);
            else if (search_edit) SetWindowTextW(search_edit, L"");
            else {
                query[0] = 0;
                query_length = 0;
                selected = 0;
                reset_file_search(hwnd, FALSE);
            }
        } else if (wp == VK_RETURN && selected < count) {
            launch_result(hwnd, results[selected]);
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
        if (search_edit) return 0;
        if (wp == VK_BACK && query_length) {
            query[--query_length] = 0;
        } else if (wp >= 32 && wp < 0x10000 && query_length + 1 < START_QUERY_CAPACITY) {
            query[query_length++] = (WCHAR)wp;
            query[query_length] = 0;
        } else return 0;
        selected = 0;
        home_hover = -1;
        reset_file_search(hwnd, query_length != 0);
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
        if (!query_length) {
            StartHomeLayout layout = home_layout(&client);
            if (x >= START_PADDING && x < client.right - START_PADDING &&
                y >= 106 && y < 184 && y < layout.bottom && layout.column > 0) {
                unsigned app = (x - START_PADDING) / layout.column;
                if (app < START_PINNED_COUNT) launch_app(hwnd, app);
            } else {
                int tile = home_tile_at(layout, (POINT){x, y});
                if (tile >= START_HOME_PROGRAM_LIMIT) launch_user_item(hwnd, recent[tile - START_HOME_PROGRAM_LIMIT].target);
                else if (tile >= 0) launch_app(hwnd, home_programs[tile]);
            }
        } else if (x >= START_PADDING && x < client.right - START_PADDING && y >= START_RESULTS_TOP) {
            StartResult results[RESULT_LIMIT];
            unsigned count = search_results(results);
            unsigned row = (y - START_RESULTS_TOP) / START_ROW_HEIGHT;
            unsigned item = first_result(&client) + row;
            if (row < visible_result_rows(&client) && item < count) launch_result(hwnd, results[item]);
        }
        return 0;
    }
    }
    return DefWindowProcW(hwnd, message, wp, lp);
}

static void clear_start_icons(void)
{
    if (search_folder_icon) DestroyIcon(search_folder_icon);
    if (search_file_icon) DestroyIcon(search_file_icon);
    search_folder_icon = search_file_icon = NULL;
    for (unsigned i = 0; i < APP_COUNT; ++i) {
        if (icons[i]) DestroyIcon(icons[i]);
        icons[i] = NULL;
    }
}

static void load_start_icons(void)
{
    if (ShellIconSetTrack(start_icon_set)) clear_start_icons();
    for (unsigned i = 0; i < APP_COUNT; ++i)
        if (!icons[i] && apps[i].icon) icons[i] = ShellIconSetStock(start_icon_set, apps[i].icon, 44);
    if (!search_folder_icon) search_folder_icon = ShellIconSetStock(start_icon_set, ICON_DIR L"folder.ico", 32);
    if (!search_file_icon) search_file_icon = ShellIconSetStock(start_icon_set, ICON_DIR L"file.ico", 32);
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
        popup = CreateWindowExW(0, start_class, L"Start", WS_POPUP,
                               x, y, width, height, desktop, NULL, instance, NULL);
        if (!popup) return;
        search_background = CreateSolidBrush(NOVA_SHELL_GLASS_KEY);
        if (search_background) {
            search_edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                          START_PADDING + 36, 23, width - START_PADDING * 2 - 44, 36,
                                          popup, (HMENU)(UINT_PTR)START_QUERY_EDIT, instance, NULL);
        }
        if (search_edit) {
            SetPropW(search_edit, NOVA_SHELL_GLASS_EDIT_PROPERTY, (HANDLE)1);
            search_edit_proc = (WNDPROC)SetWindowLongPtrW(search_edit, GWLP_WNDPROC, (LONG_PTR)SearchEditProc);
            SendMessageW(search_edit, EM_SETLIMITTEXT, START_QUERY_CAPACITY - 1, 0);
            SendMessageW(search_edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
            SendMessageW(search_edit, EM_SETCUEBANNER, TRUE,
                         (LPARAM)L"Type to search apps, programs, settings and files");
        }
    }
    for (unsigned i = 0; i < APP_COUNT; ++i) installed[i] = is_program(apps[i].executable);
    load_start_icons();
    WCHAR user[96], photo[MAX_PATH];
    DWORD length = ARRAYSIZE(user);
    if (start_account_picture) DestroyIcon(start_account_picture);
    start_account_picture = NULL;
    if (GetUserNameW(user, &length)) {
        account_picture_path(user, photo);
        if (photo[0]) start_account_picture = ShellIconSetFile(photo, 34);
    }
    scan_home_programs();
    scan_recent();
    reset_file_search(popup, FALSE);
    query[0] = 0;
    query_length = 0;
    selected = 0;
    home_hover = -1;
    if (!SetWindowPos(popup, HWND_TOP, x, y, width, height, SWP_SHOWWINDOW)) return;
    if (search_edit) {
        MoveWindow(search_edit, START_PADDING + 36, 23, width - START_PADDING * 2 - 44, 36, TRUE);
        SetWindowTextW(search_edit, L"");
    }
    SetForegroundWindow(popup);
    if (search_edit) SetFocus(search_edit);
    InvalidateRect(popup, NULL, FALSE);
}

void ExplorerStartToggle(HWND desktop)
{
    if (popup && IsWindowVisible(popup)) ShowWindow(popup, SW_HIDE);
    else ExplorerStartOpen(desktop);
}

void ExplorerStartDismiss(void)
{
    if (popup && IsWindowVisible(popup)) ShowWindow(popup, SW_HIDE);
}

void ExplorerStartRefresh(HWND desktop)
{
    if (preview_enabled(desktop)) {
        if (popup && IsWindowVisible(popup)) {
            load_start_icons();
            InvalidateRect(popup, NULL, FALSE);
        }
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
    free_home_programs();
    free_recent();
    clear_start_icons();
    if (start_account_picture) DestroyIcon(start_account_picture);
    start_account_picture = NULL;
}
