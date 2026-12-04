/* Explorer renders the broker's Alt+Tab state into a non-activating HWND. */
#include "task_switcher.h"
#include "start.h"
#include <shellapi.h>
#include <string.h>
#include "../../../include/nova_gui_windows.h"
#include "../../../include/nova_shell_switcher_geometry.h"

__declspec(dllimport) BOOL WINAPI QueryFullProcessImageNameW(HANDLE, DWORD, LPWSTR, PDWORD);

enum { NEXT_TASK = 0x4e54, PREVIOUS_TASK = 0x4e55, SWITCH_TIMER = 14, SWITCH_ICON = 48 };
static const WCHAR switch_class[] = L"NovaExplorerTaskSwitcher";
static HWND popup;
static BOOL next_registered, previous_registered, watching;
static ATOM switch_atom;
static NovaGuiTaskSwitch state;
static NovaTaskSwitchLayout layout;
static unsigned first_card, visible_cards;
static HICON fallback_icon;
static struct { UINT32 hwnd; HICON icon; } card_icons[NOVA_GUI_WINDOW_LIMIT];

typedef struct { NovaGuiTaskSwitch *state; HWND old_selection; } TaskScan;

static BOOL CALLBACK collect_task(HWND window, LPARAM parameter)
{
    TaskScan *scan = (TaskScan *)(ULONG_PTR)parameter;
    NovaGuiTaskSwitch *tasks = scan->state;
    if (!IsWindowVisible(window) || window == popup || GetWindow(window, GW_OWNER) ||
        (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return TRUE;
    int index = (int)tasks->count;
    if (index >= NOVA_GUI_WINDOW_LIMIT) return TRUE;
    NovaGuiTaskItem *item = &tasks->items[index];
    item->hwnd = (UINT32)(ULONG_PTR)window;
    item->flags = NOVA_GUI_TASK_PRESENT | (IsIconic(window) ? NOVA_GUI_TASK_MINIMIZED : 0);
    WCHAR title[256] = {0};
    if (GetWindowTextW(window, title, 256) > 0)
        WideCharToMultiByte(CP_UTF8, 0, title, -1, item->title, sizeof(item->title), NULL, NULL);
    if (window == scan->old_selection) tasks->selected = tasks->count;
    tasks->count++;
    return TRUE;
}

static BOOL enumerate_tasks(NovaGuiTaskSwitch *tasks)
{
    HWND old = state.count && state.selected < state.count
             ? (HWND)(ULONG_PTR)state.items[state.selected].hwnd : NULL;
    HWND foreground = GetForegroundWindow();
    TaskScan scan = {.state = tasks, .old_selection = old};
    tasks->count = tasks->selected = 0;
    if (!EnumWindows(collect_task, (LPARAM)&scan)) return FALSE;
    if (!tasks->count) return FALSE;
    if (old) {
        BOOL found = FALSE;
        for (unsigned i = 0; i < tasks->count; ++i)
            if ((HWND)(ULONG_PTR)tasks->items[i].hwnd == old) { tasks->selected = i; found = TRUE; break; }
        if (!found) tasks->selected = 0;
    } else if (foreground) {
        for (unsigned i = 0; i < tasks->count; ++i)
            if ((HWND)(ULONG_PTR)tasks->items[i].hwnd == foreground) { tasks->selected = i; break; }
    }
    return TRUE;
}

static HICON window_process_icon(HWND window)
{
    DWORD pid, length = MAX_PATH;
    if (!GetWindowThreadProcessId(window, &pid)) return NULL;
    HANDLE process = OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, pid);
    if (!process) return NULL;
    WCHAR path[MAX_PATH];
    BOOL known = QueryFullProcessImageNameW(process, 0, path, &length);
    CloseHandle(process);
    SHFILEINFOW info;
    return known && SHGetFileInfoW(path, 0, &info, sizeof(info), SHGFI_ICON) ? info.hIcon : NULL;
}

static void switch_rectangle(HDC dc, RECT r, int radius, HBRUSH brush, HPEN pen)
{
    HGDIOBJ old_brush = SelectObject(dc, brush ? (HGDIOBJ)brush : GetStockObject(NULL_BRUSH));
    HGDIOBJ old_pen = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius * 2, radius * 2);
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);
}

