#include "titlebar.h"

#include <commctrl.h>
#include <shellapi.h>
#include <string.h>

enum {
    EXPLORER_TITLEBAR_ICON = 4101,
    EXPLORER_TITLEBAR_TEXT,
    EXPLORER_TITLEBAR_MINIMIZE,
    EXPLORER_TITLEBAR_MAXIMIZE,
    EXPLORER_TITLEBAR_CLOSE,
};

struct ExplorerTitleBar {
    HWND owner;
    HWND background;
    HWND icon;
    HWND text;
    HWND minimize;
    HWND maximize;
    HWND close;
    HBRUSH brush;
    HICON app_icon;
    HFONT font;
    int height;
};

static LRESULT CALLBACK titlebar_drag_input(HWND window, UINT message, WPARAM wparam,
                                             LPARAM lparam, UINT_PTR subclass,
                                             DWORD_PTR context)
{
    (void)lparam;
    (void)subclass;
    HWND owner = (HWND)context;
    if (message == WM_LBUTTONDOWN) {
        ReleaseCapture();
        SendMessageW(owner, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        return 0;
    }
    if (message == WM_LBUTTONDBLCLK) {
        SendMessageW(owner, WM_SYSCOMMAND,
                     IsZoomed(owner) ? SC_RESTORE : SC_MAXIMIZE, 0);
        return 0;
    }
    return DefSubclassProc(window, message, wparam, lparam);
}

static HWND create_static(HWND parent, HINSTANCE instance, int id, DWORD style)
{
    return CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | style,
                           0, 0, 0, 0, parent, (HMENU)(INT_PTR)id, instance, NULL);
}

ExplorerTitleBar *ExplorerTitleBarCreate(HWND owner, HINSTANCE instance, LPCWSTR title)
{
    if (!owner || !IsWindow(owner) || !instance) return NULL;
    ExplorerTitleBar *bar = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*bar));
    if (!bar) return NULL;
    bar->owner = owner;
    bar->brush = CreateSolidBrush(RGB(243, 243, 243));
    bar->background = create_static(owner, instance, 0, SS_NOTIFY);
    bar->icon = create_static(owner, instance, EXPLORER_TITLEBAR_ICON, SS_ICON | SS_NOTIFY);
    bar->text = create_static(owner, instance, EXPLORER_TITLEBAR_TEXT, SS_LEFT | SS_NOTIFY);
    bar->minimize = CreateWindowExW(0, L"BUTTON", L"−",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_FLAT,
                                    0, 0, 0, 0, owner,
                                    (HMENU)(INT_PTR)EXPLORER_TITLEBAR_MINIMIZE,
                                    instance, NULL);
    bar->maximize = CreateWindowExW(0, L"BUTTON", L"□",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_FLAT,
                                    0, 0, 0, 0, owner,
                                    (HMENU)(INT_PTR)EXPLORER_TITLEBAR_MAXIMIZE,
                                    instance, NULL);
    bar->close = CreateWindowExW(0, L"BUTTON", L"×",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_FLAT,
                                 0, 0, 0, 0, owner,
                                 (HMENU)(INT_PTR)EXPLORER_TITLEBAR_CLOSE,
                                 instance, NULL);
    if (!bar->brush || !bar->background || !bar->icon || !bar->text ||
        !bar->minimize || !bar->maximize || !bar->close) {
        ExplorerTitleBarDestroy(bar);
        return NULL;
    }

    SHSTOCKICONINFO stock = {.cbSize = sizeof(stock)};
    if (SUCCEEDED(SHGetStockIconInfo(SIID_FOLDER, SHGSI_ICON | SHGSI_SMALLICON, &stock)))
        bar->app_icon = stock.hIcon;
    if (bar->app_icon) SendMessageW(bar->icon, STM_SETICON, (WPARAM)bar->app_icon, 0);
    ExplorerTitleBarSetTitle(bar, title ? title : L"File Explorer");
    HWND drag_windows[] = {bar->background, bar->icon, bar->text};
    for (unsigned i = 0; i < ARRAYSIZE(drag_windows); ++i) {
        if (!SetWindowSubclass(drag_windows[i], titlebar_drag_input, 1, (DWORD_PTR)owner)) {
            ExplorerTitleBarDestroy(bar);
            return NULL;
        }
    }
    return bar;
}

