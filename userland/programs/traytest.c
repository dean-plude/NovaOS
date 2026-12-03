/*
 * traytest.exe — icons in the notification area (Shell_NotifyIcon)
 *
 * A program puts an icon beside the clock with Shell_NotifyIcon(NIM_ADD),
 * changes its tip or picture with NIM_MODIFY and takes it away with
 * NIM_DELETE; a click on the icon reaches the program as its callback
 * message, to the window it named.  NovaOS draws these icons at the right
 * of the dock, before the network and clock.  Checked here:
 *  - NIM_ADD puts an icon there once (a second add of the same window and
 *    id fails), NIM_MODIFY changes only an icon that is there, NIM_DELETE
 *    takes it away once;
 *  - Shell_NotifyIconGetRect gives the icon's place on the screen, by
 *    window and id or by the GUID it was added with;
 *  - with the PS/2 mouse, driven by the self-test after the program puts
 *    the pointer on the icon (SetCursorPos, which moves it only for the
 *    program in front, so a small window of its own comes to the front
 *    first; the icon's window stays hidden): a click sends the callback
 *    message with the id in wParam and WM_LBUTTONDOWN, then WM_LBUTTONUP,
 *    in lParam; after NIM_SETVERSION 4, a right click sends
 *    WM_RBUTTONDOWN, WM_RBUTTONUP and WM_CONTEXTMENU in lParam's low word
 *    with the id in its high word, and the pointer in wParam;
 *  - a balloon (NIF_INFO) shows over the tray (NIN_BALLOONSHOW), a click
 *    on it sends NIN_BALLOONUSERCLICK, and one left alone goes after a
 *    few seconds (NIN_BALLOONTIMEOUT);
 *  - the ANSI form (Shell_NotifyIconA) and the first, short structure
 *    (NOTIFYICONDATA_V1_SIZE) work as well.
 */
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stddef.h>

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

static void pump(void)
{
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
}

#define PUMP_UNTIL(cond, ms) do { DWORD t0_ = GetTickCount(); while (!(cond) && GetTickCount() - t0_ < (ms)) { pump(); Sleep(10); } pump(); } while (0)

#define WM_TRAY (WM_APP + 1)
#define MAXEV 64

