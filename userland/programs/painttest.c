/* painttest.exe — the standard controls paint into a DC that comes with
 * WM_PAINT, as Windows' controls do.  Delphi's VCL (WinSCP, HeidiSQL,
 * Total Commander) double buffers a window: it calls BeginPaint itself,
 * then sends the control WM_PAINT with a memory DC in wParam and copies
 * that DC to the screen.  A control that ignores wParam and calls
 * BeginPaint again paints nothing anyone sees.
 *
 * For each control: a memory DC filled with one colour is handed over in
 * WM_PAINT, and the control must have drawn into it (a pixel of another
 * colour, a dark one where it has text); WM_PAINT with no DC still paints
 * (validates) the window as before.  Last, a window that invalidates itself
 * in every WM_PAINT must still get its frames to the screen. */
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <commctrl.h>

static int pass, fail;
#define CHECK(what, cond) do { if (cond) pass++; else { fail++; printf("FAIL: %s (line %d)\n", what, __LINE__); fflush(stdout); } } while (0)

#define W 160
#define H 80
#define FILL 0x00FF00FFu                   /* magenta in the DIB (0x00RRGGBB) */

static DWORD *bits;
static HDC mem;

static void clear(void)
{
    for (int i = 0; i < W * H; i++) bits[i] = FILL;
}

/* pixels other than the fill; dark ones (text: less than half bright) */
static void count(int *other, int *dark)
{
    *other = *dark = 0;
    GdiFlush();
    for (int i = 0; i < W * H; i++) {
        DWORD p = bits[i] & 0xFFFFFF;
        if (p == FILL) continue;
        (*other)++;
        if (((p >> 16) & 255) * 30 + ((p >> 8) & 255) * 59 + (p & 255) * 11 < 128 * 100) (*dark)++;   /* (a header's slate blue too) */
    }
}

static void one(const char *name, HWND c, int text)
{
    char what[96];
    snprintf(what, sizeof what, "%s created", name);
    CHECK(what, c != NULL);
    if (!c) return;
    clear();
    SendMessageW(c, WM_PAINT, (WPARAM)mem, 0);
    int other, dark;
    count(&other, &dark);
    snprintf(what, sizeof what, "%s paints into the DC in wParam (%d pixels)", name, other);
    CHECK(what, other > 0);
    if (text) {
        snprintf(what, sizeof what, "%s draws its text there (%d dark pixels)", name, dark);
        CHECK(what, dark > 0);
    }
    /* the window itself still paints as before */
    InvalidateRect(c, NULL, TRUE);
    SendMessageW(c, WM_PAINT, 0, 0);
    RECT u;
    snprintf(what, sizeof what, "%s: WM_PAINT with no DC validates the window", name);
    CHECK(what, !GetUpdateRect(c, &u, FALSE));
}

/* A window that invalidates itself as it paints (ShareX's region capture,
 * an animation) always waits to be painted again and its thread never goes
 * idle: its frames must still reach the screen */
static int g_paints;
static LRESULT CALLBACK busy_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        HBRUSH b = CreateSolidBrush(RGB(0, 200, 0));
        FillRect(dc, &r, b);
        DeleteObject(b);
        InvalidateRect(h, NULL, FALSE);           /* (the next frame, straight away) */
        EndPaint(h, &ps);
        g_paints++;
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void self_invalidating(HINSTANCE hi)
{
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = busy_proc; wc.hInstance = hi; wc.lpszClassName = L"painttest busy";
    RegisterClassW(&wc);
    HWND h = CreateWindowExW(WS_EX_TOPMOST, L"painttest busy", L"busy", WS_POPUP | WS_VISIBLE, 100, 100, 200, 100, NULL, NULL, hi, NULL);
    CHECK("self-invalidating window", h != NULL);
    if (!h) return;
    DWORD start = GetTickCount();
    MSG m;
    while (GetTickCount() - start < 1500)
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE) && GetTickCount() - start < 1500) { TranslateMessage(&m); DispatchMessageW(&m); }
    HDC sdc = GetDC(NULL);                      /* (what the screen shows there, as capture programs read it) */
    bits[0] = FILL;
    BitBlt(mem, 0, 0, 1, 1, sdc, 200, 150, SRCCOPY);
    GdiFlush();
    ReleaseDC(NULL, sdc);
    DWORD c = bits[0] & 0xFFFFFF;               /* (0x00RRGGBB) */
    int green = (c >> 16) < 40 && ((c >> 8) & 0xFF) > 160 && (c & 0xFF) < 40;
    CHECK("self-invalidating window painted many times", g_paints > 10);
    CHECK("self-invalidating window's frames reach the screen", green);
    if (!green) printf("  screen pixel %06lx after %d paints\n", (unsigned long)c, g_paints);
    sdc = GetDC(NULL);                          /* (colour pickers read the screen with GetPixel) */
    COLORREF gp = GetPixel(sdc, 200, 150);
    ReleaseDC(NULL, sdc);
    CHECK("GetPixel on the screen gives what BitBlt does", gp == RGB(c >> 16, (c >> 8) & 0xFF, c & 0xFF));
    if (gp != RGB(c >> 16, (c >> 8) & 0xFF, c & 0xFF)) printf("  GetPixel %06lx, BitBlt %06lx\n", (unsigned long)gp, (unsigned long)c);
    DestroyWindow(h);
}

