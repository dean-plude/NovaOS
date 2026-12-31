/*
 * window.c — novaui.dll's window half: each app window is a user32 window
 * that is DPI aware (the app's manifest says so) and paints from a bitmap
 * the size of its client area, which surface.c draws (novaui.h)
 */
#include <windows.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <winternl.h>
#include "surface.h"

typedef struct WND WND;

#define CLASS_NAME  L"NovaUI"
#define TICK_TIMER  1
#define TICK_MS     100
#define OPEN_ID     0x4E55494Fu          /* WmActivateOpenWith's WM_COPYDATA: UTF-8 text */
#define OPEN_TEXT_MAX   1024
#define WM_WAKE     (WM_USER + 1)
enum { M_DOWN = 1, M_UP, M_MOVE, M_DBLCLK, M_RUP = 6, M_WHEEL = 9, M_HWHEEL = 13 };   /* input.h's WM_MOUSE_* */
/* user32's, for this DLL (paint.c, dpi.c) */
__declspec(dllimport) BOOL WINAPI NovaDrawGlass(HWND h, const DWORD *px, int cw, int ch, COLORREF behind);
__declspec(dllimport) void WINAPI NovaNativeScale(void);

static int g_open;                                         /* windows not yet destroyed */

void *nui_alloc(unsigned long long n, int zero) { return HeapAlloc(GetProcessHeap(), zero ? HEAP_ZERO_MEMORY : 0, n); }
void  nui_release(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

void nui_client_size(void *hwnd, int *w_px, int *h_px)
{
    RECT r = { 0, 0, 0, 0 };
    GetClientRect(hwnd, &r);
    *w_px = r.right;
    *h_px = r.bottom;
}

unsigned nui_modifiers(void)
{
    return (GetKeyState(VK_SHIFT) < 0 ? 1u : 0) | (GetKeyState(VK_CONTROL) < 0 ? 2u : 0) |
           (GetKeyState(VK_MENU) < 0 ? 4u : 0) | (GetKeyState(VK_CAPITAL) & 1 ? 8u : 0);
}

/* The GDI's glyphs exist at 1x and 2x, the scales NovaOS shows */
static int scale_of(UINT dpi) { return dpi >= 192 ? 2 : 1; }

static void paint(HWND h, WND *w)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT r;
    GetClientRect(h, &r);
    int glass = nui_glass(w);
    if (glass && r.right > 0 && r.bottom > 0) {
        size_t n = (size_t)r.right * r.bottom;
        unsigned *px = nui_alloc(2 * n * sizeof(*px), 0);
        if (px) {
            nui_paint_glass(w, px, px + n, r.right, r.bottom);
            NovaDrawGlass(h, (const DWORD *)px, r.right, r.bottom, (COLORREF)(glass & 0xFFFFFF));
            nui_release(px);
        }
    } else if (dc && r.right > 0 && r.bottom > 0) {
        BITMAPINFO bi;
        memset(&bi, 0, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = r.right;
        bi.bmiHeader.biHeight = -r.bottom;                 /* rows from the top */
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        void *px = NULL;
        HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &px, NULL, 0);
        HDC mem = bm ? CreateCompatibleDC(dc) : NULL;
        if (mem) {
            HGDIOBJ old = SelectObject(mem, bm);
            nui_paint(w, px, r.right, r.bottom);
            BitBlt(dc, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteDC(mem);
        }
        if (bm) DeleteObject(bm);
    }
    EndPaint(h, &ps);
}

/* A key press with the character it types in the user's layout.  With Ctrl
 * or Alt held it is the key's own character (Ctrl+S gives 's'), as
 * shortcuts want it, unless the two make AltGr's */
static void key(HWND h, WND *w, WPARAM vk, LPARAM lp)
{
    BYTE ks[256];
    if (!GetKeyboardState(ks)) memset(ks, 0, sizeof(ks));
    NuiKey k;
    memset(&k, 0, sizeof(k));
    k.vk = (int)vk;
    k.scan = (int)(lp >> 16) & 0xFF;
    k.extended = (lp >> 24) & 1;
    k.shift = (ks[VK_SHIFT] & 0x80) != 0;
    k.ctrl = (ks[VK_CONTROL] & 0x80) != 0;
    k.alt = (ks[VK_MENU] & 0x80) != 0;
    WCHAR c[4] = { 0 };
    int n = 0;
    if (k.ctrl && k.alt) {
        n = ToUnicode((UINT)vk, (UINT)k.scan, ks, c, 3, 0);
        if (n > 0) { k.altgr = 1; k.ctrl = k.alt = 0; }
    }
    if (!k.altgr) {
        ks[VK_CONTROL] = ks[VK_MENU] = 0;
        n = ToUnicode((UINT)vk, (UINT)k.scan, ks, c, 3, 0);
    }
    if (n > 0) k.wch = c[0];                               /* (-1: an accent waiting for its letter) */
    nui_key(w, &k);
    InvalidateRect(h, NULL, FALSE);
}

static void mouse(HWND h, WND *w, int msg, LPARAM lp)
{
    nui_mouse(w, msg, (short)LOWORD(lp), (short)HIWORD(lp));
    InvalidateRect(h, NULL, FALSE);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    WND *w = (WND *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!w) return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint(h, w);
        return 0;
    case WM_SIZE:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_ACTIVATE:
        nui_active(w, LOWORD(wp) != WA_INACTIVE);
        InvalidateRect(h, NULL, FALSE);
        return DefWindowProcW(h, m, wp, lp);
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        SetCapture(h);
        mouse(h, w, m == WM_LBUTTONDOWN ? M_DOWN : M_DBLCLK, lp);
        return 0;
    case WM_LBUTTONUP:
        ReleaseCapture();
        mouse(h, w, M_UP, lp);
        return 0;
    case WM_MOUSEMOVE:
        if ((wp & MK_LBUTTON) || nui_wants_moves(w)) mouse(h, w, M_MOVE, lp);
        return 0;
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: {
        static int part;                                   /* (less than a notch, kept) */
        POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) };
        ScreenToClient(h, &p);
        part += (short)HIWORD(wp);
        int notches = part / WHEEL_DELTA;
        part -= notches * WHEEL_DELTA;
        if (notches) nui_wheel(w, m == WM_MOUSEWHEEL ? M_WHEEL : M_HWHEEL, p.x, p.y, notches);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_KEYDOWN:
        key(h, w, wp, lp);
        return 0;
    case WM_SYSKEYDOWN:
        if (!nui_wants_alt(w) || wp == VK_MENU || wp == VK_F4 || wp == VK_SPACE) break;
        key(h, w, wp, lp);
        return 0;
    case WM_RBUTTONUP:
        if (!nui_wants_right(w)) break;
        mouse(h, w, M_RUP, lp);
        return 0;
    case WM_TIMER: case WM_WAKE:
        if ((m == WM_WAKE || wp == TICK_TIMER) && nui_tick(w)) InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_COPYDATA: {
        const COPYDATASTRUCT *d = (const COPYDATASTRUCT *)lp;
        char what[OPEN_TEXT_MAX];
        if (!d || d->dwData != OPEN_ID || d->cbData >= sizeof(what)) return FALSE;
        memcpy(what, d->lpData, d->cbData);
        what[d->cbData] = 0;
        nui_open(w, what);
        InvalidateRect(h, NULL, FALSE);
        return TRUE;
    }
    case WM_DPICHANGED: {
        const RECT *r = (const RECT *)lp;
        nui_scale(w, scale_of(LOWORD(wp)));
        SetWindowPos(h, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_NCDESTROY:
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        nui_free(w);
        if (--g_open == 0) PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void wide(const char *s, WCHAR *out, int cap)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap)) out[cap - 1] = 0;   /* (cut short) */
}

