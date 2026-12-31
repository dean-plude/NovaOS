/*
 * frametest.exe — windows that draw their own title bar
 *
 * egui's winit, Chromium and Electron, and SumatraPDF take the title bar's
 * place in WM_NCCALCSIZE and draw their own, then say in WM_NCHITTEST
 * where their title bar, borders and buttons are; Windows moves, resizes,
 * maximizes and closes the window from there.  Without a mouse:
 *  - a window whose WM_NCCALCSIZE returns 0 (winit) has the whole window
 *    as its client area, and the desktop no frame around it;
 *  - one that keeps DefWindowProc's side and bottom borders and takes the
 *    top (SumatraPDF) has those borders, which resize it (DefWindowProc's
 *    WM_NCHITTEST: HTLEFT, HTBOTTOMRIGHT ...);
 *  - giving the title bar back (DefWindowProc's WM_NCCALCSIZE again,
 *    SWP_FRAMECHANGED) brings the desktop's back, and taking it again
 *    takes it away; a window that never touches WM_NCCALCSIZE keeps the
 *    desktop's title bar, with its title in it, the next one after
 *    SetWindowText and none for an empty one.
 * With the PS/2 mouse, driven by the self-test after the program puts the
 * pointer in place (SetCursorPos):
 *  - dragging its own title bar (HTCAPTION) moves the window: the program
 *    gets WM_NCLBUTTONDOWN (so no desktop title bar was over it), then
 *    SC_MOVE, and the release;
 *  - dragging its own left border (HTLEFT) resizes the window by it;
 *  - winit's drag_window, a press in the client area that posts
 *    WM_NCLBUTTONDOWN with HTCAPTION, moves it too;
 *  - a double click on its title bar maximizes it to the work area;
 *  - after a resize and a maximize its drawing reaches the client area's
 *    far corner (the window's bitmap grew with it);
 *  - a click on its own close button (HTCLOSE) sends SC_CLOSE.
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

enum { MODE_DEFAULT, MODE_WHOLE, MODE_TOP };
static int g_mode = MODE_WHOLE;             /* the winit window's WM_NCCALCSIZE */
static int g_top_mode = MODE_TOP;           /* the SumatraPDF-like window's */
static int g_nc_down[32];                   /* WM_NCLBUTTONDOWN by hit-test code */
static int g_nc_dbl;                        /* WM_NCLBUTTONDBLCLK on HTCAPTION */
static int g_released;                      /* WM_LBUTTONUP or WM_NCLBUTTONUP */
static int g_client_down;                   /* WM_LBUTTONDOWN on the drag strip */
static int g_sc_move, g_sc_size, g_sc_close, g_sc_max;

#define CAPTION 30                          /* the program's own title bar */
#define EDGE 6                              /* ... its resizing borders */
#define BUTTON 46                           /* ... its close button, at the right */

