/*
 * bigwintest.exe — windows asked for bigger than the screen
 *
 * egui's windows (winit) ask CreateWindowEx for the size they want, which
 * on a small screen is more than it has.  Windows sizes a top-level window
 * (one that is sizable or not a popup) no bigger than WM_GETMINMAXINFO's
 * ptMaxTrackSize, by default SM_CXMAXTRACK x SM_CYMAXTRACK, a little more
 * than the screen, when it is made and, in DefWindowProc's
 * WM_WINDOWPOSCHANGING, when SetWindowPos sizes it:
 *  - WM_GETMINMAXINFO is the window's first message, with the defaults
 *    filled in (SM_CXMAXTRACK ..., SM_CXMINTRACK ...);
 *  - an overlapped window asked for 4000 x 3000 is SM_CXMAXTRACK x
 *    SM_CYMAXTRACK, and SetWindowPos to that size keeps it there;
 *  - a program's own ptMaxTrackSize holds both when it is made and when
 *    sized, and a smaller size is left as it is, as is SWP_NOSIZE;
 *  - a program that answers WM_WINDOWPOSCHANGING itself is sized as asked;
 *  - a popup without a sizing border, and a child window, are not held;
 *  - SPI_GETWORKAREA is the primary monitor's work area (GetMonitorInfo's
 *    rcWork), on the screen.
 */
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#ifndef SPI_GETWORKAREA
#define SPI_GETWORKAREA 0x0030
#endif

static int g_pass, g_fail;

static void check(int ok, const char *what, ...)
{
    char buf[300];
    va_list ap;
    va_start(ap, what);
    vsnprintf(buf, sizeof(buf), what, ap);
    va_end(ap);
    printf("%s %s\n", ok ? "ok  " : "FAIL", buf);
    fflush(stdout);
    if (ok) g_pass++; else g_fail++;
}

static UINT g_first;                        /* the first message a window got */
static int g_minmax;                        /* WM_GETMINMAXINFO's */
static MINMAXINFO g_seen;                   /* ... what it came with */
static POINT g_limit;                       /* a program's own ptMaxTrackSize (0: none) */
static int g_own_changing;                  /* answer WM_WINDOWPOSCHANGING without DefWindowProc */

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (!g_first) g_first = m;
    if (m == WM_GETMINMAXINFO) {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        if (!g_minmax++) g_seen = *mm;
        if (g_limit.x) mm->ptMaxTrackSize = g_limit;
        return 0;
    }
    if (m == WM_WINDOWPOSCHANGING && g_own_changing) return 0;
    return DefWindowProcW(h, m, wp, lp);
}

static HWND make(DWORD style, int cx, int cy, HWND parent)
{
    g_first = 0;
    g_minmax = 0;
    memset(&g_seen, 0, sizeof(g_seen));
    return CreateWindowExW(0, L"BigWinTest", L"Big window", style, 10, 10, cx, cy, parent, NULL, GetModuleHandleW(NULL), NULL);
}

static void size_of(HWND h, int *cx, int *cy)
{
    RECT r;
    GetWindowRect(h, &r);
    *cx = r.right - r.left;
    *cy = r.bottom - r.top;
}

