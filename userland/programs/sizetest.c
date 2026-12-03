/*
 * sizetest.exe — resizing a window by its border keeps to the program's
 * limits
 *
 * A program says in WM_GETMINMAXINFO how small and how large its window
 * may be made (ptMinTrackSize, ptMaxTrackSize), and Windows holds the
 * window to that while the user drags its border.  On NovaOS the desktop
 * resizes the window itself, so user32 tells it those limits beforehand,
 * and again when the window's size changes.  With the PS/2 mouse, driven
 * by the self-test after the program puts the pointer in place
 * (SetCursorPos):
 *  - dragging the desktop's right border of a window that allows 500 x 350
 *    to 760 x 480 far to the right makes it 760 wide, and far to the left
 *    500 wide;
 *  - its bottom border, far down 480 high, far up 350 high;
 *  - a limit the program changes counts from its next size change;
 *  - a window that draws its own title bar and borders (WM_NCCALCSIZE
 *    returning 0, HTLEFT) is held the same way when its own left border
 *    is dragged (DefWindowProc's SC_SIZE), and keeps its right edge.
 * And the program is told of each drag as on Windows: WM_ENTERSIZEMOVE
 * when it begins, WM_SIZING (with the edge) or WM_MOVING as the window
 * changes, WM_EXITSIZEMOVE after the last change; a rectangle the program
 * changes in WM_SIZING is where the window ends up.
 * Maximized, a window is as large as the program allows: no more than
 * ptMaxTrackSize, or ptMaxSize at ptMaxPosition in the work area.
 */
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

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

static POINT g_min = { 500, 350 }, g_max = { 760, 480 };     /* the program's limits */
static POINT g_maxsize, g_maxpos;           /* ... maximized (0: Windows' default) */
static int g_minmax;                        /* WM_GETMINMAXINFO's */
static int g_released;                      /* the button's release reached the program */
static int g_done;                          /* the self-test pressed F9: the drag is over */
static int g_enter, g_exit;                 /* WM_ENTERSIZEMOVE, WM_EXITSIZEMOVE */
static int g_sizing, g_moving;              /* WM_SIZING, WM_MOVING */
static int g_edge;                          /* WM_SIZING's last edge */
static int g_late;                          /* sizes that came after WM_EXITSIZEMOVE */
static int g_round;                         /* WM_SIZING rounds the width down to 50s */

#define EDGE 6                              /* the own-frame window's borders */
#define CAPTION 30

static LRESULT CALLBACK limited_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize = g_min;
        mm->ptMaxTrackSize = g_max;
        if (g_maxsize.x) { mm->ptMaxSize = g_maxsize; mm->ptMaxPosition = g_maxpos; }
        g_minmax++;
        return 0;
    }
    case WM_LBUTTONUP: case WM_NCLBUTTONUP:
        g_released++;
        break;
    case WM_ENTERSIZEMOVE: g_enter++; return 0;
    case WM_EXITSIZEMOVE: g_exit++; return 0;
    case WM_SIZE:
        if (g_exit) g_late++;
        break;
    case WM_SIZING: {
        RECT *r = (RECT *)lp;
        g_sizing++;
        g_edge = (int)wp;
        if (g_round && wp == WMSZ_RIGHT) r->right = r->left + (r->right - r->left) / 50 * 50;
        return TRUE;
    }
    case WM_MOVING: g_moving++; return TRUE;
    case WM_KEYDOWN:
        if (wp == VK_F9) { g_done++; return 0; }
        break;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK own_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_NCCALCSIZE:
        if (wp) return 0;                                   /* (winit: the whole window is its client area) */
        break;
    case WM_NCHITTEST: {
        RECT r;
        GetWindowRect(h, &r);
        int x = (short)LOWORD(lp) - r.left, y = (short)HIWORD(lp) - r.top, w = r.right - r.left;
        if (x < 0 || y < 0 || x >= w || y >= r.bottom - r.top) return HTNOWHERE;
        if (x < EDGE) return HTLEFT;
        if (x >= w - EDGE) return HTRIGHT;
        if (y < CAPTION) return HTCAPTION;
        return HTCLIENT;
    }
    }
    return limited_proc(h, m, wp, lp);
}

static void pump(void)
{
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
}

#define PUMP_UNTIL(cond, ms) do { DWORD t0_ = GetTickCount(); while (!(cond) && GetTickCount() - t0_ < (ms)) { pump(); Sleep(10); } pump(); } while (0)