static struct { WPARAM wp; LPARAM lp; } g_ev[MAXEV];
static int g_nev;

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_TRAY) {
        if (g_nev < MAXEV && LOWORD(lp) != WM_MOUSEMOVE) { g_ev[g_nev].wp = wp; g_ev[g_nev].lp = lp; g_nev++; }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* the index of the first event from @from on whose (low word of) lParam is @what, or -1 */
static int find_ev(int from, UINT what)
{
    for (int i = from; i < g_nev; i++) if (LOWORD(g_ev[i].lp) == what) return i;
    return -1;
}

/* Bring @front to the front and put the pointer at (x, y); SetCursorPos
 * moves it only for the foreground program */
static int put_pointer(HWND front, int x, int y)
{
    SetForegroundWindow(front);
    PUMP_UNTIL(GetForegroundWindow() == front, 5000);
    POINT p = { 0 };
    DWORD t0 = GetTickCount();
    for (;;) {
        if (SetCursorPos(x, y) && GetCursorPos(&p) && p.x == x && p.y == y) break;
        if (GetTickCount() - t0 > 3000) break;
        pump();
        Sleep(10);
    }
    PUMP_UNTIL(0, 300);
    return p.x == x && p.y == y;
}

static void put_tip(WCHAR *d, const char *s, int n)
{
    int i = 0;
    for (; s[i] && i < n - 1; i++) d[i] = (WCHAR)s[i];
    d[i] = 0;
}

int main(void)
{
    const char *bits = sizeof(void *) == 8 ? "64-bit" : "32-bit";
    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"TrayTest";
    RegisterClassW(&wc);
    HWND h = CreateWindowExW(0, L"TrayTest", L"traytest", WS_OVERLAPPEDWINDOW, 100, 100, 300, 200,
                             NULL, NULL, wc.hInstance, NULL);
    check(h != NULL, "a hidden window for the icon's messages");
    HWND fw = CreateWindowExW(0, L"TrayTest", L"traytest", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 260, 140,
                              NULL, NULL, wc.hInstance, NULL);
    HICON ic = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
    check(ic != NULL, "the application icon");

    NOTIFYICONDATAW d;
    memset(&d, 0, sizeof(d));
    d.cbSize = sizeof(d);
    d.hWnd = h;
    d.uID = 7;
    d.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    d.uCallbackMessage = WM_TRAY;
    d.hIcon = ic;
    put_tip(d.szTip, "traytest icon", 128);
    check(Shell_NotifyIconW(NIM_ADD, &d), "NIM_ADD puts the icon in the tray");
    check(!Shell_NotifyIconW(NIM_ADD, &d), "a second NIM_ADD of the same window and id fails");
    put_tip(d.szTip, "traytest icon, changed", 128);
    d.uFlags = NIF_TIP;
    check(Shell_NotifyIconW(NIM_MODIFY, &d), "NIM_MODIFY changes its tip");
    NOTIFYICONDATAW o = d;
    o.uID = 8;
    check(!Shell_NotifyIconW(NIM_MODIFY, &o), "NIM_MODIFY of an icon that is not there fails");
    pump();

    NOTIFYICONIDENTIFIER id;
    memset(&id, 0, sizeof(id));
    id.cbSize = sizeof(id);
    id.hWnd = h;
    id.uID = 7;
    RECT r = { 0 };
    HRESULT hr = Shell_NotifyIconGetRect(&id, &r);
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    check(hr == S_OK && r.right > r.left && r.bottom > r.top, "Shell_NotifyIconGetRect: (%ld,%ld)-(%ld,%ld), hr %08lx",
          r.left, r.top, r.right, r.bottom, (unsigned long)hr);
    check(r.left >= sw / 2 && r.right <= sw && r.top >= sh / 2 && r.bottom <= sh,
          "the icon is at the bottom right of the %dx%d screen", sw, sh);

    /* a click */
    check(put_pointer(fw, (r.left + r.right) / 2, (r.top + r.bottom) / 2), "the pointer on the icon");
    g_nev = 0;
    printf("traytest: click the icon\n");
    fflush(stdout);
    PUMP_UNTIL(find_ev(0, WM_LBUTTONUP) >= 0, 15000);
    int dn = find_ev(0, WM_LBUTTONDOWN), up = find_ev(0, WM_LBUTTONUP);
    check(dn >= 0 && up > dn, "a click: WM_LBUTTONDOWN then WM_LBUTTONUP (%d events)", g_nev);
    check(dn >= 0 && g_ev[dn].wp == 7 && g_ev[dn].lp == WM_LBUTTONDOWN, "... with the id in wParam, the message in lParam");

    /* version 4, a right click */
    d.uVersion = NOTIFYICON_VERSION_4;
    check(Shell_NotifyIconW(NIM_SETVERSION, &d), "NIM_SETVERSION 4");
    g_nev = 0;
    printf("traytest: right-click the icon\n");
    fflush(stdout);
    PUMP_UNTIL(find_ev(0, WM_CONTEXTMENU) >= 0, 15000);
    int rd = find_ev(0, WM_RBUTTONDOWN), ru = find_ev(0, WM_RBUTTONUP), cm = find_ev(0, WM_CONTEXTMENU);
    check(rd >= 0 && ru > rd && cm > ru, "a right click: WM_RBUTTONDOWN, WM_RBUTTONUP, WM_CONTEXTMENU (%d events)", g_nev);
    check(rd >= 0 && HIWORD(g_ev[rd].lp) == 7, "... with the id in lParam's high word");
    if (cm >= 0) {
        int x = (short)LOWORD(g_ev[cm].wp), y = (short)HIWORD(g_ev[cm].wp);
        check(x >= r.left - 2 && x <= r.right + 2 && y >= r.top - 2 && y <= r.bottom + 2,
              "... and the pointer (%d,%d) in wParam, on the icon", x, y);
    }
    else check(0, "... and the pointer in wParam, on the icon");

    /* a balloon (version 4 still): shown, then clicked */
    d.uFlags = NIF_INFO;
    d.dwInfoFlags = NIIF_INFO;
    put_tip(d.szInfoTitle, "traytest", 64);
    put_tip(d.szInfo, "A balloon from traytest, long enough to take more than one line over the tray", 256);
    g_nev = 0;
    check(Shell_NotifyIconW(NIM_MODIFY, &d), "NIM_MODIFY with NIF_INFO: a balloon");
    PUMP_UNTIL(find_ev(0, NIN_BALLOONSHOW) >= 0, 10000);
    check(find_ev(0, NIN_BALLOONSHOW) >= 0, "... NIN_BALLOONSHOW when it shows");
    /* (it is above the tray, at its right: its bottom 18 above the icon) */
    check(put_pointer(fw, r.left, r.top - 40), "the pointer on the balloon");
    g_nev = 0;
    printf("traytest: click the balloon\n");
    fflush(stdout);
    PUMP_UNTIL(find_ev(0, NIN_BALLOONUSERCLICK) >= 0, 15000);
    int bc = find_ev(0, NIN_BALLOONUSERCLICK);
    check(bc >= 0 && HIWORD(g_ev[bc].lp) == 7, "a click on it: NIN_BALLOONUSERCLICK with the id (%d events)", g_nev);
    /* another, left to run out (the pointer away from it) */
    put_pointer(fw, sw / 3, sh / 3);
    d.dwInfoFlags = NIIF_WARNING;
    put_tip(d.szInfo, "A second balloon", 256);
    g_nev = 0;
    check(Shell_NotifyIconW(NIM_MODIFY, &d), "a second balloon (NIIF_WARNING)");
    PUMP_UNTIL(find_ev(0, NIN_BALLOONTIMEOUT) >= 0, 20000);
    int bs = find_ev(0, NIN_BALLOONSHOW), bt = find_ev(0, NIN_BALLOONTIMEOUT);
    check(bs >= 0 && bt > bs, "... shown, then NIN_BALLOONTIMEOUT when its time runs out (%d events)", g_nev);

    /* delete */
    check(Shell_NotifyIconW(NIM_DELETE, &d), "NIM_DELETE takes the icon away");
    check(!Shell_NotifyIconW(NIM_DELETE, &d), "a second NIM_DELETE fails");
    check(Shell_NotifyIconGetRect(&id, &r) != S_OK, "Shell_NotifyIconGetRect fails once it is gone");

    /* the ANSI form, with the first, short structure */
    NOTIFYICONDATAA a;
    memset(&a, 0, sizeof(a));
    a.cbSize = NOTIFYICONDATAA_V1_SIZE;
    a.hWnd = h;
    a.uID = 9;
    a.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    a.uCallbackMessage = WM_TRAY;
    a.hIcon = ic;
    strcpy(a.szTip, "traytest ANSI");
    check(Shell_NotifyIconA(NIM_ADD, &a), "Shell_NotifyIconA NIM_ADD with NOTIFYICONDATAA_V1_SIZE");
    id.uID = 9;
    check(Shell_NotifyIconGetRect(&id, &r) == S_OK, "... and it is in the tray");
    check(Shell_NotifyIconA(NIM_DELETE, &a), "Shell_NotifyIconA NIM_DELETE");

    /* added by a GUID: found by it */
    static const GUID g = { 0x6b1c7c2a, 0x41d0, 0x4c8e, { 0x9a, 0x10, 0x2f, 0x5e, 0x77, 0x13, 0x0c, 0x41 } };
    memset(&d, 0, sizeof(d));
    d.cbSize = sizeof(d);
    d.hWnd = h;
    d.uFlags = NIF_MESSAGE | NIF_ICON | NIF_GUID;
    d.uCallbackMessage = WM_TRAY;
    d.hIcon = ic;
    d.guidItem = g;
    check(Shell_NotifyIconW(NIM_ADD, &d), "NIM_ADD with NIF_GUID");
    memset(&id, 0, sizeof(id));
    id.cbSize = sizeof(id);
    id.guidItem = g;
    check(Shell_NotifyIconGetRect(&id, &r) == S_OK, "Shell_NotifyIconGetRect by the GUID alone");
    check(Shell_NotifyIconW(NIM_DELETE, &d), "NIM_DELETE by the GUID");

    DestroyWindow(fw);
    DestroyWindow(h);
    printf("traytest: %d passed, %d failed (%s)\n", g_pass, g_fail, bits);
    fflush(stdout);
    return g_fail ? 1 : 0;
}