int main(void)
{
    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_WIN95_CLASSES };
    InitCommonControlsEx(&icc);
    HINSTANCE hi = GetModuleHandleW(NULL);
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = DefWindowProcW; wc.hInstance = hi; wc.lpszClassName = L"painttest";
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1); wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassW(&wc);
    HWND top = CreateWindowExW(0, L"painttest", L"painttest", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                               60, 60, 600, 500, NULL, NULL, hi, NULL);
    CHECK("window", top != NULL);

    BITMAPINFO bi = {0};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    HDC sdc = GetDC(NULL);
    HBITMAP bmp = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    mem = CreateCompatibleDC(sdc);
    ReleaseDC(NULL, sdc);
    CHECK("memory DC", bmp && mem && bits);
    if (!bmp || !mem || !bits) { printf("painttest: %d passed, %d failed\n", pass, fail); return 1; }
    SelectObject(mem, bmp);

#define MK(cls, txt, style) CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | (style), 10, 10, W, H, top, NULL, hi, NULL)
    one("edit", MK(L"EDIT", L"Hello", WS_BORDER), 1);
    one("button", MK(L"BUTTON", L"Connect", BS_PUSHBUTTON), 1);
    one("check box", MK(L"BUTTON", L"Remember", BS_AUTOCHECKBOX), 1);
    one("static", MK(L"STATIC", L"Port number", SS_LEFT), 1);
    HWND lb = MK(L"LISTBOX", NULL, WS_BORDER);
    if (lb) SendMessageW(lb, LB_ADDSTRING, 0, (LPARAM)L"Site one");
    one("list box", lb, 1);
    HWND cb = MK(L"COMBOBOX", NULL, CBS_DROPDOWNLIST);
    if (cb) { SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)L"SFTP"); SendMessageW(cb, CB_SETCURSEL, 0, 0); }
    one("combo box", cb, 1);
    one("scroll bar", MK(L"SCROLLBAR", NULL, SBS_HORZ), 0);

    HWND tv = MK(WC_TREEVIEWW, NULL, WS_BORDER | TVS_HASLINES);
    if (tv) {
        TVINSERTSTRUCTW is = {0};
        is.hParent = TVI_ROOT; is.hInsertAfter = TVI_LAST;
        is.item.mask = TVIF_TEXT; is.item.pszText = L"My sites";
        SendMessageW(tv, TVM_INSERTITEMW, 0, (LPARAM)&is);
    }
    one("tree view", tv, 1);
    HWND lv = MK(WC_LISTVIEWW, NULL, WS_BORDER | LVS_LIST);
    if (lv) {
        LVITEMW it = {0};
        it.mask = LVIF_TEXT; it.pszText = L"readme.txt";
        SendMessageW(lv, LVM_INSERTITEMW, 0, (LPARAM)&it);
    }
    one("list view", lv, 1);
    HWND hd = MK(WC_HEADERW, NULL, 0);
    if (hd) {
        HDITEMW it = {0};
        it.mask = HDI_TEXT | HDI_WIDTH; it.pszText = L"Name"; it.cxy = 100;
        SendMessageW(hd, HDM_INSERTITEMW, 0, (LPARAM)&it);
    }
    one("header", hd, 1);
    HWND pb = MK(PROGRESS_CLASSW, NULL, 0);
    if (pb) SendMessageW(pb, PBM_SETPOS, 50, 0);
    one("progress bar", pb, 0);
    HWND sb = CreateWindowExW(0, STATUSCLASSNAMEW, L"Connected", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, top, NULL, hi, NULL);
    one("status bar", sb, 1);
    HWND tab = MK(WC_TABCONTROLW, NULL, 0);
    if (tab) {
        TCITEMW it = {0};
        it.mask = TCIF_TEXT; it.pszText = L"Session";
        SendMessageW(tab, TCM_INSERTITEMW, 0, (LPARAM)&it);
    }
    one("tab control", tab, 1);
    one("trackbar", MK(TRACKBAR_CLASSW, NULL, 0), 0);
    one("up-down", MK(UPDOWN_CLASSW, NULL, 0), 0);
    one("link", MK(WC_LINK, L"<a>Help</a>", 0), 0);
    HWND tb = CreateWindowExW(0, TOOLBARCLASSNAMEW, NULL, WS_CHILD | WS_VISIBLE | TBSTYLE_LIST, 0, 0, 0, 0, top, NULL, hi, NULL);
    if (tb) {
        SendMessageW(tb, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
        TBBUTTON b = {0};
        b.iBitmap = I_IMAGENONE; b.fsState = TBSTATE_ENABLED; b.fsStyle = BTNS_BUTTON | BTNS_SHOWTEXT;
        b.iString = (INT_PTR)L"Upload";
        SendMessageW(tb, TB_ADDBUTTONSW, 1, (LPARAM)&b);
        SendMessageW(tb, TB_AUTOSIZE, 0, 0);
    }
    one("toolbar", tb, 0);

    DestroyWindow(top);
    self_invalidating(hi);
    DeleteDC(mem);
    DeleteObject(bmp);
    printf("painttest: %d passed, %d failed (%d-bit)\n", pass, fail, (int)sizeof(void *) * 8);
    return fail ? 1 : 0;
}