static HWND make(const wchar_t *cls, WNDPROC proc, const wchar_t *title, int x, int y, int w, int h)
{
    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = cls;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassW(&wc);
    return CreateWindowExW(0, cls, title, WS_OVERLAPPEDWINDOW, x, y, w, h, NULL, NULL, wc.hInstance, NULL);
}

static void front(HWND h)
{
    SetForegroundWindow(h);
    PUMP_UNTIL(GetForegroundWindow() == h, 5000);
}

/* Put the pointer at (x, y) in the window and ask the self-test for @what;
 * it presses F9 when the button is let go (the desktop's own border sends
 * the program nothing then) */
static void ask(HWND h, int x, int y, const char *what)
{
    RECT r;
    GetWindowRect(h, &r);
    front(h);
    for (DWORD t0 = GetTickCount(); !SetCursorPos(r.left + x, r.top + y) && GetTickCount() - t0 < 3000; ) { pump(); Sleep(10); }
    PUMP_UNTIL(0, 200);
    g_released = g_done = 0;
    g_enter = g_exit = g_sizing = g_moving = g_edge = g_late = 0;
    printf("sizetest: %s\n", what);
    PUMP_UNTIL(g_done, 30000);
    PUMP_UNTIL(0, 500);
}

static void size_of(HWND h, RECT *r, int *cx, int *cy)
{
    GetWindowRect(h, r);
    *cx = r->right - r->left;
    *cy = r->bottom - r->top;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    RECT r;
    int cx, cy;

    /* ---- the desktop's border ---- */
    HWND h = make(L"sizetest limited", limited_proc, L"Size limits", 60, 60, 600, 400);
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
    front(h);
    check(GetForegroundWindow() == h, "the window is in front");
    check(g_minmax > 0, "it was asked its limits (WM_GETMINMAXINFO %d)", g_minmax);
    size_of(h, &r, &cx, &cy);
    check(cx == 600 && cy == 400, "it is 600 x 400 (%d x %d)", cx, cy);

    ask(h, cx - 3, cy / 2, "drag the right border 300 right");
    size_of(h, &r, &cx, &cy);
    check(cx == 760 && cy == 400 && r.left == 60, "the right border dragged 300 right stops at its 760 wide (%d x %d at %ld)", cx, cy,
          (long)r.left);
    check(g_enter == 1 && g_exit == 1 && !g_late, "the program was told the resize began and ended, after its sizes (%d, %d, %d late)",
          g_enter, g_exit, g_late);
    check(g_sizing > 0 && g_edge == WMSZ_RIGHT && !g_moving, "... WM_SIZING by the right edge as it went (%d, edge %d, %d moving)",
          g_sizing, g_edge, g_moving);
    ask(h, cx - 3, cy / 2, "drag the right border 400 left");
    size_of(h, &r, &cx, &cy);
    check(cx == 500 && cy == 400 && r.left == 60, "... 400 left, at its 500 (%d x %d at %ld)", cx, cy, (long)r.left);
    ask(h, cx / 2, cy - 3, "drag the bottom border 200 down");
    size_of(h, &r, &cx, &cy);
    check(cx == 500 && cy == 480 && r.top == 60, "the bottom border dragged 200 down stops at its 480 high (%d x %d at %ld)", cx, cy,
          (long)r.top);
    check(g_sizing > 0 && g_edge == WMSZ_BOTTOM, "... WM_SIZING by the bottom edge (%d, edge %d)", g_sizing, g_edge);
    ask(h, cx / 2, cy - 3, "drag the bottom border 300 up");
    size_of(h, &r, &cx, &cy);
    check(cx == 500 && cy == 350 && r.top == 60, "... 300 up, at its 350 (%d x %d at %ld)", cx, cy, (long)r.top);

    /* ---- a limit that changes ---- */
    g_max.x = 650;
    SetWindowPos(h, NULL, 0, 0, 600, 400, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    PUMP_UNTIL(0, 300);
    size_of(h, &r, &cx, &cy);
    check(cx == 600 && cy == 400, "SetWindowPos to 600 x 400 (%d x %d)", cx, cy);
    ask(h, cx - 3, cy / 2, "drag the right border 300 right again");
    size_of(h, &r, &cx, &cy);
    check(cx == 650 && cy == 400, "the program's new limit of 650 holds (%d x %d)", cx, cy);

    /* ---- moving it, and a size the program changes ---- */
    ask(h, cx / 2, 10, "drag the title bar 100 right");
    size_of(h, &r, &cx, &cy);
    check(r.left == 160 && r.top == 60 && cx == 650, "the title bar dragged 100 right moves it to 160 (%ld, %ld, %d wide)", (long)r.left,
          (long)r.top, cx);
    check(g_enter == 1 && g_exit == 1 && g_moving > 0 && !g_sizing, "the program was told of the move (%d, %d, %d moving, %d sizing)",
          g_enter, g_exit, g_moving, g_sizing);
    g_max.x = 760;
    g_round = 1;
    SetWindowPos(h, NULL, 0, 0, 600, 400, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    PUMP_UNTIL(0, 300);
    size_of(h, &r, &cx, &cy);
    ask(h, cx - 3, cy / 2, "drag the right border 130 right");
    size_of(h, &r, &cx, &cy);
    check(cx == 700 && r.left == 160, "the right border dragged 130 right ends at the 700 its WM_SIZING rounded it to (%d wide at %ld)",
          cx, (long)r.left);
    g_round = 0;
    DestroyWindow(h);

    /* ---- a window's own border ---- */
    g_max.x = 700;
    h = make(L"sizetest own", own_proc, L"Own frame", 300, 100, 500, 360);
    SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
    front(h);
    size_of(h, &r, &cx, &cy);
    check(cx == 500 && cy == 360 && r.left == 300, "a window with its own border is 500 x 360 at 300 (%d x %d at %ld)", cx, cy,
          (long)r.left);
    ask(h, 2, cy / 2, "drag the own left border 300 left");
    size_of(h, &r, &cx, &cy);
    check(cx == 700 && r.right == 800, "its own left border dragged 300 left stops at its 700 wide, its right edge kept (%d wide, %ld to %ld)",
          cx, (long)r.left, (long)r.right);
    check(g_released > 0, "... and the program got the release (%d)", g_released);
    check(g_enter == 1 && g_exit == 1 && g_edge == WMSZ_LEFT, "... and was told the resize by its left edge began and ended (%d, %d, edge %d)",
          g_enter, g_exit, g_edge);
    DestroyWindow(h);

    /* ---- maximized ---- */
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    g_min.x = 300; g_min.y = 200;
    g_max.x = 700; g_max.y = 450;
    h = make(L"sizetest max", limited_proc, L"Maximized", 80, 80, 500, 360);
    ShowWindow(h, SW_SHOW);
    front(h);
    ShowWindow(h, SW_MAXIMIZE);
    PUMP_UNTIL(0, 300);
    size_of(h, &r, &cx, &cy);
    check(IsZoomed(h) && cx == 700 && cy == 450 && r.left == wa.left && r.top == wa.top,
          "maximized, a window that may be at most 700 x 450 is that, at the work area's corner (%d x %d at %ld, %ld)", cx, cy,
          (long)r.left, (long)r.top);
    ShowWindow(h, SW_RESTORE);
    PUMP_UNTIL(0, 300);
    size_of(h, &r, &cx, &cy);
    check(!IsZoomed(h) && cx == 500 && cy == 360, "restored, 500 x 360 again (%d x %d)", cx, cy);
    g_max.x = 2000; g_max.y = 2000;
    g_maxsize.x = 400; g_maxsize.y = 300;
    g_maxpos.x = 20; g_maxpos.y = 10;
    ShowWindow(h, SW_MAXIMIZE);
    PUMP_UNTIL(0, 300);
    size_of(h, &r, &cx, &cy);
    check(IsZoomed(h) && cx == 400 && cy == 300 && r.left == wa.left + 20 && r.top == wa.top + 10,
          "... one whose ptMaxSize is 400 x 300 at 20, 10 is that (%d x %d at %ld, %ld)", cx, cy, (long)(r.left - wa.left),
          (long)(r.top - wa.top));
    ShowWindow(h, SW_RESTORE);
    PUMP_UNTIL(0, 300);
    g_maxsize.x = g_maxsize.y = 0;
    g_max.x = GetSystemMetrics(SM_CXMAXTRACK); g_max.y = GetSystemMetrics(SM_CYMAXTRACK);
    ShowWindow(h, SW_MAXIMIZE);
    PUMP_UNTIL(0, 300);
    size_of(h, &r, &cx, &cy);
    check(IsZoomed(h) && cx >= wa.right - wa.left - 16 && cy >= wa.bottom - wa.top - 16,
          "... and one with Windows' defaults fills the work area (%d x %d of %ld x %ld)", cx, cy, (long)(wa.right - wa.left),
          (long)(wa.bottom - wa.top));
    DestroyWindow(h);

    printf("sizetest: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
