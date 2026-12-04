/* The network tray prompt lives in a standalone Settings instance. */
#pragma once

#include <netlistmgr.h>
#include <nova_network_discovery.h>

#define NETWORK_PROMPT_WIDTH 360
#define NETWORK_PROMPT_HEIGHT 176

SHSTDAPI_(BOOL) IsUserAnAdmin(void);

static HMODULE discovery_library;
static NovaGetNetworkDiscoveryFn discovery_get;
static NovaDismissNetworkDiscoveryFn discovery_dismiss;
static NovaNetworkDiscovery discovery;
static char discovery_name[128];
static ULONGLONG discovery_deadline;
static HANDLE discovery_helper;
static HWND discovery_label, discovery_yes, discovery_no;
enum { DISCOVERY_YES_ID = 0x5301, DISCOVERY_NO_ID = 0x5302 };

static bool discovery_connect(void)
{
    discovery_library = LoadLibraryW(L"C:\\Windows\\System32\\netprofm.dll");
    if (!discovery_library) return false;
    discovery_get = (void *)GetProcAddress(discovery_library, "NovaGetNetworkDiscoveryPrompt");
    discovery_dismiss = (void *)GetProcAddress(discovery_library, "NovaDismissNetworkDiscoveryPrompt");
    return discovery_get && discovery_dismiss;
}

static bool discovery_matches(const GUID *id)
{
    NovaNetworkDiscovery pending;
    return discovery_get(&pending) == S_OK && IsEqualGUID(&pending.id, id);
}

static HRESULT discovery_make_private(const GUID *id)
{
    if (!discovery_matches(id)) return S_FALSE;
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) return hr;
    INetworkListManager *manager = NULL;
    hr = CoCreateInstance(&CLSID_NetworkListManager, NULL, CLSCTX_INPROC_SERVER,
                          &IID_INetworkListManager, (void **)&manager);
    if (SUCCEEDED(hr)) {
        INetwork *network = NULL;
        hr = manager->lpVtbl->GetNetwork(manager, *id, &network);
        if (SUCCEEDED(hr)) {
            hr = network->lpVtbl->SetCategory(network, NLM_NETWORK_CATEGORY_PRIVATE);
            network->lpVtbl->Release(network);
        }
        manager->lpVtbl->Release(manager);
    }
    CoUninitialize();
    return hr;
}

static int discovery_apply_command(const char *guid)
{
    WCHAR wide[40];
    GUID id;
    if (strlen(guid) != 38 || !MultiByteToWideChar(CP_UTF8, 0, guid, -1, wide, ARRAYSIZE(wide)) ||
        FAILED(CLSIDFromString(wide, &id)) || !discovery_connect()) return 1;
    return discovery_make_private(&id) == S_OK ? 0 : 1;
}

static bool discovery_split_admin(void)
{
    HANDLE token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION_TYPE type;
    DWORD size;
    BOOL split = GetTokenInformation(token, TokenElevationType, &type, sizeof(type), &size) &&
                 type == TokenElevationTypeLimited;
    CloseHandle(token);
    return split;
}

static void discovery_accept(HWND window)
{
    if (discovery_helper) return;
    if (!discovery_matches(&discovery.id)) {
        DestroyWindow(window);
        return;
    }
    if (IsUserAnAdmin()) {
        if (SUCCEEDED(discovery_make_private(&discovery.id))) DestroyWindow(window);
        return;
    }
    if (!discovery_split_admin()) {
        SendMessageW(window, WM_CLOSE, 0, 0);
        return;
    }
    WCHAR image[MAX_PATH], id[40], args[72];
    DWORD length = GetModuleFileNameW(NULL, image, ARRAYSIZE(image));
    if (!length || length >= ARRAYSIZE(image) || !StringFromGUID2(&discovery.id, id, ARRAYSIZE(id))) return;
    swprintf(args, ARRAYSIZE(args), L"--accept-network-discovery %ls", id);
    SHELLEXECUTEINFOW launch = {
        .cbSize = sizeof(launch), .fMask = SEE_MASK_NOCLOSEPROCESS, .hwnd = window,
        .lpVerb = L"runas", .lpFile = image, .lpParameters = args, .nShow = SW_HIDE,
    };
    if (ShellExecuteExW(&launch)) discovery_helper = launch.hProcess;
}

