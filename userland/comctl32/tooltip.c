/*
 * Hover and tracking tooltips keep the caller's tool registrations and use the same
 * background and text properties as the other common controls.
 */
#include "cc.h"

typedef struct TipTool {
    struct TipTool *next;
    TOOLINFOW info;
    WCHAR *text;
    UINT_PTR serial;
    HWND subclassed;
} TipTool;

typedef struct {
    TipTool *tools, *visible, *hover;
    POINT position, tracking_position;
    HFONT font;
    UINT delays[4], hover_delay;
    UINT_PTR serial;
    int max_width;
    BOOL active, pending;
} Tip;

#define TIP_TEXT_OFFSET (offsetof(TOOLINFOW, lpszText) + sizeof(LPWSTR))
enum { TIP_SHOW_TIMER = 1, TIP_POP_TIMER, TIP_WATCH_TIMER };

static LRESULT CALLBACK tip_subclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data);

static HWND tip_source(const TipTool *tool)
{
    return tool->info.uFlags & TTF_IDISHWND ? (HWND)tool->info.uId : tool->info.hwnd;
}

static HWND tip_subclass_source(HWND hwnd, const TipTool *tool)
{
    UINT flags = tool->info.uFlags;
    if ((flags & (TTF_SUBCLASS | TTF_TRACK)) != TTF_SUBCLASS) return NULL;
    HWND source = tip_source(tool);
    if (source == hwnd || GetWindowThreadProcessId(source, NULL) != GetCurrentThreadId()) return NULL;
    return SetWindowSubclass(source, tip_subclass, (UINT_PTR)hwnd, 0) ? source : NULL;
}

static void tip_unsubclass_unused(HWND hwnd, const Tip *tip, HWND source)
{
    if (!source) return;
    for (const TipTool *tool = tip->tools; tool; tool = tool->next)
        if (tool->subclassed == source) return;
    RemoveWindowSubclass(source, tip_subclass, (UINT_PTR)hwnd);
}

static TipTool **tip_find(Tip *tip, const TOOLINFOW *info)
{
    if (!info || info->cbSize < TIP_TEXT_OFFSET) return NULL;
    TipTool **link = &tip->tools;
    while (*link && ((*link)->info.hwnd != info->hwnd || (*link)->info.uId != info->uId))
        link = &(*link)->next;
    return link;
}

static BOOL tip_copy_text(HINSTANCE inst, const void *value, BOOL wide, WCHAR **output)
{
    WCHAR *text = NULL;
    ULONG_PTR id = (ULONG_PTR)value;
    if (id && id != ~(ULONG_PTR)0) {
        if (id <= 0xffff) {
            WCHAR resource[512];
            if (LoadStringW(inst, (UINT)id, resource, ARRAYSIZE(resource))) {
                text = wdup(resource);
                if (!text) return FALSE;
            }
        } else if (wide) {
            text = wdup(value);
            if (!text) return FALSE;
        } else {
            const char *ansi = value;
            int n = MultiByteToWideChar(CP_ACP, 0, ansi, -1, NULL, 0);
            if (n <= 0) return FALSE;
            text = malloc((size_t)n * sizeof(WCHAR));
            if (!text) return FALSE;
            if (!MultiByteToWideChar(CP_ACP, 0, ansi, -1, text, n)) { free(text); return FALSE; }
        }
    }
    *output = text;
    return TRUE;
}

static BOOL tip_set_tool(HWND hwnd, Tip *tip, TipTool *tool, const TOOLINFOW *info, BOOL wide)
{
    TOOLINFOW copy = {0};
    memcpy(&copy, info, MIN((size_t)info->cbSize, sizeof(copy)));
    WCHAR *text;
    if (!tip_copy_text(copy.hinst, copy.lpszText, wide, &text)) return FALSE;
    BOOL literal = (ULONG_PTR)copy.lpszText > 0xffff && copy.lpszText != LPSTR_TEXTCALLBACKW;
    if (literal) copy.lpszText = text;
    HWND previous = tool->subclassed;
    free(tool->text);
    tool->info = copy;
    tool->text = text;
    tool->serial = ++tip->serial;
    tool->subclassed = tip_subclass_source(hwnd, tool);
    if (previous != tool->subclassed) tip_unsubclass_unused(hwnd, tip, previous);
    return TRUE;
}

static void tip_hide(HWND hwnd, Tip *tip)
{
    tip->visible = NULL;
    KillTimer(hwnd, TIP_POP_TIMER);
    if (IsWindowVisible(hwnd)) ShowWindow(hwnd, SW_HIDE);
}