/* the window shown under a still pointer: its WM_MOUSEMOVE */
static volatile LONG g_cover_moves;
static volatile LPARAM g_cover_at;
static LRESULT CALLBACK cover_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_MOUSEMOVE) { g_cover_moves++; g_cover_at = lp; }
    return DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK whole_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_NCCALCSIZE:
        if (wp && g_mode == MODE_WHOLE) return 0;   /* winit without decorations: the whole window */
        break;
    case WM_NCHITTEST: {
        RECT r;
        GetWindowRect(h, &r);
        int x = (short)LOWORD(lp) - r.left, y = (short)HIWORD(lp) - r.top, w = r.right - r.left;
        if (g_mode != MODE_WHOLE) break;
        if (x < 0 || y < 0 || x >= w || y >= r.bottom - r.top) return HTNOWHERE;
        if (x < EDGE) return HTLEFT;
        if (x >= w - EDGE) return HTRIGHT;
        if (y < CAPTION) return x >= w - BUTTON ? HTCLOSE : HTCAPTION;
        return HTCLIENT;
    }
    case WM_NCLBUTTONDOWN:
        if (wp < 32) g_nc_down[wp]++;
        break;
    case WM_NCLBUTTONDBLCLK:
        if (wp == HTCAPTION) g_nc_dbl++;
        break;
    case WM_LBUTTONDOWN:
        if ((short)HIWORD(lp) >= 40 && (short)HIWORD(lp) < 80) {
            /* winit's drag_window: the press goes to the desktop's move */
            POINT p;
            GetCursorPos(&p);
            ReleaseCapture();
            PostMessageW(h, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(p.x, p.y));
            g_client_down++;
        }
        return 0;
    case WM_LBUTTONUP: case WM_NCLBUTTONUP:
        g_released++;
        break;
    case WM_SYSCOMMAND:
        switch (wp & 0xFFF0) {
        case SC_MOVE: g_sc_move++; break;
        case SC_SIZE: g_sc_size++; break;
        case SC_MAXIMIZE: g_sc_max++; break;
        case SC_CLOSE: g_sc_close++; return 0;     /* (kept open) */
        }
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        HBRUSH b = CreateSolidBrush(RGB(0x20, 0x60, 0xA0));
        RECT t = { 0, 0, r.right, CAPTION };
        FillRect(dc, &t, b);
        DeleteObject(b);
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK top_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_NCCALCSIZE && wp && g_top_mode == MODE_TOP) {
        /* SumatraPDF: DefWindowProc's borders, but the top is the window's */
        RECT *r = &((NCCALCSIZE_PARAMS *)lp)->rgrc[0];
        LONG top = r->top;
        DefWindowProcW(h, m, wp, lp);
        r->top = top;
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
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
    wc.style = CS_DBLCLKS;
    RegisterClassW(&wc);
    return CreateWindowExW(0, cls, title, WS_OVERLAPPEDWINDOW, x, y, w, h, NULL, NULL, wc.hInstance, NULL);
}