static LRESULT CALLBACK discovery_window_proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    switch (message) {
    case WM_CREATE: {
        WCHAR prompt[256], network[160];
        if (!MultiByteToWideChar(CP_UTF8, 0, discovery_name, -1, network, ARRAYSIZE(network)))
            lstrcpyW(network, L"this network");
        swprintf(prompt, ARRAYSIZE(prompt), L"Allow this PC to be discoverable on %ls?", network);
        discovery_label = CreateWindowExW(0, L"STATIC", prompt, WS_CHILD | WS_VISIBLE | SS_LEFT,
            16, 16, NETWORK_PROMPT_WIDTH - 32, 54, window, NULL, GetModuleHandleW(NULL), NULL);
        discovery_yes = CreateWindowExW(0, L"BUTTON", L"Yes", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
            NETWORK_PROMPT_WIDTH - 212, NETWORK_PROMPT_HEIGHT - 50, 88, 30,
            window, (HMENU)(INT_PTR)DISCOVERY_YES_ID, GetModuleHandleW(NULL), NULL);
        discovery_no = CreateWindowExW(0, L"BUTTON", L"No", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            NETWORK_PROMPT_WIDTH - 112, NETWORK_PROMPT_HEIGHT - 50, 88, 30,
            window, (HMENU)(INT_PTR)DISCOVERY_NO_ID, GetModuleHandleW(NULL), NULL);
        return discovery_label && discovery_yes && discovery_no ? 0 : -1;
    }
    case WM_SIZE: {
        int width = LOWORD(lp), height = HIWORD(lp);
        if (discovery_label) MoveWindow(discovery_label, 16, 16, width - 32, 54, TRUE);
        if (discovery_yes) MoveWindow(discovery_yes, width - 212, height - 50, 88, 30, TRUE);
        if (discovery_no) MoveWindow(discovery_no, width - 112, height - 50, 88, 30, TRUE);
        return 0;
    }
    case WM_COMMAND:
        if ((int)LOWORD(wp) == DISCOVERY_YES_ID && HIWORD(wp) == BN_CLICKED) discovery_accept(window);
        else if ((int)LOWORD(wp) == DISCOVERY_NO_ID && HIWORD(wp) == BN_CLICKED)
            SendMessageW(window, WM_CLOSE, 0, 0);
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_DPICHANGED: {
        RECT *bounds = (RECT *)lp;
        SetWindowPos(window, NULL, bounds->left, bounds->top, bounds->right - bounds->left,
                     bounds->bottom - bounds->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_TIMER: {
        if (discovery_helper && WaitForSingleObject(discovery_helper, 0) == WAIT_OBJECT_0) {
            CloseHandle(discovery_helper);
            discovery_helper = NULL;
        }
        NovaNetworkDiscovery pending;
        HRESULT hr = discovery_get(&pending);
        if (hr == S_FALSE || (hr == S_OK && !IsEqualGUID(&pending.id, &discovery.id)))
            DestroyWindow(window);
        else if (hr == S_OK && !discovery_helper && GetTickCount64() >= discovery_deadline)
            SendMessageW(window, WM_CLOSE, 0, 0);
        return 0;
    }
    case WM_CLOSE:
        if (discovery_helper) return 0;
        discovery_dismiss(&discovery.id);
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        KillTimer(window, 1);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

static bool show_discovery_prompt(void)
{
    HANDLE one = CreateMutexW(NULL, FALSE, L"Local\\NovaNetworkDiscovery");
    if (!one) return false;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(one);
        return true;
    }

    bool shown = false;
    if (!discovery_connect() || discovery_get(&discovery) != S_OK) goto done;
    WideCharToMultiByte(CP_UTF8, 0, discovery.name, -1, discovery_name, sizeof(discovery_name), NULL, NULL);
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW cls = {
        .lpfnWndProc = discovery_window_proc, .hInstance = instance, .lpszClassName = L"NovaNetworkDiscovery",
        .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)),
    };
    if (!RegisterClassW(&cls)) goto done;
    MONITORINFO work = {.cbSize = sizeof(work)};
    if (!GetMonitorInfoW(MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY), &work)) goto done;
    UINT screen_dpi = GetDpiForSystem();
    if (screen_dpi) dpi = screen_dpi;
    DWORD style = WS_CAPTION | WS_SYSMENU | WS_POPUP;
    DWORD extended = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    RECT size = {0, 0, px(NETWORK_PROMPT_WIDTH), px(NETWORK_PROMPT_HEIGHT)};
    AdjustWindowRectExForDpi(&size, style, FALSE, extended, dpi);
    int width = size.right - size.left, height = size.bottom - size.top;
    HWND window = CreateWindowExW(extended, cls.lpszClassName, L"Networks", style,
                                  work.rcWork.right - width - px(12), work.rcWork.bottom - height - px(12),
                                  width, height, NULL, NULL, instance, NULL);
    if (!window) goto done;
    if (!SetTimer(window, 1, 250, NULL)) {
        DestroyWindow(window);
        shown = true;
        goto done;
    }
    discovery_deadline = GetTickCount64() + 60000;
    ShowWindow(window, SW_SHOWNOACTIVATE);
    UpdateWindow(window);
    shown = true;
    MSG message;
    while (GetMessageW(&message, NULL, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
done:
    if (discovery_helper) CloseHandle(discovery_helper);
    if (discovery_library) FreeLibrary(discovery_library);
    CloseHandle(one);
    return shown;
}