static void switch_text(HDC dc, RECT r, LPCWSTR text, COLORREF color)
{
    SetTextColor(dc, color);
    DrawTextW(dc, text, -1, &r, DT_CENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
}

static void paint_switcher(HWND window)
{
    PAINTSTRUCT paint;
    HDC dc = BeginPaint(window, &paint);
    if (!dc) return;
    HBRUSH background = CreateSolidBrush(RGB(32, 32, 32));
    HBRUSH card = CreateSolidBrush(RGB(43, 43, 43));
    HBRUSH selected_card = CreateSolidBrush(RGB(58, 58, 58));
    HPEN border = CreatePen(PS_SOLID, 1, RGB(64, 64, 64));
    HPEN accent = CreatePen(PS_SOLID, 1, RGB(96, 184, 248));
    RECT client;
    GetClientRect(window, &client);
    if (background) FillRect(dc, &client, background);
    if (background && border) switch_rectangle(dc, client, 12, background, border);
    SetBkMode(dc, TRANSPARENT);
    for (unsigned slot = 0; slot < visible_cards; ++slot) {
        unsigned index = first_card + slot;
        const NovaGuiTaskItem *item = &state.items[index];
        if (!(item->flags & NOVA_GUI_TASK_PRESENT)) continue;
        int x = 20 + (int)(slot % layout.columns) * (SWITCHER_CARD_WIDTH + SWITCHER_CARD_GAP);
        int y = 20 + (int)(slot / layout.columns) * (SWITCHER_CARD_HEIGHT + SWITCHER_CARD_GAP);
        RECT tile = {x, y, x + SWITCHER_CARD_WIDTH, y + SWITCHER_CARD_HEIGHT};
        BOOL selected = index == state.selected;
        if (selected && selected_card && accent) {
            RECT outline = tile;
            InflateRect(&outline, 2, 2);
            switch_rectangle(dc, outline, 10, NULL, accent);
            switch_rectangle(dc, tile, 8, selected_card, accent);
        } else if (card && border) {
            switch_rectangle(dc, tile, 8, card, border);
        }
        HICON icon = card_icons[index].icon ? card_icons[index].icon : fallback_icon;
        if (icon) DrawIconEx(dc, x + (SWITCHER_CARD_WIDTH - SWITCH_ICON) / 2, y + 22,
                             icon, SWITCH_ICON, SWITCH_ICON, 0, NULL, DI_NORMAL);
        WCHAR title[NOVA_GUI_TASK_TITLE] = {0};
        MultiByteToWideChar(CP_UTF8, 0, item->title, -1, title, NOVA_GUI_TASK_TITLE);
        switch_text(dc, (RECT){x + 8, y + 84, tile.right - 8, y + 103}, title, RGB(242, 242, 242));
        if (item->flags & NOVA_GUI_TASK_MINIMIZED)
            switch_text(dc, (RECT){x, y + 104, tile.right, y + 125}, L"Minimized", RGB(178, 178, 178));
    }
    if (accent) DeleteObject(accent);
    if (border) DeleteObject(border);
    if (selected_card) DeleteObject(selected_card);
    if (card) DeleteObject(card);
    if (background) DeleteObject(background);
    EndPaint(window, &paint);
}

static LRESULT CALLBACK TaskSwitcherProc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_PAINT) {
        paint_switcher(window);
        return 0;
    }
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATEANDEAT;
    if (message == WM_NCDESTROY && popup == window) popup = NULL;
    return DefWindowProcW(window, message, wp, lp);
}

static BOOL create_switcher(HWND desktop)
{
    if (popup) return TRUE;
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW window = {.hInstance = instance, .lpszClassName = switch_class, .lpfnWndProc = TaskSwitcherProc};
    if (!switch_atom) switch_atom = RegisterClassW(&window);
    if (!switch_atom) return FALSE;
    popup = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, switch_class,
                            L"Task Switching", WS_POPUP, 0, 0, 1, 1, desktop, NULL, instance, NULL);
    return popup != NULL;
}

static void hide_switcher(HWND desktop)
{
    if (watching) KillTimer(desktop, SWITCH_TIMER);
    watching = FALSE;
    if (popup && IsWindowVisible(popup)) ShowWindow(popup, SW_HIDE);
}