static void tip_cancel_hover(HWND hwnd, Tip *tip)
{
    tip->hover = NULL;
    tip->pending = FALSE;
    KillTimer(hwnd, TIP_SHOW_TIMER);
    KillTimer(hwnd, TIP_WATCH_TIMER);
}

static void tip_stop_hover(HWND hwnd, Tip *tip)
{
    tip_cancel_hover(hwnd, tip);
    if (tip->visible && !(tip->visible->info.uFlags & TTF_TRACK)) tip_hide(hwnd, tip);
}

static UINT tip_text_flags(HWND hwnd, const Tip *tip)
{
    UINT flags = tip->max_width > 0 ? DT_WORDBREAK : DT_SINGLELINE;
    if (GetWindowLongW(hwnd, GWL_STYLE) & TTS_NOPREFIX) flags |= DT_NOPREFIX;
    return flags;
}

static void tip_place(HWND hwnd, Tip *tip)
{
    if (!tip->visible) return;
    if (!tip->visible->text || !tip->visible->text[0]) { tip_hide(hwnd, tip); return; }
    HDC dc = GetDC(hwnd);
    if (!dc) return;
    HFONT font = tip->font ? tip->font : cc_font_for(hwnd);
    HGDIOBJ previous = SelectObject(dc, font);
    RECT bounds = { 0, 0, MAX(0, tip->max_width), 0 };
    DrawTextW(dc, tip->visible->text, -1, &bounds, tip_text_flags(hwnd, tip) | DT_CALCRECT);
    SelectObject(dc, previous);
    ReleaseDC(hwnd, dc);
    int dpi_scale = cc_k(hwnd);
    int width = bounds.right + 12 * dpi_scale, height = bounds.bottom + 8 * dpi_scale;
    int x = tip->position.x, y = tip->position.y;
    if (!(tip->visible->info.uFlags & TTF_ABSOLUTE)) y += 16 * dpi_scale;
    if ((tip->visible->info.uFlags & (TTF_CENTERTIP | TTF_TRACK)) == TTF_CENTERTIP) {
        RECT area = tip->visible->info.rect;
        HWND source = tip_source(tip->visible);
        if (tip->visible->info.uFlags & TTF_IDISHWND) GetWindowRect(source, &area);
        else MapWindowPoints(source, NULL, (POINT *)&area, 2);
        x = area.left + (area.right - area.left - width) / 2;
        y = area.bottom;
    }
    MONITORINFO monitor = { .cbSize = sizeof(monitor) };
    if (GetMonitorInfoW(MonitorFromPoint(tip->position, MONITOR_DEFAULTTONEAREST), &monitor)) {
        x = MAX(monitor.rcWork.left, MIN(x, monitor.rcWork.right - width));
        y = MAX(monitor.rcWork.top, MIN(y, monitor.rcWork.bottom - height));
    }
    SetWindowPos(hwnd, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(hwnd, NULL, FALSE);
}

static BOOL tip_callback_text(HWND hwnd, Tip *tip, TipTool *tool)
{
    TOOLINFOW info = tool->info;
    UINT_PTR serial = tool->serial;
    union {
        NMTTDISPINFOW w;
        NMTTDISPINFOA a;
    } notice = {0};
    BOOL wide = IsWindowUnicode(info.hwnd);
    if (wide) {
        notice.w.hdr = (NMHDR){ hwnd, info.uId, TTN_GETDISPINFOW };
        notice.w.uFlags = info.uFlags & TTF_IDISHWND;
        notice.w.lParam = info.lParam;
        notice.w.lpszText = notice.w.szText;
        SendMessageW(info.hwnd, WM_NOTIFY, info.uId, (LPARAM)&notice.w);
    } else {
        notice.a.hdr = (NMHDR){ hwnd, info.uId, TTN_GETDISPINFOA };
        notice.a.uFlags = info.uFlags & TTF_IDISHWND;
        notice.a.lParam = info.lParam;
        notice.a.lpszText = notice.a.szText;
        SendMessageA(info.hwnd, WM_NOTIFY, info.uId, (LPARAM)&notice.a);
    }
    /* A notification may destroy the tooltip, replace the tool or pop it. */
    if (ctl_get(hwnd) != tip || tip->visible != tool || tool->serial != serial) return FALSE;
    if (wide) notice.w.szText[ARRAYSIZE(notice.w.szText) - 1] = 0;
    else notice.a.szText[ARRAYSIZE(notice.a.szText) - 1] = 0;
    const void *value = wide ? (const void *)notice.w.lpszText : (const void *)notice.a.lpszText;
    HINSTANCE inst = wide ? notice.w.hinst : notice.a.hinst;
    UINT flags = wide ? notice.w.uFlags : notice.a.uFlags;
    WCHAR *text = NULL;
    if (!tip_copy_text(inst, value, wide, &text)) return FALSE;
    free(tool->text);
    tool->text = text;
    if (flags & TTF_DI_SETITEM) tool->info.lpszText = text;
    return TRUE;
}

static void tip_show_tool(HWND hwnd, Tip *tip, TipTool *tool)
{
    if (tip->visible == tool) return;
    tip->visible = tool;
    UINT_PTR serial = tool->serial;
    if (tool->info.lpszText == LPSTR_TEXTCALLBACKW && !tip_callback_text(hwnd, tip, tool)) {
        if (ctl_get(hwnd) == tip && tip->visible == tool && tool->serial == serial)
            tip_hide(hwnd, tip);
        return;
    }
    tip_place(hwnd, tip);
    if (ctl_get(hwnd) == tip && tip->visible == tool && !(tool->info.uFlags & TTF_TRACK))
        SetTimer(hwnd, TIP_POP_TIMER, MAX(1, tip->delays[TTDT_AUTOPOP]), NULL);
}

static void tip_set_delay(Tip *tip, UINT kind, LPARAM delay)
{
    UINT initial = delay < 0 ? GetDoubleClickTime() : LOWORD(delay);
    UINT values[] = { 0, initial / 5, initial * 10, initial };
    if (kind == TTDT_AUTOMATIC) memcpy(tip->delays, values, sizeof(values));
    else if (kind <= TTDT_INITIAL) tip->delays[kind] = delay < 0 ? values[kind] : initial;
}

static BOOL tip_hit(const TipTool *tool, HWND target, POINT screen)
{
    HWND source = tip_source(tool);
    if (!target || !source || (tool->info.uFlags & TTF_TRACK) ||
        (target != source && !IsChild(source, target)) || !IsWindowVisible(source))
        return FALSE;
    RECT bounds = tool->info.rect;
    if (tool->info.uFlags & TTF_IDISHWND) {
        if (!GetWindowRect(source, &bounds)) return FALSE;
    } else if (!ScreenToClient(source, &screen)) return FALSE;
    return PtInRect(&bounds, screen);
}

static BOOL tip_cursor_over(HWND hwnd, const TipTool *tool)
{
    if (!(GetWindowLongW(hwnd, GWL_STYLE) & TTS_ALWAYSTIP)) {
        DWORD app = 0, foreground_app = 0;
        GetWindowThreadProcessId(tool->info.hwnd, &app);
        GetWindowThreadProcessId(GetForegroundWindow(), &foreground_app);
        if (foreground_app && foreground_app != app) return FALSE;
    }
    POINT cursor;
    if (!GetCursorPos(&cursor)) return FALSE;
    HWND target = WindowFromPoint(cursor);
    return tip_hit(tool, target == hwnd ? tip_source(tool) : target, cursor);
}

static void tip_relay(HWND hwnd, Tip *tip, const MSG *mouse)
{
    if (!mouse || !tip->active || (tip->visible && (tip->visible->info.uFlags & TTF_TRACK))) return;
    switch (mouse->message) {
    case WM_MOUSELEAVE: case WM_NCMOUSELEAVE:
        if (tip->hover && tip_source(tip->hover) == mouse->hwnd) tip_stop_hover(hwnd, tip);
        return;
    case WM_LBUTTONDOWN: case WM_LBUTTONUP:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP:
        tip_stop_hover(hwnd, tip);
        return;
    case WM_MOUSEMOVE: case WM_NCMOUSEMOVE:
        break;
    default:
        return;
    }
    POINT screen = { (short)LOWORD(mouse->lParam), (short)HIWORD(mouse->lParam) };
    if (mouse->message == WM_MOUSEMOVE && !ClientToScreen(mouse->hwnd, &screen)) return;
    TipTool *tool = tip->tools;
    while (tool && !tip_hit(tool, mouse->hwnd, screen)) tool = tool->next;
    if (tool != tip->hover) {
        BOOL reshow = tip->visible != NULL;
        UINT_PTR serial = tool ? tool->serial : 0;
        tip_stop_hover(hwnd, tip);
        if (!tool || ctl_get(hwnd) != tip) return;
        TipTool *current = tip->tools;
        while (current && current->serial != serial) current = current->next;
        if (!current) return;
        tip->hover = current;
        tip->pending = TRUE;
        tip->hover_delay = tip->delays[reshow ? TTDT_RESHOW : TTDT_INITIAL];
        SetTimer(hwnd, TIP_WATCH_TIMER, 100, NULL);
    } else if (!tip->pending || (tip->position.x == screen.x && tip->position.y == screen.y)) return;
    tip->position = screen;
    SetTimer(hwnd, TIP_SHOW_TIMER, MAX(1, tip->hover_delay), NULL);
}

static void tip_delete_tool(HWND hwnd, Tip *tip, TipTool **link)
{
    TipTool *tool = *link;
    *link = tool->next;
    tip_unsubclass_unused(hwnd, tip, tool->subclassed);
    if (tip->hover == tool) tip_stop_hover(hwnd, tip);
    if (ctl_get(hwnd) == tip && tip->visible == tool) tip_hide(hwnd, tip);
    free(tool->text);
    free(tool);
}

static LRESULT CALLBACK tip_subclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    (void)data;
    LRESULT result = DefSubclassProc(hwnd, msg, wp, lp);
    HWND tooltip = (HWND)id;
    Tip *tip = ctl_get(tooltip);
    if (!tip) return result;
    if (msg == WM_NCDESTROY) {
        TipTool **link = &tip->tools;
        while (*link) {
            if ((*link)->subclassed == hwnd) {
                (*link)->subclassed = NULL; /* The subclass chain is being destroyed. */
                tip_delete_tool(tooltip, tip, link);
                if (ctl_get(tooltip) != tip) return result;
                link = &tip->tools;
            } else link = &(*link)->next;
        }
    } else {
        MSG mouse = { .hwnd = hwnd, .message = msg, .wParam = wp, .lParam = lp };
        tip_relay(tooltip, tip, &mouse);
    }
    return result;
}

