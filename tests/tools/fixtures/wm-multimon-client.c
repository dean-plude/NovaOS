#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#ifdef NOVA_NATIVE_SHELL_REPLAY
#define TEST_EXECUTABLE "C:\\Programs\\wmmulti.exe"
static void trace(const char *format, ...)
{
    char text[256];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    OutputDebugStringA(text);
}
#define printf(...) trace(__VA_ARGS__)
#else
#define TEST_EXECUTABLE "C:\\Tests\\wmmulti.exe"
#endif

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
    const char *phase = argc == 2 ? argv[1] : NULL;
#ifdef NOVA_NATIVE_SHELL_REPLAY
    if (!phase) phase = NOVA_NATIVE_SHELL_REPLAY;
#endif
    if (!phase) return 1;
    BOOL left = !strcmp(phase, "pair-left") || !strcmp(phase, "secondary-left");
    if (!strcmp(phase, "pair") || !strcmp(phase, "pair-left")) {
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
        char start[] = TEST_EXECUTABLE " primary";
        char above[] = TEST_EXECUTABLE " secondary";
        char beside[] = TEST_EXECUTABLE " secondary-left";
        return launch(start) && launch(left ? beside : above) ? 0 : 1;
    }
    int primary = !strcmp(phase, "primary");
    if (!primary && !left && strcmp(phase, "secondary")) return 1;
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
    printf("WM monitors fixture %s painted at %ld,%ld\n", phase, (long)r.left, (long)r.top);
    fflush(stdout);
    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return 0;
}
