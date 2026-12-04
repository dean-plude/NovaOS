/* Protected sign-in UI for nova_shell.exe. Authentication and the decision
 * to switch sessions remain in the kernel account service. */
#include <windows.h>
#include <winuser.h>
#include <wingdi.h>
#include <winternl.h>
#include <string.h>

__declspec(dllimport) BOOL WINAPI LogonUserW(LPCWSTR, LPCWSTR, LPCWSTR, DWORD, DWORD, PHANDLE);

/* Small Win32 subset not yet exported by this SDK's headers. */
#define LOGON32_LOGON_INTERACTIVE 2
#define LOGON32_PROVIDER_DEFAULT 0
#define FW_LIGHT 300
#define FW_SEMIBOLD 600
#define OUT_DEFAULT_PRECIS 0
#define CLIP_DEFAULT_PRECIS 0

#define LOGON_TIMER 1
#define LOGON_MAX_ACCOUNTS 32
#define LOGON_PASSWORD_CAP 257
#define LOGON_BG RGB(12, 27, 48)
#define LOGON_TEXT RGB(250, 252, 255)
#define LOGON_DIM RGB(204, 216, 231)
#define LOGON_ACCENT RGB(38, 126, 223)
#define LOGON_ERROR RGB(255, 174, 166)

typedef struct {
    ULONG Rid, Reserved;
    HANDLE Token;
} SecureLogonRequest;

static HWND logon_window;
static NOVA_ACCOUNT logon_accounts[LOGON_MAX_ACCOUNTS];
static ULONG logon_count, logon_selected, logon_session;
static WCHAR logon_password[LOGON_PASSWORD_CAP];
static ULONG logon_password_length;
static WCHAR logon_error[128];
static BOOL logon_locked;

static void clear_password(void)
{
    SecureZeroMemory(logon_password, sizeof(logon_password));
    logon_password_length = 0;
}

static BOOL load_accounts(void)
{
    ULONG bytes = 0;
    if (NtNovaAccount(NOVA_ACCOUNT_LIST, NULL, 0, logon_accounts,
                      sizeof(logon_accounts), &bytes) || bytes % sizeof(NOVA_ACCOUNT))
        return FALSE;
    logon_count = bytes / sizeof(NOVA_ACCOUNT);
    if (logon_count > LOGON_MAX_ACCOUNTS) logon_count = LOGON_MAX_ACCOUNTS;
    ULONG state[2] = {0};
    bytes = 0;
    if (!NtNovaAccount(NOVA_ACCOUNT_SESSION, NULL, 0, state, sizeof(state), &bytes) &&
        bytes == sizeof(state)) {
        logon_session = state[0];
        logon_locked = state[1] != 0;
    }
    BOOL found = FALSE;
    for (ULONG i = 0; i < logon_count; ++i) {
        if (logon_accounts[i].Flags & NOVA_ACCOUNT_DISABLED) continue;
        if (!found || logon_accounts[i].Rid == logon_session) {
            logon_selected = i;
            found = TRUE;
            if (logon_accounts[i].Rid == logon_session) break;
        }
    }
    return found;
}

static void utf8_account_name(ULONG index, WCHAR out[32])
{
    out[0] = 0;
    if (index >= logon_count) return;
    MultiByteToWideChar(CP_UTF8, 0, logon_accounts[index].Name, -1, out, 32);
}

static void auth_message(const WCHAR *message)
{
    lstrcpynW(logon_error, message, ARRAYSIZE(logon_error));
    clear_password();
    InvalidateRect(logon_window, NULL, FALSE);
}

static void authenticate(void)
{
    if (logon_selected >= logon_count) return;
    NOVA_ACCOUNT *account = &logon_accounts[logon_selected];
    if (account->Flags & NOVA_ACCOUNT_DISABLED) return;
    WCHAR name[32];
    utf8_account_name(logon_selected, name);
    HANDLE token = NULL;
    if (!LogonUserW(name, L".", logon_password, LOGON32_LOGON_INTERACTIVE,
                    LOGON32_PROVIDER_DEFAULT, &token)) {
        auth_message(L"The password is incorrect. Try again.");
        return;
    }
    SecureLogonRequest request = { account->Rid, 0, token };
    NTSTATUS status = NtNovaAccount(NOVA_ACCOUNT_SECURE_COMPLETE, &request,
                                    sizeof(request), NULL, 0, NULL);
    CloseHandle(token);
    clear_password();
    if (status) {
        auth_message(L"Sign-in could not be completed.");
        return;
    }
    SecureZeroMemory(logon_error, sizeof(logon_error));
    PostQuitMessage(0);
}

