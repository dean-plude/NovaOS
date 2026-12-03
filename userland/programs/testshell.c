/* Minimal, replaceable desktop shell used by the M7 integration replay. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>

typedef BOOL (WINAPI *RegisterShellWindow)(HWND);
enum { LAUNCH = 100 };

static void launch_client(HWND launcher)
{
    WCHAR command[] = L"winhello.exe";
    STARTUPINFOW startup = { .cb = sizeof(startup) };
    PROCESS_INFORMATION process;
    if (!CreateProcessW(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL,
                        &startup, &process)) {
        MessageBoxW(launcher, L"Could not start WinHello.", L"Test Shell", MB_OK | MB_ICONERROR);
        return;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}

static LRESULT CALLBACK desktop_proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(window, &paint);
        HBRUSH brush = CreateSolidBrush(RGB(18, 62, 74));
        if (brush) {
            FillRect(dc, &paint.rcPaint, brush);
            DeleteObject(brush);
        }
        EndPaint(window, &paint);
        return 0;
    }
    if (message == WM_DISPLAYCHANGE) {
        SetWindowPos(window, NULL, 0, 0, GetSystemMetrics(SM_CXSCREEN),
                     GetSystemMetrics(SM_CYSCREEN), SWP_NOACTIVATE | SWP_NOZORDER);
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

static LRESULT CALLBACK launcher_proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_COMMAND && LOWORD(wp) == LAUNCH && HIWORD(wp) == BN_CLICKED) {
        launch_client(window);
        return 0;
    }
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR command, int show)
{
    (void)previous;
    (void)command;
    (void)show;
    const WCHAR desktop_class[] = L"NovaTestShellDesktop";
    const WCHAR launcher_class[] = L"NovaTestShellLauncher";
    WNDCLASSW surface = { .lpfnWndProc = desktop_proc, .hInstance = instance,
                          .lpszClassName = desktop_class };
    WNDCLASSW launcher = { .lpfnWndProc = launcher_proc, .hInstance = instance,
                           .hbrBackground = (HBRUSH)(COLOR_WINDOW + 1),
                           .lpszClassName = launcher_class };
    if (!RegisterClassW(&surface) || !RegisterClassW(&launcher)) return 1;

    HWND desktop = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, desktop_class, L"",
                                   WS_POPUP, 0, 0, GetSystemMetrics(SM_CXSCREEN),
                                   GetSystemMetrics(SM_CYSCREEN), NULL, NULL, instance, NULL);
    RegisterShellWindow register_shell = NULL;
    FARPROC entry = GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetShellWindow");
    /* FARPROC and the documented USER entry point use the same pointer ABI. */
    _Static_assert(sizeof(register_shell) == sizeof(entry), "USER entry point width");
    memcpy(&register_shell, &entry, sizeof(register_shell));
    if (!desktop || !register_shell || !register_shell(desktop)) return 2;
    ShowWindow(desktop, SW_SHOWNOACTIVATE);
    UpdateWindow(desktop);

    HWND panel = CreateWindowExW(0, launcher_class, L"Test Shell Launcher",
                                 WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                                 16, 16, 235, 102, NULL, NULL, instance, NULL);
    if (!panel || !CreateWindowExW(0, L"BUTTON", L"Open WinHello",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                   12, 10, 180, 36, panel, (HMENU)(INT_PTR)LAUNCH, instance, NULL)) {
        DestroyWindow(desktop);
        return 3;
    }
    ShowWindow(panel, SW_SHOWNOACTIVATE);
    UpdateWindow(panel);

    MSG message;
    BOOL next;
    while ((next = GetMessageW(&message, NULL, 0, 0)) > 0) {
        if (!IsDialogMessageW(panel, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    DestroyWindow(desktop);
    return next < 0;
}
