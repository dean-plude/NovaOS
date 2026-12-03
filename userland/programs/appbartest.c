/* Exercise canonical app-bar positioning and HWND-owned cleanup. */
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>

#define BAR_EVENT (WM_APP + 32)

static unsigned changes;

static LRESULT CALLBACK TestWindow(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == BAR_EVENT && wp == ABN_POSCHANGED) {
        ++changes;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static BOOL work_top(HMONITOR monitor, LONG expected)
{
    MONITORINFO info = {.cbSize = sizeof(info)};
    return GetMonitorInfoW(monitor, &info) && info.rcWork.top == expected;
}

int main(void)
{
    const LONG first_height = 24, second_height = 16;
    const LPCWSTR class_name = L"NovaAppBarTest";
    WNDCLASSW cls = {.lpfnWndProc = TestWindow, .lpszClassName = class_name};
    MONITORINFO initial = {.cbSize = sizeof(initial)};
    HMONITOR monitor = MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY);
    HWND first = NULL, second = NULL;
    const char *failure = "create app-bar windows";
    if (!RegisterClassW(&cls) || !GetMonitorInfoW(monitor, &initial)) goto done;
    first = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, class_name, L"", WS_POPUP,
                            0, 0, 1, 1, NULL, NULL, NULL, NULL);
    second = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, class_name, L"", WS_POPUP,
                             0, 0, 1, 1, NULL, NULL, NULL, NULL);
    if (!first || !second) goto done;
    LONG base = initial.rcWork.top;
    APPBARDATA a = {sizeof(a), first, BAR_EVENT, ABE_TOP, initial.rcMonitor, 0};
    APPBARDATA b = {sizeof(b), second, BAR_EVENT, ABE_TOP, initial.rcMonitor, 0};
    a.rc.bottom = a.rc.top + first_height;
    b.rc.bottom = b.rc.top + second_height;

    failure = "register and query first reservation";
    if (!SHAppBarMessage(ABM_NEW, &a) || SHAppBarMessage(ABM_NEW, &a) ||
        !SHAppBarMessage(ABM_QUERYPOS, &a) || a.rc.top != base ||
        !work_top(monitor, base)) goto done;

    failure = "commit stacked reservations";
    if (!SHAppBarMessage(ABM_SETPOS, &a) || !work_top(monitor, base + first_height) ||
        !SHAppBarMessage(ABM_NEW, &b) || !SHAppBarMessage(ABM_SETPOS, &b) ||
        b.rc.top != base + first_height ||
        !work_top(monitor, base + first_height + second_height)) goto done;

    failure = "retain positions across requery";
    if (!SHAppBarMessage(ABM_SETPOS, &a) || a.rc.top != base ||
        !work_top(monitor, base + first_height + second_height)) goto done;

    MSG msg;
    while (PeekMessageW(&msg, first, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    failure = "notify the existing bar and explicitly remove the second";
    if (!changes || !SHAppBarMessage(ABM_REMOVE, &b) ||
        !work_top(monitor, base + first_height)) goto done;

    failure = "restore work area after HWND destruction";
    DestroyWindow(first);
    first = NULL;
    if (!work_top(monitor, base)) goto done;
    failure = NULL;

done:
    if (second) DestroyWindow(second);
    if (first) DestroyWindow(first);
    if (failure) {
        printf("appbartest: failed to %s\n", failure);
        return 1;
    }
    printf("appbartest: reservations and HWND cleanup passed\n");
    return 0;
}
