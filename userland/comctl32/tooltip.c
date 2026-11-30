/*
 * Tracking tooltips keep the caller's tool registrations and use the same
 * background and text properties as the other common controls.
 */
#include "cc.h"

typedef struct TipTool {
    struct TipTool *next;
    TOOLINFOW info;
    WCHAR *text;
} TipTool;

typedef struct {
    TipTool *tools, *visible;
    POINT position;
    HFONT font;
    int max_width;
    BOOL active;
} Tip;

#define TIP_TEXT_OFFSET (offsetof(TOOLINFOW, lpszText) + sizeof(LPWSTR))

static TipTool **tip_find(Tip *tip, const TOOLINFOW *info)
{
    if (!info || info->cbSize < TIP_TEXT_OFFSET) return NULL;
    TipTool **link = &tip->tools;
    while (*link && ((*link)->info.hwnd != info->hwnd || (*link)->info.uId != info->uId))
        link = &(*link)->next;
    return link;
}

static BOOL tip_set_tool(TipTool *tool, const TOOLINFOW *info, BOOL wide)
{
    WCHAR *text = NULL;
    ULONG_PTR value = (ULONG_PTR)info->lpszText;
    if (value && value != ~(ULONG_PTR)0) {
        if (value <= 0xffff) {
            WCHAR resource[512];
            if (LoadStringW(info->hinst, (UINT)value, resource, ARRAYSIZE(resource)))
                text = wdup(resource);
        } else if (wide) {
            text = wdup(info->lpszText);
            if (!text) return FALSE;
        } else {
            const char *ansi = (const char *)info->lpszText;
            int n = MultiByteToWideChar(CP_ACP, 0, ansi, -1, NULL, 0);
            if (n <= 0) return FALSE;
            text = malloc((size_t)n * sizeof(WCHAR));
            if (!text) return FALSE;
            if (!MultiByteToWideChar(CP_ACP, 0, ansi, -1, text, n)) { free(text); return FALSE; }
        }
    }
    TOOLINFOW copy = {0};
    memcpy(&copy, info, MIN((size_t)info->cbSize, sizeof(copy)));
    free(tool->text);
    tool->info = copy;
    tool->text = text;
    if (value > 0xffff && value != ~(ULONG_PTR)0) tool->info.lpszText = text;
    return TRUE;
}

static void tip_hide(HWND hwnd, Tip *tip)
{
    tip->visible = NULL;
    ShowWindow(hwnd, SW_HIDE);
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
    MONITORINFO monitor = { .cbSize = sizeof(monitor) };
    if (GetMonitorInfoW(MonitorFromPoint(tip->position, MONITOR_DEFAULTTONEAREST), &monitor)) {
        x = MAX(monitor.rcWork.left, MIN(x, monitor.rcWork.right - width));
        y = MAX(monitor.rcWork.top, MIN(y, monitor.rcWork.bottom - height));
    }
    SetWindowPos(hwnd, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(hwnd, NULL, FALSE);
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
        ctl_set(hwnd, tip);
        return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_NCDESTROY:
        while (tip->tools) {
            TipTool *tool = tip->tools;
            tip->tools = tool->next;
            free(tool->text);
            free(tool);
        }
        free(tip);
        ctl_set(hwnd, NULL);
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
    case TTM_ADDTOOLW: case WM_USER + 4 /* TTM_ADDTOOLA */: {
        const TOOLINFOW *info = (const TOOLINFOW *)lp;
        TipTool **link = tip_find(tip, info);
        if (!link || *link) return FALSE;
        TipTool *tool = calloc(1, sizeof(*tool));
        if (!tool) return FALSE;
        if (!tip_set_tool(tool, info, msg == TTM_ADDTOOLW)) { free(tool); return FALSE; }
        *link = tool;
        return TRUE;
    }
    case TTM_DELTOOLW: {
        TipTool **link = tip_find(tip, (const TOOLINFOW *)lp);
        if (!link || !*link) return 0;
        TipTool *tool = *link;
        if (tip->visible == tool) tip_hide(hwnd, tip);
        *link = tool->next;
        free(tool->text);
        free(tool);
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
        else if (msg == TTM_SETTOOLINFOW) tip_set_tool(tool, info, TRUE);
        else {
            TOOLINFOW updated = tool->info;
            updated.cbSize = sizeof(updated);
            updated.lpszText = info->lpszText;
            updated.hinst = info->hinst;
            tip_set_tool(tool, &updated, TRUE);
        }
        if (tip->visible == tool) tip_place(hwnd, tip);
        return 0;
    }
    case TTM_ACTIVATE:
        tip->active = wp != 0;
        if (!tip->active) tip_hide(hwnd, tip);
        return 0;
    case TTM_TRACKPOSITION:
        tip->position = (POINT){ (short)LOWORD(lp), (short)HIWORD(lp) };
        tip_place(hwnd, tip);
        return 0;
    case TTM_TRACKACTIVATE: {
        TipTool **link = tip_find(tip, (const TOOLINFOW *)lp);
        if (!link || !*link) return 0;
        if (!wp && tip->visible == *link) tip_hide(hwnd, tip);
        if (wp && tip->active && ((*link)->info.uFlags & TTF_TRACK)) {
            tip->visible = *link;
            tip_place(hwnd, tip);
        }
        return 0;
    }
    case TTM_POP: tip_hide(hwnd, tip); return 0;
    case TTM_SETMAXTIPWIDTH: {
        int old = tip->max_width;
        tip->max_width = (int)lp;
        tip_place(hwnd, tip);
        return old;
    }
    case TTM_RELAYEVENT: case TTM_SETDELAYTIME: return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