static void frame_changed(HWND h)
{
    SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

/* The client area's place in the window: left, top, right and bottom insets */
static void insets(HWND h, RECT *in)
{
    RECT wr, cr;
    GetWindowRect(h, &wr);
    GetClientRect(h, &cr);
    POINT o = { 0, 0 };
    ClientToScreen(h, &o);
    SetRect(in, o.x - wr.left, o.y - wr.top, wr.right - (o.x + cr.right), wr.bottom - (o.y + cr.bottom));
}

static int same_rect(const RECT *a, int l, int t, int r, int b)
{
    return a->left == l && a->top == t && a->right == r && a->bottom == b;
}

/* Whether the program's drawing reaches the far corner of its client area:
 * the window's bitmap grew with it when the desktop resized or maximized
 * it (Firefox's maximized window was drawn at its restored size) */
static int corner_drawn(HWND h)
{
    RECT cr;
    GetClientRect(h, &cr);
    if (cr.right < 1 || cr.bottom < 1) return 0;
    HDC dc = GetDC(h);
    COLORREF want = RGB(12, 34, 56);
    SetPixel(dc, cr.right - 1, cr.bottom - 1, want);
    COLORREF got = GetPixel(dc, cr.right - 1, cr.bottom - 1);
    ReleaseDC(h, dc);
    return got == want;
}

/* How many points of the desktop's title bar over @h, where the title is,
 * are light on the screen: the letters are, the bar is not */
static int title_ink(HWND h)
{
    RECT r;
    int n = 0;
    GetWindowRect(h, &r);
    HDC dc = GetDC(NULL);
    for (int y = r.top + 8; y < r.top + 24; y++)
        for (int x = r.left + 34; x < r.left + 124; x += 2) {
            COLORREF c = GetPixel(dc, x, y);
            n += c != 0xFFFFFFFFu && GetRValue(c) > 120 && GetGValue(c) > 120;
        }
    ReleaseDC(NULL, dc);
    return n;
}

/* The same once it is between @lo and @hi and stays there for a while (the
 * screen shows what was in front a little longer), or after 5 s */
static int title_settles(HWND h, int lo, int hi)
{
    int ink = 0, same = 0;
    for (DWORD t0 = GetTickCount(); same < 5 && GetTickCount() - t0 < 5000; ) {
        PUMP_UNTIL(0, 50);
        ink = title_ink(h);
        same = ink >= lo && ink <= hi ? same + 1 : 0;
    }
    return ink;
}

static void front(HWND h)
{
    SetForegroundWindow(h);
    PUMP_UNTIL(GetForegroundWindow() == h, 5000);
}

/* Put the pointer at (x, y) in the window and ask the self-test for @what;
 * wait for the release */
static void ask(HWND h, int x, int y, const char *what)
{
    RECT r;
    GetWindowRect(h, &r);
    front(h);
    for (DWORD t0 = GetTickCount(); !SetCursorPos(r.left + x, r.top + y) && GetTickCount() - t0 < 3000; ) { pump(); Sleep(10); }
    PUMP_UNTIL(0, 200);
    g_released = 0;
    printf("frametest: %s\n", what);
    PUMP_UNTIL(g_released, 30000);
    PUMP_UNTIL(0, 500);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);

    /* ---- without the mouse ---- */
    HWND plain = make(L"frametest plain", DefWindowProcW, L"The desktop's title bar", 60, 60, 300, 200);
    RECT in;
    insets(plain, &in);
    check(in.top >= 32 && in.left <= 1, "a window that leaves WM_NCCALCSIZE alone keeps the desktop's title bar (client %ld, %ld in)",
          (long)in.left, (long)in.top);
    ShowWindow(plain, SW_SHOW);
    front(plain);
    int ink = title_settles(plain, 60, 200);
    check(ink >= 60 && ink <= 200, "... with its title in it (%d light points)", ink);
    SetWindowTextW(plain, L"");
    ink = title_settles(plain, 0, 0);
    check(ink == 0, "... none once it is empty (%d)", ink);
    SetWindowTextW(plain, L"Another title");
    ink = title_settles(plain, 60, 200);
    check(ink >= 60 && ink <= 200, "... and the next one (%d)", ink);
    DestroyWindow(plain);

    HWND top = make(L"frametest top", top_proc, L"SumatraPDF-like", 80, 80, 400, 300);
    frame_changed(top);
    insets(top, &in);
    check(in.top == 0 && in.left == 1 && in.right == 1 && in.bottom == 1,
          "its own title bar, DefWindowProc's borders: insets %ld, %ld, %ld, %ld", (long)in.left, (long)in.top, (long)in.right,
          (long)in.bottom);
    RECT wr;
    GetWindowRect(top, &wr);
    check(wr.right - wr.left == 400 && wr.bottom - wr.top == 300, "... the window keeps its size (%ld x %ld)",
          (long)(wr.right - wr.left), (long)(wr.bottom - wr.top));
    LRESULT ht = SendMessageW(top, WM_NCHITTEST, 0, MAKELPARAM(wr.left, wr.top + 150));
    check(ht == HTLEFT, "its left border resizes it (WM_NCHITTEST %ld)", (long)ht);
    ht = SendMessageW(top, WM_NCHITTEST, 0, MAKELPARAM(wr.right - 1, wr.bottom - 1));
    check(ht == HTBOTTOMRIGHT, "... its bottom-right corner too (%ld)", (long)ht);
    ht = SendMessageW(top, WM_NCHITTEST, 0, MAKELPARAM(wr.left + 100, wr.top + 5));
    check(ht == HTCLIENT, "its title bar is its client area (%ld)", (long)ht);
    g_top_mode = MODE_DEFAULT;
    frame_changed(top);
    insets(top, &in);
    check(in.top >= 32, "giving it back (DefWindowProc, SWP_FRAMECHANGED): the desktop's title bar again (top %ld)", (long)in.top);
    g_top_mode = MODE_TOP;
    frame_changed(top);
    insets(top, &in);
    check(in.top == 0, "... and taking it again (top %ld)", (long)in.top);
    ShowWindow(top, SW_SHOW);
    PUMP_UNTIL(0, 300);
    insets(top, &in);
    GetWindowRect(top, &wr);
    check(in.top == 0 && wr.right - wr.left == 400 && wr.bottom - wr.top == 300, "shown: the same (top %ld, %ld x %ld)", (long)in.top,
          (long)(wr.right - wr.left), (long)(wr.bottom - wr.top));
    DestroyWindow(top);

    /* An overlapped window whose caption and border the program takes away
     * after making it (Windows Forms' FormBorderStyle.None) has none: its
     * client area is the whole window */
    {
        HWND bare = make(L"frametest bare", DefWindowProcW, L"borderless", 150, 120, 300, 200);
        SetWindowLongW(bare, GWL_STYLE, GetWindowLongW(bare, GWL_STYLE) & ~(WS_CAPTION | WS_THICKFRAME | WS_SYSMENU |
                                                                           WS_MINIMIZEBOX | WS_MAXIMIZEBOX));
        frame_changed(bare);
        ShowWindow(bare, SW_SHOW);
        PUMP_UNTIL(0, 300);
        insets(bare, &in);
        check(same_rect(&in, 0, 0, 0, 0), "an overlapped window without its caption has no title bar (insets %ld, %ld, %ld, %ld)",
              (long)in.left, (long)in.top, (long)in.right, (long)in.bottom);
        /* A window that comes up under the pointer gets WM_MOUSEMOVE though
         * the pointer did not move, as on Windows (Greenshot's region
         * capture, a full-screen form, finds the pointer that way) */
        for (DWORD t0 = GetTickCount(); !SetCursorPos(250, 200) && GetTickCount() - t0 < 3000; ) { pump(); Sleep(10); }
        PUMP_UNTIL(0, 300);
        WNDCLASSW cw = { 0 };
        cw.lpfnWndProc = cover_proc;
        cw.hInstance = GetModuleHandleW(NULL);
        cw.lpszClassName = L"frametest cover";
        RegisterClassW(&cw);
        HWND cover = CreateWindowExW(WS_EX_TOPMOST, L"frametest cover", L"", WS_POPUP, 150, 120, 300, 200, NULL, NULL,
                                     cw.hInstance, NULL);
        g_cover_moves = 0;
        ShowWindow(cover, SW_SHOW);
        PUMP_UNTIL(g_cover_moves > 0, 2000);
        check(g_cover_moves > 0 && (short)LOWORD(g_cover_at) == 100 && (short)HIWORD(g_cover_at) == 80,
              "a window shown under the still pointer gets WM_MOUSEMOVE (%ld, at %d, %d)", (long)g_cover_moves,
              (int)(short)LOWORD(g_cover_at), (int)(short)HIWORD(g_cover_at));
        DestroyWindow(cover);
        DestroyWindow(bare);
    }

    HWND h = make(L"frametest whole", whole_proc, L"winit-like", 200, 150, 480, 320);
    frame_changed(h);                                       /* (winit, as it applies its window flags) */
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
    front(h);
    check(GetForegroundWindow() == h, "the window is in front");
    insets(h, &in);
    GetWindowRect(h, &wr);
    RECT cr;
    GetClientRect(h, &cr);
    check(same_rect(&in, 0, 0, 0, 0) && cr.right == 480 && cr.bottom == 320,
          "WM_NCCALCSIZE returning 0: the whole window is its client area (insets %ld, %ld, %ld, %ld; %ld x %ld)", (long)in.left,
          (long)in.top, (long)in.right, (long)in.bottom, (long)cr.right, (long)cr.bottom);
    check(same_rect(&wr, 200, 150, 680, 470), "... at its place (%ld, %ld, %ld, %ld)", (long)wr.left, (long)wr.top, (long)wr.right,
          (long)wr.bottom);

    /* ---- its title bar ---- */
    ask(h, 100, 12, "drag the title bar 60 right and 40 down");
    GetWindowRect(h, &wr);
    check(g_nc_down[HTCAPTION] == 1, "a press on its own title bar: WM_NCLBUTTONDOWN with HTCAPTION (%d)", g_nc_down[HTCAPTION]);
    check(g_sc_move == 1, "... DefWindowProc's SC_MOVE (%d)", g_sc_move);
    check(same_rect(&wr, 260, 190, 740, 510), "the window moved 60 right and 40 down (%ld, %ld, %ld, %ld)", (long)wr.left, (long)wr.top,
          (long)wr.right, (long)wr.bottom);
    check(g_released > 0, "... and the program got the release");
    insets(h, &in);
    check(same_rect(&in, 0, 0, 0, 0), "... still all client area");

    /* ---- its left border ---- */
    ask(h, 2, 150, "drag the left border 50 left");
    GetWindowRect(h, &wr);
    check(g_nc_down[HTLEFT] == 1 && g_sc_size == 1, "a press on its own left border: HTLEFT (%d), SC_SIZE (%d)", g_nc_down[HTLEFT],
          g_sc_size);
    check(same_rect(&wr, 210, 190, 740, 510), "the window grew 50 to the left (%ld, %ld, %ld, %ld)", (long)wr.left, (long)wr.top,
          (long)wr.right, (long)wr.bottom);
    GetClientRect(h, &cr);
    check(cr.right == 530 && cr.bottom == 320, "... and its client area with it (%ld x %ld)", (long)cr.right, (long)cr.bottom);
    PUMP_UNTIL(corner_drawn(h), 3000);
    check(corner_drawn(h), "... which it draws to the far corner");

    /* ---- winit's drag_window ---- */
    int before = g_nc_down[HTCAPTION];
    ask(h, 100, 60, "drag the client area 30 right and 20 down");
    GetWindowRect(h, &wr);
    check(g_client_down == 1 && g_nc_down[HTCAPTION] == before + 1, "a press in the client area posting WM_NCLBUTTONDOWN (%d, %d)",
          g_client_down, g_nc_down[HTCAPTION] - before);
    check(same_rect(&wr, 240, 210, 770, 530), "the window moved 30 right and 20 down (%ld, %ld, %ld, %ld)", (long)wr.left, (long)wr.top,
          (long)wr.right, (long)wr.bottom);

    /* ---- a double click on its title bar ---- */
    RECT normal = wr, work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    ask(h, 200, 12, "double-click the title bar");
    PUMP_UNTIL(IsZoomed(h), 3000);
    GetWindowRect(h, &wr);
    check(g_nc_dbl == 1 && g_sc_max == 1, "WM_NCLBUTTONDBLCLK on HTCAPTION (%d): SC_MAXIMIZE (%d)", g_nc_dbl, g_sc_max);
    check(IsZoomed(h) && EqualRect(&wr, &work), "maximized to the work area (%ld, %ld, %ld, %ld)", (long)wr.left, (long)wr.top,
          (long)wr.right, (long)wr.bottom);
    insets(h, &in);
    check(same_rect(&in, 0, 0, 0, 0), "... still all client area");
    PUMP_UNTIL(corner_drawn(h), 3000);
    check(corner_drawn(h), "... which it draws to the far corner");
    ShowWindow(h, SW_RESTORE);
    PUMP_UNTIL(!IsZoomed(h), 3000);
    GetWindowRect(h, &wr);
    check(!IsZoomed(h) && EqualRect(&wr, &normal), "restored (%ld, %ld, %ld, %ld)", (long)wr.left, (long)wr.top, (long)wr.right,
          (long)wr.bottom);

    /* ---- its close button ---- */
    GetWindowRect(h, &wr);
    ask(h, wr.right - wr.left - 20, 12, "click the close button");
    check(g_nc_down[HTCLOSE] == 1 && g_sc_close == 1, "its own close button: HTCLOSE (%d), then SC_CLOSE (%d)", g_nc_down[HTCLOSE],
          g_sc_close);
    GetWindowRect(h, &wr);
    check(EqualRect(&wr, &normal), "... which did not move the window");

    DestroyWindow(h);
    printf("frametest: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
