#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

static int front, repainted, close_test;
static HWND popup;
static const RECT repaint_patch = { 220, 130, 252, 154 };

static void report(const char *message)
{
    puts(message);
    fflush(stdout);
}

static void fill(HDC dc, const RECT *rect, COLORREF color)
{
    HBRUSH brush = CreateSolidBrush(color);
    if (brush) {
        FillRect(dc, rect, brush);
        DeleteObject(brush);
    }
}

static LRESULT CALLBACK popup_message(HWND wnd, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(wnd, &paint);
        fill(dc, &paint.rcPaint, RGB(70, 55, 210));
        EndPaint(wnd, &paint);
        return 0;
    }
    return DefWindowProcA(wnd, message, wp, lp);
}

static LRESULT CALLBACK window_message(HWND wnd, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(wnd, &paint);
        fill(dc, &paint.rcPaint, front ? RGB(60, 180, 80) : RGB(25, 100, 195));
        RECT accent = { 20, 20, 150, 100 };
        RECT clipped;
        if (IntersectRect(&clipped, &paint.rcPaint, &accent))
            fill(dc, &clipped, front ? RGB(235, 200, 60) : RGB(215, 75, 90));
        if (front && repainted && IntersectRect(&clipped, &paint.rcPaint, &repaint_patch))
            fill(dc, &clipped, RGB(148, 48, 217));
        EndPaint(wnd, &paint);
        return 0;
    }
    if (message == WM_KEYDOWN && front && wp == VK_F2 && !popup) {
        popup = CreateWindowExA(WS_EX_TOOLWINDOW, "NovaWmScenePopup", "", WS_POPUP,
                               735, 460, 220, 140, wnd, NULL, GetModuleHandleA(NULL), NULL);
        if (popup) {
            ShowWindow(popup, SW_SHOWNOACTIVATE);
            UpdateWindow(popup);
            report("WM scene fixture popup opened");
        }
        return 0;
    }
    if (message == WM_KEYDOWN && front && wp == VK_F3 && popup) {
        if (DestroyWindow(popup)) report("WM scene fixture popup closed");
        popup = NULL;
        return 0;
    }
    if (message == WM_KEYDOWN && wp == VK_F4) {
        SetCapture(wnd);
        if (GetCapture() == wnd) report("WM scene fixture capture acquired");
        return 0;
    }
    if (message == WM_KEYDOWN && wp == VK_F5) {
        if (ReleaseCapture() && !GetCapture()) report("WM scene fixture capture released");
        return 0;
    }
    if (message == WM_LBUTTONDOWN) {
        report(front ? "WM scene fixture front received left down" : "WM scene fixture back received left down");
        return 0;
    }
    if (message == WM_RBUTTONDOWN || message == WM_RBUTTONUP) {
        if (((wp & MK_RBUTTON) != 0) != (message == WM_RBUTTONDOWN)) {
            report("WM scene fixture invalid right button mask");
        } else if (message == WM_RBUTTONDOWN) {
            report(front ? "WM scene fixture front received right down" : "WM scene fixture back received right down");
        } else {
            report(front ? "WM scene fixture front received right up" : "WM scene fixture back received right up");
        }
        return 0;
    }
    if (message == WM_KEYDOWN && wp == VK_F11) {
        report(front ? "WM scene fixture front received F11" : "WM scene fixture back received F11");
        return 0;
    }
    if (message == WM_KEYDOWN && !front && wp == VK_F9) {
        report("WM scene fixture back received F9");
        return 0;
    }
    if (message == WM_KEYDOWN && front && wp == VK_F8 && !repainted) {
        repainted = 1;
        report("WM scene fixture repaint requested");
        if (InvalidateRect(wnd, &repaint_patch, FALSE) && UpdateWindow(wnd))
            report("WM scene fixture repainted");
        else
            report("WM scene fixture repaint failed");
        return 0;
    }
    if (message == WM_KEYDOWN && front && (wp == VK_F6 || wp == VK_F7)) {
        int resize = wp == VK_F7;
        UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | (resize ? SWP_NOMOVE : SWP_NOSIZE);
        if (!SetWindowPos(wnd, NULL, 565, 340, 590, 405, flags)) {
            report("WM scene fixture SetWindowPos failed");
            return 0;
        }
        InvalidateRect(wnd, NULL, FALSE);
        UpdateWindow(wnd);
        report(resize ? "WM scene fixture resized" : "WM scene fixture moved");
        return 0;
    }
    if (message == WM_KEYDOWN && wp == VK_F12) {
        close_test = 1;
        report(front ? "WM scene fixture front close armed" : "WM scene fixture back close armed");
        return 0;
    }
    if (close_test && message == WM_SYSCOMMAND && (wp & 0xFFF0) == SC_CLOSE) {
        report((wp == SC_CLOSE && !lp) ? "WM scene fixture received exact SC_CLOSE" :
                                        "WM scene fixture received malformed SC_CLOSE");
        if (close_test == 1) {
            close_test = 2;
            report("WM scene fixture vetoed SC_CLOSE");
            return 0;
        }
    }
    if (close_test && message == WM_CLOSE)
        report("WM scene fixture received WM_CLOSE");
    if (message == WM_DESTROY) {
        if (close_test) report("WM scene fixture destroyed after close");
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(wnd, message, wp, lp);
}

static int launch(char *command)
{
    STARTUPINFOA info = { .cb = sizeof(info) };
    PROCESS_INFORMATION process;
    if (!CreateProcessA(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &info, &process))
        return 0;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return 1;
}

int main(int argc, char **argv)
{
    if (argc != 2) return 1;
    if (!strcmp(argv[1], "pair")) {
        /* The host closes the native Terminal before either client creates
         * a window. Leave time for Alt+F4 to reach the emulated keyboard. */
        Sleep(5000);
        char back[] = "C:\\Tests\\wmscene64.exe back";
        char forward[] = "C:\\Tests\\wmscene32.exe front";
        if (!launch(back)) return 1;
        Sleep(2000);
        return launch(forward) ? 0 : 1;
    }
    front = !strcmp(argv[1], "front");
    if (!front && strcmp(argv[1], "back")) return 1;
    WNDCLASSA clazz = {
        .lpfnWndProc = window_message,
        .hInstance = GetModuleHandleA(NULL),
        .hCursor = LoadCursorA(NULL, IDC_ARROW),
        .lpszClassName = "NovaWmSceneFixture",
    };
    if (!RegisterClassA(&clazz)) return 1;
    WNDCLASSA popup_class = clazz;
    popup_class.lpfnWndProc = popup_message;
    popup_class.lpszClassName = "NovaWmScenePopup";
    if (front && !RegisterClassA(&popup_class)) return 1;
    HWND wnd = CreateWindowExA(0, clazz.lpszClassName,
                               front ? "WM scene front (x86)" : "WM scene back (x64)",
                               WS_OVERLAPPEDWINDOW, front ? 405 : 240, front ? 255 : 155,
                               510, 330, NULL, NULL, clazz.hInstance, NULL);
    if (!wnd) return 1;
    ShowWindow(wnd, SW_SHOW);
    UpdateWindow(wnd);
    report(front ? "WM scene fixture front painted" : "WM scene fixture back painted");
    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return 0;
}