/* The built-in apps' cascade: eight places, each 32 right of and 28 below
 * the last; a window takes the first whose top no open window has */
#define CTL_WINDOW_TOPS 64               /* kernel/um/um_gui.c: every program's windows, in logical px */

static POINT place(int cx, int cy, int s)
{
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    INT32 top[64];
    int n = (int)NtNovaGuiCtl(0, CTL_WINDOW_TOPS, 0, top);
    POINT p = { wa.left, wa.top };
    for (int k = 0; k < 8; k++) {
        p.x = wa.left + (wa.right - wa.left - cx) / 2 + (k * 32 - 120) * s;
        p.y = wa.top + (30 + k * 28) * s;
        if (p.x < wa.left + 10 * s) p.x = wa.left + 10 * s;
        if (p.x + cx > wa.right) p.x = wa.right - cx;
        if (p.y + cy > wa.bottom) p.y = wa.bottom - cy;
        bool taken = false;
        for (int i = 0; i < n && !taken; i++) taken = top[i] * s == p.y;
        if (!taken) break;
    }
    return p;
}

WND *WmOpen(const char *title, int cw, int ch, unsigned bg)
{
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc;
    if (!GetClassInfoW(inst, CLASS_NAME, &wc)) {
        memset(&wc, 0, sizeof(wc));
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = wndproc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.lpszClassName = CLASS_NAME;
        if (!RegisterClassW(&wc)) return NULL;
        NovaNativeScale();
    }
    UINT dpi = GetDpiForSystem();
    int s = scale_of(dpi);
    RECT r = { 0, 0, cw * s, ch * s }, wa;
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int fw = r.right - r.left, fh = r.bottom - r.top;
    if (fw > wa.right - wa.left - 40 * s) fw = wa.right - wa.left - 40 * s;
    if (fh > wa.bottom - wa.top - 40 * s) fh = wa.bottom - wa.top - 40 * s;
    POINT p = place(fw, fh, s);
    WCHAR t[128];
    wide(title, t, 128);
    HWND h = CreateWindowExW(0, CLASS_NAME, t, WS_OVERLAPPEDWINDOW, p.x, p.y, fw, fh, NULL, NULL, inst, NULL);
    if (!h) return NULL;
    WND *w = nui_new(h, bg, scale_of(GetDpiForWindow(h)));
    if (!w) { DestroyWindow(h); return NULL; }
    g_open++;
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w);
    SetTimer(h, TICK_TIMER, TICK_MS, NULL);
    return w;
}

