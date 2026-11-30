#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

static COLORREF color;

static LRESULT CALLBACK paint(HWND wnd, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_PAINT) {
        PAINTSTRUCT state;
        HDC dc = BeginPaint(wnd, &state);
        HBRUSH brush = CreateSolidBrush(color);
        FillRect(dc, &state.rcPaint, brush);
        DeleteObject(brush);
        EndPaint(wnd, &state);
        return 0;
    }
    if (message == WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcA(wnd, message, wp, lp);
}

static int launch(char *args)
{
    STARTUPINFOA info = {.cb = sizeof(info)};
    PROCESS_INFORMATION process;
    if (!CreateProcessA(NULL, args, NULL, NULL, FALSE, 0, NULL, NULL, &info, &process))
        return 0;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return 1;
}

int main(int argc, char **argv)
{
    if (argc != 2) return 1;
    BOOL left = !strcmp(argv[1], "pair-left") || !strcmp(argv[1], "secondary-left");
    if (!strcmp(argv[1], "pair") || (left && !strcmp(argv[1], "pair-left"))) {
        DEVMODEA primary = {
            .dmSize = sizeof(primary), .dmFields = DM_PELSWIDTH | DM_PELSHEIGHT,
            .dmPelsWidth = 1280, .dmPelsHeight = 800,
        };
        LONG first = ChangeDisplaySettingsExA(NULL, &primary, NULL, 0, NULL);
        printf("WM monitors fixture primary mode: %ld\n", (long)first);
        if (first != DISP_CHANGE_SUCCESSFUL) return 1;

        DEVMODEA mode = {
            .dmSize = sizeof(mode), .dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_POSITION,
            .dmPelsWidth = 2560, .dmPelsHeight = 1600,
        };
        if (left) mode.dmPosition.x = -1280;
        else mode.dmPosition.y = -800;
        LONG code = ChangeDisplaySettingsExA("\\\\.\\DISPLAY2", &mode, NULL, 0, NULL);
        printf("WM monitors fixture ChangeDisplaySettingsEx: %ld\n", (long)code);
        fflush(stdout);
        if (code != DISP_CHANGE_SUCCESSFUL) return 1;
        Sleep(4000);
        char start[] = "C:\\Tests\\wmmulti.exe primary";
        char above[] = "C:\\Tests\\wmmulti.exe secondary";
        char beside[] = "C:\\Tests\\wmmulti.exe secondary-left";
        return launch(start) && launch(left ? beside : above) ? 0 : 1;
    }
    int primary = !strcmp(argv[1], "primary");
    if (!primary && !left && strcmp(argv[1], "secondary")) return 1;
    int x = left ? -1040 : 240;
    int y = primary || left ? 155 : -645;
    color = primary ? RGB(155, 65, 180) : RGB(45, 168, 92);
    WNDCLASSA clazz = {
        .lpfnWndProc = paint, .hInstance = GetModuleHandleA(NULL),
        .hCursor = LoadCursorA(NULL, IDC_ARROW), .lpszClassName = "NovaWmTwoHead",
    };
    if (!RegisterClassA(&clazz)) return 1;
    HWND wnd = CreateWindowExA(0, clazz.lpszClassName, primary ? "1x primary test" : "2x secondary test",
                               WS_OVERLAPPEDWINDOW, x, y, 485, 280,
                               NULL, NULL, clazz.hInstance, NULL);
    if (!wnd) return 1;
    ShowWindow(wnd, SW_SHOW);
    if (!primary && !SetWindowPos(wnd, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER)) return 1;
    UpdateWindow(wnd);
    RECT r;
    if (!GetWindowRect(wnd, &r) || r.left != x || r.top != y) return 1;
    printf("WM monitors fixture %s painted at %ld,%ld\n", argv[1], (long)r.left, (long)r.top);
    fflush(stdout);
    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return 0;
}
