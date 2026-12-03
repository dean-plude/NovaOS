#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

enum {
    NOVA_CTL_WINDOW_AT = 11,
    NOVA_CTL_FOREIGN = 23,
    NOVA_RECT_LIVE = 2,
    NOVA_STATE_VISIBLE = 1,
    NOVA_STATE_ACTIVE = 2,
};
typedef ULONGLONG (WINAPI *NovaGuiCtl)(ULONGLONG, ULONGLONG, ULONGLONG, ULONGLONG);

static NovaGuiCtl gui_ctl;
static HWND ordinary, companion;
static INT32 ordinary_id, companion_id;
static int stage, key_checked, failed;

static void marker(const char *phase, const char *event)
{
    printf("WM activation fixture %s %s\n", phase, event);
    fflush(stdout);
}

static INT32 window_at(INT32 x, INT32 y)
{
    /* CTL_WINDOW_AT overwrites the same buffer with the live GUI ID and PID. */
    INT32 inout[4] = {x, y, 0, 0};
    if (!gui_ctl(0, NOVA_CTL_WINDOW_AT, 0, (ULONG_PTR)inout) ||
        (DWORD)inout[1] != GetCurrentProcessId())
        return 0;
    return inout[0];
}

static int window_state(HWND wnd)
{
    INT32 result[11] = {0};
    if (gui_ctl(0, NOVA_CTL_FOREIGN, (ULONG_PTR)wnd, (ULONG_PTR)result) != NOVA_RECT_LIVE ||
        (DWORD)result[0] != GetCurrentProcessId())
        return -1;
    return result[2];
}

static int verify_binding(HWND target, HWND other, INT32 target_id)
{
    HWND fg = GetForegroundWindow(), active = GetActiveWindow(), focus = GetFocus();
    int state = window_state(target), old = window_state(other);
    INT32 hit = window_at(580, 365);
    if (fg == target && active == target && focus == target &&
        state == (NOVA_STATE_VISIBLE | NOVA_STATE_ACTIVE) && old == NOVA_STATE_VISIBLE &&
        hit == target_id)
        return 1;

    printf("WM activation fixture incorrect binding: expected %p got foreground %p active %p focus %p, "
           "kernel target state %d other state %d, overlap ID %d expected %d\n",
           (void *)target, (void *)fg, (void *)active, (void *)focus, state, old, hit, target_id);
    fflush(stdout);
    return 0;
}

static void fail(const char *phase)
{
    marker(phase, "failed");
    failed = 1;
    PostQuitMessage(1);
}

static void activate(const char *phase, HWND target, HWND other, INT32 id, int native)
{
    marker(phase, "begin");
    BOOL ok = native ? BringWindowToTop(target) : SetForegroundWindow(target);
    marker(phase, ok ? "returned" : "rejected");
    if (!ok || !verify_binding(target, other, id)) fail(phase);
    else marker(phase, "verified");
}

static LRESULT CALLBACK window_message(HWND wnd, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(wnd, &paint);
        HBRUSH brush = CreateSolidBrush(wnd == companion ? RGB(37, 97, 181) : RGB(46, 169, 103));
        if (brush) {
            FillRect(dc, &paint.rcPaint, brush);
            DeleteObject(brush);
        }
        EndPaint(wnd, &paint);
        return 0;
    }
    if (message == WM_KEYDOWN && wp == VK_F6 && !stage) {
        if (wnd != companion) { fail("visible"); return 0; }
        stage = 1;
        activate("visible", ordinary, companion, ordinary_id, 0);
        return 0;
    }
    if (message == WM_KEYDOWN && wp == VK_F7 && stage == 1 && key_checked) {
        if (wnd != ordinary) { fail("native"); return 0; }
        SetCapture(wnd);
        if (GetCapture() != wnd) { fail("native"); return 0; }
        stage = 2;
        key_checked = 0;
        activate("native", companion, ordinary, companion_id, 1);
        if (GetCapture() && !ReleaseCapture()) fail("native");
        return 0;
    }
    if (message == WM_KEYDOWN && wp == VK_F9 && stage && !key_checked) {
        const char *phase = stage == 1 ? "visible" : "native";
        HWND expected = stage == 1 ? ordinary : companion;
        if (wnd != expected) fail(phase);
        else marker(phase, "keyboard verified");
        key_checked = 1;
        return 0;
    }
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(wnd, message, wp, lp);
}

int main(void)
{
    gui_ctl = (NovaGuiCtl)(ULONG_PTR)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtNovaGuiCtl");
    if (!gui_ctl) return 1;
    /* Let the host close the native Terminal before creating our windows. */
    Sleep(5000);
    WNDCLASSA clazz = {
        .lpfnWndProc = window_message,
        .hInstance = GetModuleHandleA(NULL),
        .hCursor = LoadCursorA(NULL, IDC_ARROW),
        .lpszClassName = "NovaWmActivationFixture",
    };
    if (!RegisterClassA(&clazz)) return 1;
    ordinary = CreateWindowExA(0, clazz.lpszClassName, "Foreground fixture (ordinary)", WS_OVERLAPPEDWINDOW,
                               300, 190, 490, 310, NULL, NULL, clazz.hInstance, NULL);
    companion = CreateWindowExA(0, clazz.lpszClassName, "Foreground fixture (companion)",
                              WS_OVERLAPPEDWINDOW, 515, 255, 490, 310, NULL, NULL, clazz.hInstance, NULL);
    if (!ordinary || !companion) return 1;
    ShowWindow(ordinary, SW_SHOW);
    ShowWindow(companion, SW_SHOW);
    UpdateWindow(ordinary);
    UpdateWindow(companion);
    if (!SetForegroundWindow(companion)) return 1;
    SetFocus(companion);
    ordinary_id = window_at(360, 300);
    companion_id = window_at(900, 350);
    if (!ordinary_id || !companion_id || ordinary_id == companion_id ||
        !verify_binding(companion, ordinary, companion_id)) {
        marker("initial", "wrong binding");
        return 1;
    }
    marker("initial", "ready");
    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return failed;
}
