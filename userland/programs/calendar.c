/* The independent Calendar process renders the shared month view through GDI32. */
#include <windows.h>
#include <stdbool.h>
#include <stdio.h>

#include "native_window_paint.h"
#define CALENDAR_WIN32
#include "calendar/calendar_view.h"
#define RECT(x,y,w,h) NATIVE_RECT(x,y,w,h)
#define GDI_BLACK RGB(0,0,0)

static HFONT heading, bold;
static CalendarMonth month;
#ifdef NOVA_SHELL_RING3
static HWND shell_calendar_window;
#endif

static void draw_styled(HFONT style, int x, int y, const char *s, GdiColor color)
{
    HGDIOBJ old = SelectObject(dc, style);
    GdiTextT(x, y, s, color);
    SelectObject(dc, old);
}

static void GdiTextLarge(int x, int y, const char *s, GdiColor color)
{
    draw_styled(heading, x, y, s, color);
}

static void GdiTextBold(int x, int y, const char *s, GdiColor color)
{
    draw_styled(bold, x, y, s, color);
}

static void GdiFillCircle(int x, int y, int radius, GdiColor color)
{
    HBRUSH brush = CreateSolidBrush(color);
    if (!brush) return;
    HGDIOBJ old_brush = SelectObject(dc, brush);
    HGDIOBJ old_pen = SelectObject(dc, GetStockObject(NULL_PEN));
    Ellipse(dc, px(x - radius), px(y - radius), px(x + radius + 1), px(y + radius + 1));
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);
    DeleteObject(brush);
}

#include "calendar/calendar_month.inc"

static CalendarTime local_time(void)
{
    SYSTEMTIME now;
    GetLocalTime(&now);
    return (CalendarTime){ now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute };
}

static void set_month_from_clock(void)
{
    CalendarTime now = local_time();
    month = (CalendarMonth){ now.year, now.month };
}

static void reset_fonts(HWND window)
{
    UINT current = GetDpiForWindow(window);
    dpi = current ? current : 96;
    if (font) DeleteObject(font);
    if (heading) DeleteObject(heading);
    if (bold) DeleteObject(bold);
    font = CreateFontW(-px(13),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,0,0,L"Inter");
    heading = CreateFontW(-px(22),0,0,0,600,0,0,0,DEFAULT_CHARSET,0,0,0,0,L"Inter");
    bold = CreateFontW(-px(13),0,0,0,600,0,0,0,DEFAULT_CHARSET,0,0,0,0,L"Inter");
}

static void paint(HWND window)
{
    PAINTSTRUCT paint_state;
    dc = BeginPaint(window, &paint_state);
    update = paint_state.rcPaint;
    GdiRect area = client(window);
    GdiSetClip(area);
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ old = SelectObject(dc, font);
    GdiFillRect(area, UI_BG);
    CalendarPaint(&month, area, local_time(), snprintf);
    SelectObject(dc, old);
    EndPaint(window, &paint_state);
}

static bool contains(GdiRect box, int x, int y)
{
    return x >= box.x && x < box.x + box.w && y >= box.y && y < box.y + box.h;
}

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    switch (message) {
    case WM_CREATE:
        reset_fonts(window);
        SetTimer(window, 1, 1000, NULL);
        return 0;
    case WM_DPICHANGED: {
        RECT *target = (RECT *)lp;
        reset_fonts(window);
        SetWindowPos(window, NULL, target->left, target->top,
                     target->right - target->left, target->bottom - target->top,
                     SWP_NOACTIVATE | SWP_NOZORDER);
        return 0;
    }
    case WM_TIMER:
        InvalidateRect(window, NULL, FALSE);
        return 0;
#ifdef NOVA_SHELL_RING3
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) ShowWindow(window, SW_HIDE);
        return 0;
#endif
    case WM_PAINT:
        paint(window);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        int x = logical((short)LOWORD(lp)), y = logical((short)HIWORD(lp));
        int width = client(window).w;
        if (contains(CalendarMonthButton(width, false), x, y)) CalendarMoveMonth(&month, -1);
        else if (contains(CalendarMonthButton(width, true), x, y)) CalendarMoveMonth(&month, 1);
        InvalidateRect(window, NULL, FALSE);
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_LEFT || wp == VK_PRIOR) CalendarMoveMonth(&month, -1);
        else if (wp == VK_RIGHT || wp == VK_NEXT) CalendarMoveMonth(&month, 1);
        else if (wp == VK_HOME) set_month_from_clock();
        else break;
        InvalidateRect(window, NULL, FALSE);
        return 0;
    case WM_DESTROY:
        KillTimer(window, 1);
        DeleteObject(font);
        DeleteObject(heading);
        DeleteObject(bold);
