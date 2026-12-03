#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

enum { CTL_WINDOW_AT = 11, CTL_FOREIGN = 23, RECT_LIVE = 2, VISIBLE = 1, ACTIVE = 2 };
enum { ROOT, LOWER, UPPER, OTHER, WINDOW_COUNT };
enum { IDLE, PEER, NATIVE };
typedef LONG_PTR (WINAPI *NovaGuiCtl)(ULONG_PTR, ULONG, ULONG_PTR, PVOID);

static NovaGuiCtl gui_ctl;
static HWND windows[WINDOW_COUNT];
static INT32 gui_ids[WINDOW_COUNT];
static int stage, activations, key_checked, failed;

static const char *label(void)
{
    return stage == PEER ? "peer" : stage == NATIVE ? "native" : "setup";
}

static void marker(const char *event)
{
    printf("WM modal fixture %s %s\n", label(), event);
    fflush(stdout);
}

static void fail(const char *reason)
{
    printf("WM modal fixture detail: %s\n", reason);
    marker("failed");
    failed = 1;
    PostQuitMessage(1);
}

static INT32 window_at(int x, int y)
{
    INT32 out[4] = { x, y, 0, 0 };
    if (!gui_ctl(0, CTL_WINDOW_AT, 0, out) || (DWORD)out[1] != GetCurrentProcessId()) return 0;
    return out[0];
}

static int window_state(HWND wnd)
{
    INT32 out[11] = {0};
    if (gui_ctl(0, CTL_FOREIGN, (ULONG_PTR)wnd, out) != RECT_LIVE ||
        (DWORD)out[0] != GetCurrentProcessId())
        return -1;
    return out[2];
}

static int binding(int active, int top_owned)
{
    if (IsWindowEnabled(windows[ROOT]) || !IsWindowEnabled(windows[LOWER]) ||
        !IsWindowEnabled(windows[UPPER]) || GetWindow(windows[LOWER], GW_OWNER) != windows[ROOT] ||
        GetWindow(windows[UPPER], GW_OWNER) != windows[ROOT])
        return 0;
    if (GetActiveWindow() != windows[active] || GetForegroundWindow() != windows[active] ||
        GetFocus() != windows[active])
        return 0;
    for (int i = 0; i < WINDOW_COUNT; i++)
        if (window_state(windows[i]) != (VISIBLE | (i == active ? ACTIVE : 0))) return 0;
    return window_at(350, 395) == gui_ids[ROOT] && window_at(995, 400) == gui_ids[top_owned];
}

static LRESULT CALLBACK window_message(HWND wnd, UINT message, WPARAM wp, LPARAM lp)
{
    int expected = stage == PEER ? UPPER : LOWER;
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(wnd, &paint);
        COLORREF color = wnd == windows[ROOT] ? RGB(42, 59, 82) :
                         wnd == windows[LOWER] ? RGB(28, 107, 196) :
                         wnd == windows[UPPER] ? RGB(36, 157, 90) : RGB(145, 77, 148);
        HBRUSH brush = CreateSolidBrush(color);
        if (brush) {
            FillRect(dc, &paint.rcPaint, brush);
            DeleteObject(brush);
        }
        EndPaint(wnd, &paint);
        return 0;
    }
    case WM_ACTIVATE:
        if (stage && LOWORD(wp) != WA_INACTIVE && wnd != windows[OTHER]) {
            activations++;
            if (wnd != windows[expected] || activations != 1) fail("wrong or repeated active target");
            else marker(expected == UPPER ? "activated upper" : "activated lower");
        }
        break;
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP:
    case WM_NCLBUTTONDOWN: case WM_NCLBUTTONUP: case WM_NCRBUTTONDOWN: case WM_NCRBUTTONUP:
        if (stage) { fail("disabled-frame press leaked a mouse message"); return 0; }
        break;
    case WM_KEYDOWN:
        if (wp == VK_F9 && stage && !key_checked) {
            if (wnd != windows[expected] || activations != 1 || !binding(expected, expected))
                fail("wrong keyboard recipient, focus or stack");
            else {
                key_checked = 1;
                marker("keyboard verified");
            }
            return 0;
        }
        if (wp == VK_F7 && stage == PEER && key_checked) {
            if (wnd != windows[UPPER]) { fail("wrong reset recipient"); return 0; }
            stage = IDLE;
            if (!BringWindowToTop(windows[LOWER]) || !BringWindowToTop(windows[OTHER])) {
                fail("could not reorder the owned pair and restore the unrelated foreground");
                return 0;
            }
            SetFocus(windows[OTHER]);
            stage = NATIVE;
            activations = key_checked = 0;
            if (!binding(OTHER, LOWER)) fail("wrong native starting state");
            else marker("armed");
            return 0;
        }
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(wnd, message, wp, lp);
}

int main(void)
{
    gui_ctl = (NovaGuiCtl)(ULONG_PTR)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtNovaGuiCtl");
    if (!gui_ctl) return 1;

    /* Let the automation close the native Terminal before opening our windows. */
    Sleep(5000);
    WNDCLASSA clazz = {
        .lpfnWndProc = window_message, .hInstance = GetModuleHandleA(NULL),
        .hCursor = LoadCursorA(NULL, IDC_ARROW), .lpszClassName = "NovaWmModalFixture",
    };
    if (!RegisterClassA(&clazz)) return 1;

    static const struct { const char *title; int x, y, width, height; } layout[] = {
        { "Modal fixture root", 240, 160, 690, 480 },
        { "Modal fixture lower owned target", 660, 240, 420, 240 },
        { "Modal fixture upper owned target", 710, 320, 420, 260 },
        { "Modal fixture unrelated foreground", 1250, 190, 370, 300 },
    };
    for (int i = 0; i < WINDOW_COUNT; i++) {
        HWND owner = i == LOWER || i == UPPER ? windows[ROOT] : NULL;
        windows[i] = CreateWindowExA(0, clazz.lpszClassName, layout[i].title, WS_OVERLAPPEDWINDOW,
                                     layout[i].x, layout[i].y, layout[i].width, layout[i].height,
                                     owner, NULL, clazz.hInstance, NULL);
        if (!windows[i]) { fail("window creation"); return 1; }
        ShowWindow(windows[i], SW_SHOW);
        UpdateWindow(windows[i]);
    }
    EnableWindow(windows[ROOT], FALSE);
    if (!BringWindowToTop(windows[OTHER])) { fail("could not establish unrelated foreground"); return 1; }
    SetFocus(windows[OTHER]);
    gui_ids[ROOT] = window_at(350, 395);
    gui_ids[LOWER] = window_at(1000, 270);
    gui_ids[UPPER] = window_at(1100, 500);
    gui_ids[OTHER] = window_at(1400, 350);
    for (int i = 0; i < WINDOW_COUNT; i++) {
        if (!gui_ids[i]) { fail("window hit-test probe"); return 1; }
        for (int j = 0; j < i; j++)
            if (gui_ids[j] == gui_ids[i]) { fail("repeated window hit-test ID"); return 1; }
    }
    stage = PEER;
    if (!binding(OTHER, UPPER)) { fail("wrong peer starting state"); return 1; }
    marker("armed");

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return failed;
}
