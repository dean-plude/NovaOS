#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

enum { NOVA_CTL_FOREIGN = 23, NOVA_RECT_LIVE = 2, NOVA_RECT_VISIBLE = 1 };
typedef ULONGLONG (WINAPI *NovaGuiCtl)(ULONGLONG, ULONGLONG, ULONGLONG, ULONGLONG);

typedef struct {
    RECT outer, client;
    POINT origin;
    INT32 desktop[11];
} Geometry;

static NovaGuiCtl gui_ctl;
static int inset_x, inset_y, inset_w, inset_h;
static int visible_done, hidden_done, failed;

static void marker(const char *phase, const char *event)
{
    printf("WM position fixture %s %s\n", phase, event);
    fflush(stdout);
}

static int observe(HWND wnd, Geometry *g)
{
    g->origin = (POINT){0, 0};
    return GetWindowRect(wnd, &g->outer) && GetClientRect(wnd, &g->client) &&
           ClientToScreen(wnd, &g->origin) &&
           gui_ctl(0, NOVA_CTL_FOREIGN, (ULONG_PTR)wnd, (ULONG_PTR)g->desktop) == NOVA_RECT_LIVE &&
           (DWORD)g->desktop[0] == GetCurrentProcessId();
}

static int equal_geometry(const Geometry *g, int x, int y, int w, int h, int visible)
{
    const int cx = x + inset_x, cy = y + inset_y, cw = w - inset_w, ch = h - inset_h;
    const INT32 *d = g->desktop;
    return g->outer.left == x && g->outer.top == y && g->outer.right == x + w && g->outer.bottom == y + h &&
           g->origin.x == cx && g->origin.y == cy &&
           !g->client.left && !g->client.top && g->client.right == cw && g->client.bottom == ch &&
           d[7] == x && d[8] == y && d[9] == w && d[10] == h &&
           d[3] == cx && d[4] == cy && d[5] == cw && d[6] == ch &&
           ((d[2] & NOVA_RECT_VISIBLE) != 0) == visible;
}

static int place(HWND wnd, const char *phase, int x, int y, int w, int h, int visible)
{
    marker(phase, "begin");
    BOOL ok = SetWindowPos(wnd, NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    marker(phase, ok ? "returned" : "failed");
    if (!ok) return 0;
    Geometry g = {0};
    if (!observe(wnd, &g) || !equal_geometry(&g, x, y, w, h, visible)) {
        printf("WM position fixture %s wrong geometry: "
               "public outer %ld %ld %ld %ld origin %ld %ld client %ld %ld; "
               "kernel outer %d %d %d %d client %d %d %d %d state %d\n",
               phase, (long)g.outer.left, (long)g.outer.top, (long)g.outer.right, (long)g.outer.bottom,
               (long)g.origin.x, (long)g.origin.y, (long)g.client.right, (long)g.client.bottom,
               g.desktop[7], g.desktop[8], g.desktop[9], g.desktop[10],
               g.desktop[3], g.desktop[4], g.desktop[5], g.desktop[6], g.desktop[2]);
        fflush(stdout);
        return 0;
    }
    marker(phase, "verified");
    return 1;
}

static LRESULT CALLBACK window_message(HWND wnd, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(wnd, &paint);
        HBRUSH brush = CreateSolidBrush(RGB(45, 164, 111));
        if (brush) {
            FillRect(dc, &paint.rcPaint, brush);
            DeleteObject(brush);
        }
        EndPaint(wnd, &paint);
        return 0;
    }
    if (message == WM_KEYDOWN && wp == VK_F6 && !visible_done) {
        visible_done = 1;
        failed = !place(wnd, "visible", 414, 211, 530, 363, 1);
        if (failed) PostQuitMessage(1);
        return 0;
    }
    if (message == WM_KEYDOWN && wp == VK_F7 && visible_done && !hidden_done) {
        hidden_done = 1;
        ShowWindow(wnd, SW_HIDE);
        failed = !place(wnd, "hidden", 183, 301, 413, 294, 0);
        if (failed) PostQuitMessage(1);
        else ShowWindow(wnd, SW_SHOW);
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
    enum { X = 260, Y = 180, WIDTH = 460, HEIGHT = 340 };
    gui_ctl = (NovaGuiCtl)(ULONG_PTR)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtNovaGuiCtl");
    if (!gui_ctl) return 1;

    /* Allow the host to close the native Terminal before creating the WND. */
    Sleep(5000);
    WNDCLASSA clazz = {
        .lpfnWndProc = window_message,
        .hInstance = GetModuleHandleA(NULL),
        .hCursor = LoadCursorA(NULL, IDC_ARROW),
        .lpszClassName = "NovaWmPositionFixture",
    };
    if (!RegisterClassA(&clazz)) return 1;
    HWND wnd = CreateWindowExA(0, clazz.lpszClassName, "SetWindowPos fixture (x64)", WS_OVERLAPPEDWINDOW,
                               X, Y, WIDTH, HEIGHT, NULL, NULL, clazz.hInstance, NULL);
    if (!wnd) return 1;
    ShowWindow(wnd, SW_SHOW);
    UpdateWindow(wnd);
    Geometry initial = {0};
    if (!observe(wnd, &initial)) return 1;
    inset_x = initial.origin.x - X;
    inset_y = initial.origin.y - Y;
    inset_w = WIDTH - initial.client.right;
    inset_h = HEIGHT - initial.client.bottom;
    if (inset_x < 0 || inset_y < 0 || inset_x > inset_w || inset_y > inset_h ||
        !equal_geometry(&initial, X, Y, WIDTH, HEIGHT, 1)) {
        marker("initial", "wrong geometry");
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