int main(void)
{
    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"BigWinTest";
    RegisterClassW(&wc);

    int mx = GetSystemMetrics(SM_CXMAXTRACK), my = GetSystemMetrics(SM_CYMAXTRACK);
    int sx = GetSystemMetrics(SM_CXSCREEN), sy = GetSystemMetrics(SM_CYSCREEN);
    check(mx > sx && my > sy && mx < sx + 64 && my < sy + 64, "SM_CXMAXTRACK x SM_CYMAXTRACK: a little more than the screen (%d x %d, screen %d x %d)",
          mx, my, sx, sy);

    /* ---- the defaults, an overlapped window ---- */
    int cx, cy;
    HWND h = make(WS_OVERLAPPEDWINDOW, 4000, 3000, NULL);
    check(h != NULL, "an overlapped window asked for 4000 x 3000 is made");
    check(g_first == WM_GETMINMAXINFO, "... its first message is WM_GETMINMAXINFO (0x%04x)", g_first);
    check(g_seen.ptMaxTrackSize.x == mx && g_seen.ptMaxTrackSize.y == my, "... with ptMaxTrackSize filled in (%ld x %ld)",
          (long)g_seen.ptMaxTrackSize.x, (long)g_seen.ptMaxTrackSize.y);
    check(g_seen.ptMinTrackSize.x == GetSystemMetrics(SM_CXMINTRACK) && g_seen.ptMinTrackSize.y == GetSystemMetrics(SM_CYMINTRACK),
          "... and ptMinTrackSize (%ld x %ld)", (long)g_seen.ptMinTrackSize.x, (long)g_seen.ptMinTrackSize.y);
    check(g_seen.ptMaxSize.x >= sx && g_seen.ptMaxSize.y >= sy, "... and ptMaxSize at least the screen (%ld x %ld)",
          (long)g_seen.ptMaxSize.x, (long)g_seen.ptMaxSize.y);
    size_of(h, &cx, &cy);
    check(cx == mx && cy == my, "... it is SM_CXMAXTRACK x SM_CYMAXTRACK (%d x %d)", cx, cy);
    RECT cr;
    GetClientRect(h, &cr);
    check(cr.right > 0 && cr.right <= cx && cr.bottom > 0 && cr.bottom <= cy, "... and its client area inside it (%ld x %ld)",
          (long)cr.right, (long)cr.bottom);
    SetWindowPos(h, NULL, 0, 0, 640, 480, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    size_of(h, &cx, &cy);
    check(cx == 640 && cy == 480, "SetWindowPos to 640 x 480 (%d x %d)", cx, cy);
    SetWindowPos(h, NULL, 0, 0, 5000, 4000, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    size_of(h, &cx, &cy);
    check(cx == mx && cy == my, "SetWindowPos to 5000 x 4000: SM_CXMAXTRACK x SM_CYMAXTRACK (%d x %d)", cx, cy);
    DestroyWindow(h);

    /* ---- the program's own limit ---- */
    g_limit.x = 500; g_limit.y = 400;
    h = make(WS_OVERLAPPEDWINDOW, 800, 600, NULL);
    size_of(h, &cx, &cy);
    check(cx == 500 && cy == 400, "its own ptMaxTrackSize of 500 x 400 holds when it is made (%d x %d)", cx, cy);
    SetWindowPos(h, NULL, 0, 0, 900, 700, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    size_of(h, &cx, &cy);
    check(cx == 500 && cy == 400, "... and when SetWindowPos sizes it (%d x %d)", cx, cy);
    SetWindowPos(h, NULL, 0, 0, 300, 200, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    size_of(h, &cx, &cy);
    check(cx == 300 && cy == 200, "... a smaller size is left as it is (%d x %d)", cx, cy);
    RECT before, after;
    GetWindowRect(h, &before);
    SetWindowPos(h, NULL, 50, 60, 900, 700, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    GetWindowRect(h, &after);
    check(after.left == 50 && after.top == 60 && after.right - after.left == 300 && after.bottom - after.top == 200,
          "... and SWP_NOSIZE only moves it (%ld, %ld, %ld x %ld)", (long)after.left, (long)after.top,
          (long)(after.right - after.left), (long)(after.bottom - after.top));
    (void)before;
    g_own_changing = 1;
    SetWindowPos(h, NULL, 0, 0, 900, 700, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    size_of(h, &cx, &cy);
    check(cx == 900 && cy == 700, "a program answering WM_WINDOWPOSCHANGING itself is sized as asked (%d x %d)", cx, cy);
    g_own_changing = 0;
    DestroyWindow(h);
    g_limit.x = g_limit.y = 0;

    /* ---- windows that are not held ---- */
    h = make(WS_POPUP, 4000, 3000, NULL);
    size_of(h, &cx, &cy);
    check(cx == 4000 && cy == 3000, "a popup without a sizing border is made as asked (%d x %d)", cx, cy);
    check(g_minmax == 0, "... and gets no WM_GETMINMAXINFO for it (%d)", g_minmax);
    DestroyWindow(h);
    HWND parent = make(WS_OVERLAPPEDWINDOW, 400, 300, NULL);
    HWND child = make(WS_CHILD | WS_VISIBLE, 4000, 3000, parent);
    size_of(child, &cx, &cy);
    check(cx == 4000 && cy == 3000, "a child window is made as asked (%d x %d)", cx, cy);
    DestroyWindow(parent);

    /* ---- the work area ---- */
    RECT wa, work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    POINT o = { 0, 0 };
    GetMonitorInfoW(MonitorFromPoint(o, MONITOR_DEFAULTTOPRIMARY), &mi);
    work = mi.rcWork;
    check(EqualRect(&wa, &work), "SPI_GETWORKAREA is the primary monitor's work area (%ld, %ld, %ld, %ld)", (long)wa.left, (long)wa.top,
          (long)wa.right, (long)wa.bottom);
    check(wa.left >= 0 && wa.top >= 0 && wa.right <= sx && wa.bottom <= sy && wa.right > wa.left && wa.bottom > wa.top,
          "... on the screen");

    printf("bigwintest: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
