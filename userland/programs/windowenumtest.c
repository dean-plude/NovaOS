#include <stdio.h>
#include <windows.h>

static const WCHAR window_class[] = L"NovaWindowEnumTest";

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static int child(void)
{
    WNDCLASSW cls = {.lpfnWndProc = window_proc, .lpszClassName = window_class};
    if (!RegisterClassW(&cls)) return 1;
    HWND window = CreateWindowExW(0, window_class, L"Window enumeration test",
                                  WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                  80, 80, 240, 120, NULL, NULL, NULL, NULL);
    if (!window) return 1;
    HWND owned = CreateWindowExW(WS_EX_NOACTIVATE, window_class, L"Owned popup", WS_POPUP | WS_VISIBLE,
                                 120, 120, 120, 60, window, NULL, NULL, NULL);
    if (!owned) { DestroyWindow(window); return 1; }
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) DispatchMessageW(&msg);
    return 0;
}

typedef struct {
    DWORD pid;
    HWND hwnd, owner;
} Search;

static BOOL CALLBACK find_process_window(HWND hwnd, LPARAM cookie)
{
    Search *search = (Search *)cookie;
    DWORD pid = 0;
    if (GetWindowThreadProcessId(hwnd, &pid) && pid == search->pid && IsWindowVisible(hwnd)) {
        HWND owner = GetWindow(hwnd, GW_OWNER);
        if (owner) search->owner = owner;
        else search->hwnd = hwnd;
        if (search->hwnd && search->owner) return FALSE;
    }
    return TRUE;
}

static BOOL ordinary_process_cannot_register_desktop(void)
{
    WNDCLASSW cls = {.lpfnWndProc = DefWindowProcW, .lpszClassName = window_class};
    if (!RegisterClassW(&cls)) return FALSE;
    HWND window = CreateWindowExW(WS_EX_NOACTIVATE, window_class, L"", WS_POPUP,
                                  0, 0, 1, 1, NULL, NULL, NULL, NULL);
    if (!window) return FALSE;
    HWND shell = GetShellWindow();
    BOOL denied = !RegisterDesktopWindow(window) && GetShellWindow() == shell;
    DestroyWindow(window);
    return denied;
}

int main(int argc, char **argv)
{
    (void)argv;
    if (argc > 1) return child();
    if (!ordinary_process_cannot_register_desktop()) {
        puts("windowenumtest: ordinary process unexpectedly registered as desktop");
        return 1;
    }

    char self[MAX_PATH], command[MAX_PATH + 16];
    STARTUPINFOA startup = {.cb = sizeof(startup)};
    PROCESS_INFORMATION process;
    if (!GetModuleFileNameA(NULL, self, sizeof(self))) return 1;
    snprintf(command, sizeof(command), "\"%s\" child", self);
    if (!CreateProcessA(self, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process))
        return 1;

    Search search = {.pid = process.dwProcessId};
    BOOL stopped = FALSE;
    DWORD start = GetTickCount();
    do {
        stopped = !EnumWindows(find_process_window, (LPARAM)&search);
        if (stopped || WaitForSingleObject(process.hProcess, 50) != WAIT_TIMEOUT) break;
    } while (GetTickCount() - start < 10000);

    BOOL ok = search.hwnd && stopped && search.hwnd == search.owner && search.pid != GetCurrentProcessId() &&
              PostMessageW(search.hwnd, WM_CLOSE, 0, 0) &&
              WaitForSingleObject(process.hProcess, 5000) == WAIT_OBJECT_0;
    if (ok) {
        search.hwnd = search.owner = NULL;
        ok = EnumWindows(find_process_window, (LPARAM)&search) && !search.hwnd && !search.owner;
    } else {
        TerminateProcess(process.hProcess, 1);
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    puts(ok ? "windowenumtest: foreign HWND discovery and teardown passed"
            : "windowenumtest: foreign HWND discovery or teardown failed");
    return ok ? 0 : 1;
}
