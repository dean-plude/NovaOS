/* Explorer's desktop lifetime and canonical USER32 shell window. */
#include <windows.h>
#include "explorer/wallpaper.h"
#include "explorer/dock.h"
#include "explorer/start.h"
#include "explorer/desktop_icons.h"

static LRESULT CALLBACK ShellWindowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_HOTKEY && ExplorerStartHotkey(hwnd, wp)) return 0;
    if (msg == WM_PAINT && ExplorerWallpaperPaint(hwnd)) return 0;
    if (msg == WM_TIMER && wp == EXPLORER_DESKTOP_ICONS_TIMER) {
        ExplorerDesktopIconsTick(hwnd);
        return 0;
    }
    if ((msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) &&
        ExplorerDesktopIconsClick(hwnd, msg, lp)) return 0;
    if (msg == WM_CONTEXTMENU && ExplorerDesktopContextMenu(hwnd, lp)) return 0;
    if ((msg == WM_MEASUREITEM || msg == WM_DRAWITEM) &&
        ExplorerDesktopMenuMessage(hwnd, msg, lp)) return TRUE;
    if (msg == WM_DISPLAYCHANGE || msg == WM_SETTINGCHANGE) {
        ExplorerWallpaperRefresh(hwnd);
        ExplorerDesktopIconsRefresh(hwnd);
        ExplorerDockRefresh(hwnd, ExplorerStartToggle);
        ExplorerStartRefresh(hwnd);
        return 0;
    }
    if (msg == WM_DESTROY) {
        ExplorerDesktopIconsRelease(hwnd);
        ExplorerStartRelease(hwnd);
        ExplorerDockRelease();
        ExplorerWallpaperRelease();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int main(void)
{
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW window_class = {
        .style = CS_DBLCLKS,
        .lpfnWndProc = ShellWindowProc,
        .hInstance = instance,
        .lpszClassName = L"NovaExplorerDesktop",
    };
    if (!RegisterClassW(&window_class)) return 1;

    /* The root owns shell lifetime while visible shell surfaces are migrated. */
    HWND root = CreateWindowExW(WS_EX_NOACTIVATE, window_class.lpszClassName, L"Program Manager",
                                WS_POPUP, 0, 0, 1, 1, NULL, NULL, instance, NULL);
    if (!root) return 1;
    if (!SetShellWindow(root)) {
        DestroyWindow(root);
        return 1;
    }

    ExplorerWallpaperRefresh(root);
    ExplorerDesktopIconsRefresh(root);
    ExplorerDockRefresh(root, ExplorerStartToggle);
    ExplorerStartRefresh(root);
    MSG msg;
    BOOL result;
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return result < 0 ? 1 : (int)msg.wParam;
}