static void tip_paint(HWND hwnd, const Tip *tip, HDC dc)
{
    RECT bounds;
    GetClientRect(hwnd, &bounds);
    cc_fill(dc, &bounds, GetSysColor(COLOR_INFOBK));
    int part = GetWindowLongW(hwnd, GWL_STYLE) & TTS_BALLOON ? TTP_BALLOON : TTP_STANDARD;
    HANDLE theme = control_theme_open(hwnd, L"TOOLTIP");
    BOOL themed = control_theme_background(theme, dc, part, 1, &bounds);
    if (!themed) cc_frame(dc, &bounds, GetSysColor(COLOR_INFOTEXT));
    if (tip->visible && tip->visible->text) {
        int k = cc_k(hwnd);
        InflateRect(&bounds, -6 * k, -4 * k);
        HGDIOBJ old = SelectObject(dc, tip->font ? tip->font : cc_font_for(hwnd));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, control_theme_color(theme, part, 1, TMT_TEXTCOLOR, GetSysColor(COLOR_INFOTEXT)));
        DrawTextW(dc, tip->visible->text, -1, &bounds, tip_text_flags(hwnd, tip));
        SelectObject(dc, old);
    }
    control_theme_close(theme);
}

LRESULT CALLBACK TooltipProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    Tip *tip = ctl_get(hwnd);
    if (!tip && msg != WM_NCCREATE) return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
    case WM_NCCREATE:
        tip = calloc(1, sizeof(*tip));
        if (!tip) return FALSE;
        tip->active = TRUE;
        tip->max_width = -1;
        tip_set_delay(tip, TTDT_AUTOMATIC, -1);
        ctl_set(hwnd, tip);
        return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_NCDESTROY:
        ctl_set(hwnd, NULL);
        while (tip->tools) {
            TipTool *tool = tip->tools;
            tip->tools = tool->next;
            tip_unsubclass_unused(hwnd, tip, tool->subclassed);
            free(tool->text);
            free(tool);
        }
        free(tip);
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        if (dc) tip_paint(hwnd, tip, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_PRINTCLIENT: tip_paint(hwnd, tip, (HDC)wp); return 0;
    case WM_SETFONT: tip->font = (HFONT)wp; if (lp) tip_place(hwnd, tip); return 0;
    case WM_GETFONT: return (LRESULT)tip->font;
    case WM_THEMECHANGED: tip_place(hwnd, tip); return 0;
    case WM_TIMER:
        if (wp == TIP_WATCH_TIMER) {
            if (!tip->hover || !tip_cursor_over(hwnd, tip->hover)) tip_stop_hover(hwnd, tip);
        } else if (wp == TIP_SHOW_TIMER) {
            KillTimer(hwnd, TIP_SHOW_TIMER);
            if (!tip->pending) return 0;
            tip->pending = FALSE;
            if (tip->hover && tip_cursor_over(hwnd, tip->hover))
                tip_show_tool(hwnd, tip, tip->hover);
            else tip_stop_hover(hwnd, tip);
        } else if (wp == TIP_POP_TIMER && tip->visible && !(tip->visible->info.uFlags & TTF_TRACK))
            tip_hide(hwnd, tip);
        return 0;
    case TTM_ADDTOOLW: case WM_USER + 4 /* TTM_ADDTOOLA */: {
        const TOOLINFOW *info = (const TOOLINFOW *)lp;
        TipTool **link = tip_find(tip, info);
        if (!link || *link) return FALSE;
        TipTool *tool = calloc(1, sizeof(*tool));
        if (!tool) return FALSE;
        if (!tip_set_tool(hwnd, tip, tool, info, msg == TTM_ADDTOOLW)) { free(tool); return FALSE; }
        *link = tool;
        return TRUE;
    }
    case TTM_DELTOOLW: {
        TipTool **link = tip_find(tip, (const TOOLINFOW *)lp);
        if (!link || !*link) return 0;
        tip_delete_tool(hwnd, tip, link);
        return 0;
    }
    case TTM_NEWTOOLRECTW: case TTM_SETTOOLINFOW: case TTM_UPDATETIPTEXTW: case TTM_GETTOOLINFOW: {
        TOOLINFOW *info = (TOOLINFOW *)lp;
        TipTool **link = tip_find(tip, info);
        if (!link || !*link) return FALSE;
        TipTool *tool = *link;
        if (msg == TTM_GETTOOLINFOW) {
            UINT cb = info->cbSize;
            LPWSTR output = info->lpszText;
            memcpy(info, &tool->info, MIN((size_t)cb, sizeof(*info)));
            info->cbSize = cb;
            if ((ULONG_PTR)output > 0xffff && output != LPSTR_TEXTCALLBACKW && tool->text &&
                (ULONG_PTR)tool->info.lpszText > 0xffff && tool->info.lpszText != LPSTR_TEXTCALLBACKW) {
                info->lpszText = output;
                lstrcpynW(output, tool->text, 80);
            }
            return TRUE;
        }
        if (msg == TTM_NEWTOOLRECTW) tool->info.rect = info->rect;
        else if (msg == TTM_SETTOOLINFOW) tip_set_tool(hwnd, tip, tool, info, TRUE);
        else {
            TOOLINFOW updated = tool->info;
            updated.cbSize = sizeof(updated);
            updated.lpszText = info->lpszText;
            updated.hinst = info->hinst;
            tip_set_tool(hwnd, tip, tool, &updated, TRUE);
        }
        if (tip->visible == tool) {
            if (tool->info.lpszText == LPSTR_TEXTCALLBACKW && msg != TTM_NEWTOOLRECTW) {
                tip->visible = NULL;
                tip_show_tool(hwnd, tip, tool);
            } else tip_place(hwnd, tip);
        }
        return 0;
    }
    case TTM_ACTIVATE:
        tip->active = wp != 0;
        if (!tip->active) {
            tip_stop_hover(hwnd, tip);
            if (ctl_get(hwnd) == tip && tip->visible) tip_hide(hwnd, tip);
        }
        return 0;
    case TTM_TRACKPOSITION:
        tip->tracking_position = (POINT){ (short)LOWORD(lp), (short)HIWORD(lp) };
        if (tip->visible && (tip->visible->info.uFlags & TTF_TRACK)) {
            tip->position = tip->tracking_position;
            tip_place(hwnd, tip);
        }
        return 0;
    case TTM_TRACKACTIVATE: {
        TipTool **link = tip_find(tip, (const TOOLINFOW *)lp);
        if (!link || !*link) return 0;
        if (!wp) {
            if (tip->visible == *link) tip_hide(hwnd, tip);
        } else if (tip->active && ((*link)->info.uFlags & TTF_TRACK)) {
            /* A tracking tooltip supersedes pending hover work. */
            tip_cancel_hover(hwnd, tip);
            KillTimer(hwnd, TIP_POP_TIMER);
            tip->position = tip->tracking_position;
            tip_show_tool(hwnd, tip, *link);
        }
        return 0;
    }
    case TTM_POP:
        tip->pending = FALSE;
        KillTimer(hwnd, TIP_SHOW_TIMER);
        tip_hide(hwnd, tip);
        return 0;
    case TTM_SETMAXTIPWIDTH: {
        int old = tip->max_width;
        tip->max_width = (int)lp;
        tip_place(hwnd, tip);
        return old;
    }
    case TTM_RELAYEVENT: tip_relay(hwnd, tip, (const MSG *)lp); return 0;
    case TTM_SETDELAYTIME: tip_set_delay(tip, (UINT)wp, lp); return 0;
    case TTM_GETDELAYTIME: return wp > TTDT_AUTOMATIC && wp <= TTDT_INITIAL ? tip->delays[wp] : 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
