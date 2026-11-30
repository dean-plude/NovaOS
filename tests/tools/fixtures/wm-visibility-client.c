#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

enum { NOVA_CTL_FOREIGN = 23, NOVA_VISIBLE = 1, NOVA_ACTIVE = 2, NOVA_MINIMIZED = 4 };
enum { SETPOS_HIDE = -1 };
typedef ULONGLONG (WINAPI *NovaGuiCtl)(ULONGLONG, ULONGLONG, ULONGLONG, ULONGLONG);

static NovaGuiCtl gui_ctl;
static HWND source, successor;
static const char *phase;
static int failed, key_checked, steps;

static void report(const char *name, const char *state)
{
    printf("WM visibility fixture %s %s\n", name, state);
    fflush(stdout);
}

static int live_flags(HWND wnd)
{
    INT32 info[11] = {0};
    if (gui_ctl(0, NOVA_CTL_FOREIGN, (ULONG_PTR)wnd, (ULONG_PTR)info) != 2 ||
        (DWORD)info[0] != GetCurrentProcessId())
        return -1;
    return info[2];
}

static void fail(const char *name)
{
    report(name, "failed");
    failed = 1;
    PostQuitMessage(1);
}

static void remove_foreground(const char *name, int mode)
{
    report(name, "begin");
    BOOL ok = mode == SETPOS_HIDE ? SetWindowPos(source, NULL, 0, 0, 0, 0,
                                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_HIDEWINDOW)
                        : ShowWindow(source, mode);
    report(name, ok ? "returned" : "rejected");
    int old_flags = live_flags(source), new_flags = live_flags(successor);
    int minimized = mode == SW_MINIMIZE;
    if (!ok || IsWindowVisible(source) || !!IsIconic(source) != minimized ||
        old_flags != (minimized ? NOVA_VISIBLE | NOVA_MINIMIZED : 0) ||
        new_flags != (NOVA_VISIBLE | NOVA_ACTIVE)) {
        printf("WM visibility fixture flags: previous %d successor %d expected minimized %d\n",
               old_flags, new_flags, minimized);
        fflush(stdout);
        fail(name);
        return;
    }
    phase = name;
    key_checked = 0;
    steps++;
    report(name, "verified");
}

static LRESULT CALLBACK window_message(HWND wnd, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(wnd, &paint);
        HBRUSH brush = CreateSolidBrush(wnd == source ? RGB(38, 163, 116) : RGB(29, 98, 170));
        if (brush) {
            FillRect(dc, &paint.rcPaint, brush);
            DeleteObject(brush);
        }
        EndPaint(wnd, &paint);
        return 0;
    }
    if (message == WM_KEYDOWN && wp == VK_F6 && steps == 0) {
        if (wnd == source) remove_foreground("hide", SW_HIDE);
        else fail("hide");
        return 0;
    }
    if (message == WM_KEYDOWN && wp == VK_F7 && steps && key_checked) {
        if (wnd != successor) { fail("restore"); return 0; }
        ShowWindow(source, IsIconic(source) ? SW_RESTORE : SW_SHOW);
        UpdateWindow(source);
        if (IsWindowVisible(source) && !IsIconic(source) && live_flags(source) == (NOVA_VISIBLE | NOVA_ACTIVE))
            report("restore", "verified");
        else
            fail("restore");
        return 0;
    }
    if (message == WM_KEYDOWN && wp == VK_F8 && steps == 1) {
        if (wnd == source) remove_foreground("minimize", SW_MINIMIZE);
        else fail("minimize");
        return 0;
    }
    if (message == WM_KEYDOWN && wp == VK_F11 && steps == 2) {
        if (wnd == source) remove_foreground("setpos", SETPOS_HIDE);
        else fail("setpos");
        return 0;
    }
    if (message == WM_KEYDOWN && wp == VK_F9 && phase && !key_checked) {
        if (wnd != successor) fail(phase);
        else report(phase, "keyboard verified");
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
    /* Give the host time to close the Terminal before creating these windows. */
    Sleep(5000);
    WNDCLASSA clazz = {
        .lpfnWndProc = window_message,
        .hInstance = GetModuleHandleA(NULL),
        .hCursor = LoadCursorA(NULL, IDC_ARROW),
        .lpszClassName = "NovaWmVisibilityFixture",
    };
    if (!RegisterClassA(&clazz)) return 1;
    successor = CreateWindowExA(0, clazz.lpszClassName, "Visibility fixture (successor)", WS_OVERLAPPEDWINDOW,
                                240, 155, 510, 330, NULL, NULL, clazz.hInstance, NULL);
    source = CreateWindowExA(0, clazz.lpszClassName, "Visibility fixture (source)", WS_OVERLAPPEDWINDOW,
                             405, 255, 510, 330, NULL, NULL, clazz.hInstance, NULL);
    if (!source || !successor) return 1;
    ShowWindow(successor, SW_SHOW);
    ShowWindow(source, SW_SHOW);
    UpdateWindow(successor);
    UpdateWindow(source);
    if (live_flags(source) != (NOVA_VISIBLE | NOVA_ACTIVE) || live_flags(successor) != NOVA_VISIBLE)
        return 1;
    report("initial", "ready");
    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return failed;
}