static void update_switcher(HWND desktop, int step)
{
    NovaGuiTaskSwitch next = {0};
    if (!IsWindowVisible(desktop) || !enumerate_tasks(&next) || !next.count ||
        next.count > NOVA_GUI_WINDOW_LIMIT || next.selected >= next.count) {
        hide_switcher(desktop);
        return;
    }
    if (step) next.selected = (next.selected + next.count + step) % next.count;
    MONITORINFO monitor = {.cbSize = sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY), &monitor)) return;
    RECT screen = monitor.rcMonitor;
    int width = screen.right - screen.left, height = screen.bottom - screen.top;
    unsigned columns = NovaTaskSwitchColumns(width);
    int rows = (height - 108) / (SWITCHER_CARD_HEIGHT + SWITCHER_CARD_GAP);
    unsigned capacity = columns * (unsigned)(rows > 0 ? rows : 1);
    unsigned shown = next.count < capacity ? next.count : capacity;
    unsigned first = next.selected < capacity ? 0 : (next.selected / columns + 1) * columns - capacity;
    if (first + shown > next.count) shown = next.count - first;
    NovaTaskSwitchLayout position = NovaTaskSwitchLayoutFor(width, height, shown);
    position.x += screen.left;
    position.y += screen.top;

    BOOL was_visible = popup && IsWindowVisible(popup);
    if (!was_visible) ExplorerStartDismiss();
    if (!create_switcher(desktop)) return;
    if (was_visible && !memcmp(&next, &state, sizeof(state)) && !memcmp(&position, &layout, sizeof(layout))) return;
    state = next;
    first_card = first;
    visible_cards = shown;
    for (unsigned i = 0; i < NOVA_GUI_WINDOW_LIMIT; ++i) {
        UINT32 hwnd = i < next.count ? next.items[i].hwnd : 0;
        if (card_icons[i].hwnd != hwnd) {
            if (card_icons[i].icon) DestroyIcon(card_icons[i].icon);
            card_icons[i].hwnd = 0;
            card_icons[i].icon = NULL;
        }
        if (hwnd && i >= first && i < first + shown && !card_icons[i].hwnd) {
            card_icons[i].hwnd = hwnd;
            card_icons[i].icon = window_process_icon((HWND)(ULONG_PTR)hwnd);
        }
    }
    if (!fallback_icon)
        fallback_icon = LoadImageW(NULL, L"C:\\Windows\\Web\\Icons\\Beam\\file.ico", IMAGE_ICON,
                                   SWITCH_ICON, SWITCH_ICON, LR_LOADFROMFILE);
    if (!was_visible || memcmp(&position, &layout, sizeof(layout))) {
        layout = position;
        SetWindowPos(popup, HWND_TOPMOST, layout.x, layout.y, layout.w, layout.h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    InvalidateRect(popup, NULL, FALSE);
    if (!watching) watching = SetTimer(desktop, SWITCH_TIMER, 30, NULL) != 0;
}

void ExplorerTaskSwitcherRefresh(HWND desktop)
{
    if (!IsWindowVisible(desktop)) {
        ExplorerTaskSwitcherRelease(desktop);
        return;
    }
    if (!next_registered) next_registered = RegisterHotKey(desktop, NEXT_TASK, MOD_ALT, VK_TAB);
    if (!previous_registered) previous_registered = RegisterHotKey(desktop, PREVIOUS_TASK, MOD_ALT | MOD_SHIFT, VK_TAB);
}

BOOL ExplorerTaskSwitcherMessage(HWND desktop, UINT message, WPARAM parameter)
{
    if ((message == WM_HOTKEY && ((next_registered && parameter == NEXT_TASK) ||
                                  (previous_registered && parameter == PREVIOUS_TASK))) ||
        (message == WM_TIMER && parameter == SWITCH_TIMER)) {
        if (message == WM_HOTKEY) {
            update_switcher(desktop, parameter == PREVIOUS_TASK ? -1 : 1);
        } else if (!(GetAsyncKeyState(VK_MENU) & 0x8000)) {
            if (state.count && state.selected < state.count) {
                HWND chosen = (HWND)(ULONG_PTR)state.items[state.selected].hwnd;
                if (IsIconic(chosen)) ShowWindow(chosen, SW_RESTORE);
                SetForegroundWindow(chosen);
            }
            hide_switcher(desktop);
        } else {
            update_switcher(desktop, 0);
        }
        return TRUE;
    }
    return FALSE;
}

void ExplorerTaskSwitcherRelease(HWND desktop)
{
    hide_switcher(desktop);
    if (next_registered) UnregisterHotKey(desktop, NEXT_TASK);
    if (previous_registered) UnregisterHotKey(desktop, PREVIOUS_TASK);
    next_registered = previous_registered = FALSE;
    if (popup) DestroyWindow(popup);
    for (unsigned i = 0; i < NOVA_GUI_WINDOW_LIMIT; ++i)
        if (card_icons[i].icon) DestroyIcon(card_icons[i].icon);
    memset(card_icons, 0, sizeof(card_icons));
    if (fallback_icon) DestroyIcon(fallback_icon);
    fallback_icon = NULL;
}