#ifdef NOVA_SHELL_RING3
        if (window == shell_calendar_window) shell_calendar_window = NULL;
#else
        PostQuitMessage(0);
#endif
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

#ifdef NOVA_SHELL_RING3
BOOL NovaShellCalendarToggle(HWND anchor)
{
    if (shell_calendar_window && IsWindow(shell_calendar_window)) {
        if (IsWindowVisible(shell_calendar_window)) {
            ShowWindow(shell_calendar_window, SW_HIDE);
            return TRUE;
        }
        ShowWindow(shell_calendar_window, SW_SHOW);
        SetForegroundWindow(shell_calendar_window);
        return TRUE;
    }

    static ATOM calendar_class;
    HINSTANCE instance = GetModuleHandleW(NULL);
    if (!calendar_class) {
        WNDCLASSW cls = { .style = CS_DBLCLKS, .lpfnWndProc = window_proc,
                          .hInstance = instance, .lpszClassName = L"NovaShellCalendar" };
        calendar_class = RegisterClassW(&cls);
    }
    if (!calendar_class) return FALSE;

    UINT initial_dpi = GetDpiForSystem();
    if (initial_dpi) dpi = initial_dpi;
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    RECT frame = { 0, 0, px(CALENDAR_CLIENT_WIDTH), px(420) };
    if (!AdjustWindowRectExForDpi(&frame, style, FALSE, WS_EX_TOOLWINDOW, dpi)) return FALSE;
    int width = frame.right - frame.left, height = frame.bottom - frame.top;
    RECT anchor_rect = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (anchor && !GetWindowRect(anchor, &anchor_rect)) return FALSE;
    int x = anchor_rect.right - width;
    int y = anchor_rect.top - height - 8;
    if (y < 0) y = anchor_rect.bottom + 8;
    int screen_w = GetSystemMetrics(SM_CXSCREEN), screen_h = GetSystemMetrics(SM_CYSCREEN);
    if (x + width > screen_w) x = screen_w - width;
    if (x < 0) x = 0;
    if (y + height > screen_h) y = screen_h - height;
    if (y < 0) y = 0;

    set_month_from_clock();
    shell_calendar_window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        L"NovaShellCalendar", L"Calendar", style, x, y, width, height,
        anchor, NULL, instance, NULL);
    if (!shell_calendar_window) return FALSE;
    ShowWindow(shell_calendar_window, SW_SHOWNORMAL);
    SetForegroundWindow(shell_calendar_window);
    return TRUE;
}
#else
int main(void)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    set_month_from_clock();
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW window_class = { .style = CS_DBLCLKS, .lpfnWndProc = window_proc,
                               .hInstance = instance, .lpszClassName = L"NovaCalendar" };
    if (!RegisterClassW(&window_class)) return 1;
    DWORD style = WS_OVERLAPPEDWINDOW;
    UINT initial_dpi = GetDpiForSystem();
    if (initial_dpi) dpi = initial_dpi;
    RECT frame = { 0, 0, px(CALENDAR_CLIENT_WIDTH), px(420) };
    AdjustWindowRectExForDpi(&frame, style, FALSE, WS_EX_TOOLWINDOW, dpi);
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, window_class.lpszClassName, L"Calendar",
                                  style, CW_USEDEFAULT, CW_USEDEFAULT, frame.right - frame.left,
                                  frame.bottom - frame.top, NULL, NULL, instance, NULL);
    if (!window) return 1;
    ShowWindow(window, SW_SHOW);
    UpdateWindow(window);
    MSG event;
    BOOL next;
    while ((next = GetMessageW(&event, NULL, 0, 0)) > 0) {
        TranslateMessage(&event);
        DispatchMessageW(&event);
    }
    return next < 0 ? 1 : (int)event.wParam;
}
#endif