static void paint_logon(void)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(logon_window, &ps);
    RECT r;
    GetClientRect(logon_window, &r);
    HBRUSH bg = CreateSolidBrush(LOGON_BG);
    FillRect(dc, &r, bg);
    DeleteObject(bg);

    int w = r.right - r.left, h = r.bottom - r.top;
    HFONT clock_font = CreateFontW(64, 0, 0, 0, FW_LIGHT, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                   CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HFONT name_font = CreateFontW(28, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HFONT body_font = CreateFontW(18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    SYSTEMTIME now;
    GetLocalTime(&now);
    WCHAR time_text[24];
    wsprintfW(time_text, L"%u:%02u", now.wHour % 12 ? now.wHour % 12 : 12, now.wMinute);
    RECT clock_rect = {0, h / 8, w, h / 8 + 100};
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, LOGON_TEXT);
    SelectObject(dc, clock_font);
    DrawTextW(dc, time_text, -1, &clock_rect, DT_CENTER | DT_SINGLELINE | DT_VCENTER);

    WCHAR display_name[80] = L"Sign in";
    if (logon_selected < logon_count) {
        NOVA_ACCOUNT *account = &logon_accounts[logon_selected];
        const CHAR *source = account->FullName[0] ? account->FullName : account->Name;
        MultiByteToWideChar(CP_UTF8, 0, source, -1, display_name, ARRAYSIZE(display_name));
    }
    RECT name_rect = {0, h / 2 - 60, w, h / 2 - 14};
    SelectObject(dc, name_font);
    SetTextColor(dc, LOGON_TEXT);
    DrawTextW(dc, display_name, -1, &name_rect, DT_CENTER | DT_SINGLELINE | DT_VCENTER);

    RECT field = {w / 2 - 190, h / 2 + 5, w / 2 + 190, h / 2 + 55};
    HBRUSH field_brush = CreateSolidBrush(RGB(44, 63, 86));
    FillRect(dc, &field, field_brush);
    DeleteObject(field_brush);
    SetTextColor(dc, LOGON_DIM);
    SelectObject(dc, body_font);
    if (!logon_password_length) {
        RECT hint = field;
        hint.left += 16;
        DrawTextW(dc, L"Password", -1, &hint, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
    } else {
        for (ULONG i = 0; i < logon_password_length && i < 28; ++i) {
            int x = field.left + 18 + (int)i * 12;
            HBRUSH dot = CreateSolidBrush(LOGON_TEXT);
            RECT circle = {x, field.top + 21, x + 8, field.top + 29};
            FillRect(dc, &circle, dot);
            DeleteObject(dot);
        }
    }
    RECT button = {field.right - 48, field.top, field.right, field.bottom};
    HBRUSH accent = CreateSolidBrush(LOGON_ACCENT);
    FillRect(dc, &button, accent);
    DeleteObject(accent);
    SetTextColor(dc, LOGON_TEXT);
    DrawTextW(dc, L"›", 1, &button, DT_CENTER | DT_SINGLELINE | DT_VCENTER);

    if (logon_error[0]) {
        RECT error = {0, field.bottom + 14, w, field.bottom + 44};
        SetTextColor(dc, LOGON_ERROR);
        DrawTextW(dc, logon_error, -1, &error, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    } else if (logon_locked) {
        RECT locked = {0, field.bottom + 14, w, field.bottom + 44};
        SetTextColor(dc, LOGON_DIM);
        DrawTextW(dc, L"This device is locked", -1, &locked, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    }

    int tile_y = h - 24;
    for (ULONG i = 0; i < logon_count; ++i) {
        if (logon_accounts[i].Flags & NOVA_ACCOUNT_DISABLED) continue;
        tile_y -= 48;
        RECT tile = {24, tile_y, 260, tile_y + 40};
        if (i == logon_selected) {
            HBRUSH selected = CreateSolidBrush(RGB(39, 68, 103));
            FillRect(dc, &tile, selected);
            DeleteObject(selected);
        }
        WCHAR account_name[32];
        utf8_account_name(i, account_name);
        RECT label = {tile.left + 10, tile.top, tile.right, tile.bottom};
        SetTextColor(dc, LOGON_TEXT);
        DrawTextW(dc, account_name, -1, &label, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
    }

    DeleteObject(body_font);
    DeleteObject(name_font);
    DeleteObject(clock_font);
    EndPaint(logon_window, &ps);
}

static LRESULT CALLBACK logon_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_PAINT:
        paint_logon();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_TIMER:
        if (wparam == LOGON_TIMER) {
            load_accounts();
            InvalidateRect(window, NULL, FALSE);
        }
        return 0;
    case WM_KEYDOWN:
        if (wparam == VK_RETURN) authenticate();
        else if (wparam == VK_BACK) {
            if (logon_password_length) logon_password[--logon_password_length] = 0;
            logon_error[0] = 0;
            InvalidateRect(window, NULL, FALSE);
        } else if (wparam == VK_TAB || wparam == VK_UP || wparam == VK_DOWN) {
            if (logon_count) logon_selected = (logon_selected + 1) % logon_count;
            clear_password();
            InvalidateRect(window, NULL, FALSE);
        } else if (wparam == VK_ESCAPE) {
            clear_password();
            logon_error[0] = 0;
            InvalidateRect(window, NULL, FALSE);
        }
        return 0;
    case WM_CHAR:
        if (wparam >= 0x20 && wparam < 0x7f && logon_password_length + 1 < LOGON_PASSWORD_CAP) {
            logon_password[logon_password_length++] = (WCHAR)wparam;
            logon_password[logon_password_length] = 0;
            logon_error[0] = 0;
            InvalidateRect(window, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONUP: {
        int y = HIWORD(lparam), tile_y = GetSystemMetrics(SM_CYSCREEN) - 24;
        for (ULONG i = 0; i < logon_count; ++i) {
            if (logon_accounts[i].Flags & NOVA_ACCOUNT_DISABLED) continue;
            tile_y -= 48;
            if (y >= tile_y && y < tile_y + 40 && LOWORD(lparam) < 280) {
                logon_selected = i;
                clear_password();
                InvalidateRect(window, NULL, FALSE);
                return 0;
            }
        }
        if (y >= GetSystemMetrics(SM_CYSCREEN) / 2 &&
            y < GetSystemMetrics(SM_CYSCREEN) / 2 + 55) authenticate();
        return 0;
    }
    case WM_CLOSE:
        return 0;
    case WM_DESTROY:
        KillTimer(window, LOGON_TIMER);
        clear_password();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

int NovaSecureLogonMain(void)
{
    if (!load_accounts()) return 1;
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW cls = {0};
    cls.lpfnWndProc = logon_proc;
    cls.hInstance = instance;
    cls.lpszClassName = L"NovaSecureLogon";
    if (!RegisterClassW(&cls)) return 2;
    int width = GetSystemMetrics(SM_CXSCREEN), height = GetSystemMetrics(SM_CYSCREEN);
    logon_window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
                                   cls.lpszClassName, L"Sign in", WS_POPUP,
                                   0, 0, width, height, NULL, NULL, instance, NULL);
    if (!logon_window || !SetShellWindow(logon_window)) {
        if (logon_window) DestroyWindow(logon_window);
        return 3;
    }
    SetTimer(logon_window, LOGON_TIMER, 500, NULL);
    ShowWindow(logon_window, SW_SHOW);
    SetForegroundWindow(logon_window);
    SetFocus(logon_window);
    MSG msg;
    int result;
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    SecureZeroMemory(logon_password, sizeof(logon_password));
    return result < 0 ? 4 : 0;
}