void ExplorerTitleBarDestroy(ExplorerTitleBar *bar)
{
    if (!bar) return;
    HWND controls[] = {bar->background, bar->icon, bar->text,
                       bar->minimize, bar->maximize, bar->close};
    for (unsigned i = 0; i < ARRAYSIZE(controls); ++i)
        if (controls[i] && IsWindow(controls[i])) DestroyWindow(controls[i]);
    if (bar->app_icon) DestroyIcon(bar->app_icon);
    if (bar->brush) DeleteObject(bar->brush);
    HeapFree(GetProcessHeap(), 0, bar);
}

void ExplorerTitleBarLayout(ExplorerTitleBar *bar, int width, UINT dpi)
{
    if (!bar || width <= 0) return;
    if (!dpi) dpi = 96;
    bar->height = MulDiv(32, dpi, 96);
    int button_width = MulDiv(46, dpi, 96);
    int icon_size = MulDiv(18, dpi, 96);
    int icon_x = MulDiv(12, dpi, 96);
    int icon_y = (bar->height - icon_size) / 2;
    int right = width;
    SetWindowPos(bar->background, HWND_BOTTOM, 0, 0, width, bar->height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetWindowPos(bar->close, HWND_TOP, right - button_width, 0, button_width, bar->height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    right -= button_width;
    SetWindowPos(bar->maximize, HWND_TOP, right - button_width, 0, button_width, bar->height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    right -= button_width;
    SetWindowPos(bar->minimize, HWND_TOP, right - button_width, 0, button_width, bar->height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetWindowPos(bar->icon, HWND_TOP, icon_x, icon_y, icon_size, icon_size,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    int text_x = icon_x + icon_size + MulDiv(8, dpi, 96);
    SetWindowPos(bar->text, HWND_TOP, text_x, 0,
                 right - text_x - MulDiv(8, dpi, 96), bar->height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void ExplorerTitleBarSetFont(ExplorerTitleBar *bar, HFONT font)
{
    if (!bar || !font) return;
    bar->font = font;
    HWND controls[] = {bar->text, bar->minimize, bar->maximize, bar->close};
    for (unsigned i = 0; i < ARRAYSIZE(controls); ++i)
        SendMessageW(controls[i], WM_SETFONT, (WPARAM)font, TRUE);
}

void ExplorerTitleBarSetTitle(ExplorerTitleBar *bar, LPCWSTR title)
{
    if (!bar || !bar->text) return;
    SetWindowTextW(bar->text, title ? title : L"File Explorer");
}

BOOL ExplorerTitleBarHandleCommand(ExplorerTitleBar *bar, UINT command)
{
    if (!bar || !IsWindow(bar->owner)) return FALSE;
    switch (command) {
    case EXPLORER_TITLEBAR_MINIMIZE:
        SendMessageW(bar->owner, WM_SYSCOMMAND, SC_MINIMIZE, 0);
        return TRUE;
    case EXPLORER_TITLEBAR_MAXIMIZE:
        SendMessageW(bar->owner, WM_SYSCOMMAND,
                     IsZoomed(bar->owner) ? SC_RESTORE : SC_MAXIMIZE, 0);
        return TRUE;
    case EXPLORER_TITLEBAR_CLOSE:
        SendMessageW(bar->owner, WM_SYSCOMMAND, SC_CLOSE, 0);
        return TRUE;
    default:
        return FALSE;
    }
}

HBRUSH ExplorerTitleBarControlColor(ExplorerTitleBar *bar, HDC dc, HWND control)
{
    if (!bar || !dc || !control) return NULL;
    if (control == bar->background || control == bar->icon || control == bar->text) {
        SetBkColor(dc, RGB(243, 243, 243));
        SetTextColor(dc, RGB(32, 32, 32));
        SetBkMode(dc, TRANSPARENT);
        return bar->brush;
    }
    return NULL;
}

int ExplorerTitleBarHeight(const ExplorerTitleBar *bar, UINT dpi)
{
    if (bar && bar->height > 0) return bar->height;
    return MulDiv(32, dpi ? dpi : 96, 96);
}