void UiWake(void *hwnd) { if (hwnd) PostMessageW(hwnd, WM_WAKE, 0, 0); }

void WmShow(WND *w) { ShowWindow(nui_hwnd(w), SW_SHOW); }
void WmShowBehind(WND *w)
{
    ShowWindow(nui_hwnd(w), SW_SHOWNOACTIVATE);
    SetWindowPos(nui_hwnd(w), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void WmShowByTray(WND *w)
{
    RECT r, wa;
    int gap = 12 * nui_scale_of(w);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    if (GetWindowRect(nui_hwnd(w), &r))
        SetWindowPos(nui_hwnd(w), HWND_TOPMOST, wa.right - (r.right - r.left) - gap, wa.bottom - (r.bottom - r.top) - gap, 0, 0,
                     SWP_NOSIZE | SWP_NOACTIVATE);
    ShowWindow(nui_hwnd(w), SW_SHOWNOACTIVATE);
}

void WmCenter(WND *w)
{
    RECT r, wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    if (!GetWindowRect(nui_hwnd(w), &r)) return;
    SetWindowPos(nui_hwnd(w), NULL, wa.left + (wa.right - wa.left - (r.right - r.left)) / 2,
                 wa.top + (wa.bottom - wa.top - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void WmSetTitle(WND *w, const char *title)
{
    WCHAR t[128];
    wide(title, t, 128);
    SetWindowTextW(nui_hwnd(w), t);
}

void WmDestroyWindow(WND *w) { DestroyWindow(nui_hwnd(w)); }

void WmClientOrigin(const WND *w, int *x, int *y)
{
    POINT p = { 0, 0 };
    int s = nui_scale_of(w);
    ClientToScreen(nui_hwnd(w), &p);
    *x = p.x / s;
    *y = p.y / s;
}

bool WmActivateOpenWith(const char *title, const char *what);
bool WmActivateOpen(const char *title) { return WmActivateOpenWith(title, NULL); }

bool WmActivateOpenWith(const char *title, const char *what)
{
    WCHAR t[128];
    wide(title, t, 128);
    HWND h = FindWindowW(CLASS_NAME, t);
    if (!h) return false;
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    SetForegroundWindow(h);
    if (what) {
        COPYDATASTRUCT d = { OPEN_ID, (DWORD)strlen(what), (PVOID)what };
        DWORD_PTR r;
        SendMessageTimeoutW(h, WM_COPYDATA, 0, (LPARAM)&d, SMTO_ABORTIFHUNG, 5000, &r);
    }
    return true;
}

void WmSetClientSize(WND *w, int cw, int ch)
{
    HWND h = nui_hwnd(w);
    int s = nui_scale_of(w);
    RECT r = { 0, 0, cw * s, ch * s };
    AdjustWindowRectExForDpi(&r, (DWORD)GetWindowLongPtrW(h, GWL_STYLE), FALSE, (DWORD)GetWindowLongPtrW(h, GWL_EXSTYLE), GetDpiForWindow(h));
    SetWindowPos(h, NULL, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

int WmRun(void)
{
    MSG m;
    if (!g_open) return 1;
    while (GetMessageW(&m, NULL, 0, 0) > 0)
        DispatchMessageW(&m);                              /* no TranslateMessage: key() makes the characters */
    return (int)m.wParam;
}

typedef struct { int year, month, day, hour, minute, second; } UiTime;
void UiLocalTime(UiTime *out)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    *out = (UiTime){ st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond };
}

void UiLog(const char *fmt, ...)
{
    char buf[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    OutputDebugStringA(buf);
}

unsigned long long UiTicks(void) { return GetTickCount64() / 10; }
