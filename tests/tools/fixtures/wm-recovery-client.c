#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>

static LRESULT CALLBACK message(HWND wnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(wnd, &paint);
        HBRUSH brush = CreateSolidBrush(RGB(17, 201, 113));
        FillRect(dc, &paint.rcPaint, brush);
        DeleteObject(brush);
        EndPaint(wnd, &paint);
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == VK_F9) {
        WCHAR self[MAX_PATH];
        GetModuleFileNameW(NULL, self, MAX_PATH);
        SHELLEXECUTEINFOW info = { .cbSize = sizeof(info), .hwnd = wnd,
            .fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC,
            .lpVerb = L"runas", .lpFile = self, .lpParameters = L"child", .nShow = SW_SHOWNORMAL };
        BOOL launched = ShellExecuteExW(&info);
        printf("wmrecover: elevation result %d error %lu\n", !!launched, launched ? 0 : GetLastError());
        fflush(stdout);
        if (info.hProcess) CloseHandle(info.hProcess);
        return 0;
    }
    if (msg == WM_SYSKEYDOWN && wp == VK_F10) {
        DEVMODEW mode = { .dmSize = sizeof(mode),
            .dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL,
            .dmPelsWidth = 1024, .dmPelsHeight = 768, .dmBitsPerPel = 32 };
        printf("wmrecover: modeset requested\n");
        fflush(stdout);
        LONG result = ChangeDisplaySettingsW(&mode, CDS_UPDATEREGISTRY);
        printf("wmrecover: modeset result %ld\n", result);
        fflush(stdout);
        return 0;
    }
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(wnd, msg, wp, lp);
}

int main(int argc, char **argv)
{
    (void)argv;
    if (argc > 1) return 0;
    Sleep(5000);
    WNDCLASSW cls = { .lpfnWndProc = message, .hInstance = GetModuleHandleW(NULL),
        .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)), .lpszClassName = L"NovaRecoveryFixture" };
    if (!RegisterClassW(&cls)) return 1;
    HWND wnd = CreateWindowExW(0, cls.lpszClassName, L"Recovery fixture",
                               WS_OVERLAPPEDWINDOW, 212, 151, 400, 265,
                               NULL, NULL, cls.hInstance, NULL);
    if (!wnd) return 1;
    ShowWindow(wnd, SW_SHOW);
    UpdateWindow(wnd);
    puts("wmrecover: painted");
    fflush(stdout);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
