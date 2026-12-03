/* Win32 visual-style control gallery and a DIB probe of the public UXTheme API. */
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <nova_uxtheme.h>
#include <stdio.h>
#include <wchar.h>

#define StringCchPrintfA(buffer, count, ...) snprintf(buffer, count, __VA_ARGS__)
#define StringCchPrintfW(buffer, count, ...) swprintf(buffer, count, __VA_ARGS__)

enum {
    ID_OPEN_THEME = 100, ID_BROWSE_THEME, ID_TOOLTIP = 102,
    ID_EXIT, ID_EXAMPLE, ID_SCROLL, ID_TRACK,
    WM_APP_VERIFY_THEME = WM_APP + 1,
    DIB_WIDTH = 112, DIB_HEIGHT = 28, TMT_TEXTCOLOR_ID = 3803,
    TMT_IMAGECOUNT_ID = 2401
};

typedef HTHEME (WINAPI *OpenThemeDataForDpiFn)(HWND, LPCWSTR, UINT);

static OpenThemeDataForDpiFn open_theme_data_for_dpi;
static HWND theme_path_edit, status, tip, track;
static TOOLINFOW tip_tool;
static unsigned theme_changes;
static BOOL show_tip = TRUE;

static void log_message(const char *text)
{
    OutputDebugStringA(text);
}

static DWORD verify_part(HWND window, HDC dc, DWORD *pixels, LPCWSTR class_name,
                         const char *label, int part, int state, UINT dpi)
{
    char message[240];
    RECT rect = {0, 0, DIB_WIDTH, DIB_HEIGHT};
    const DWORD marker = 0xffc7ad93;
    for (unsigned i = 0; i < DIB_WIDTH * DIB_HEIGHT; ++i) pixels[i] = marker;

    HRESULT draw = E_HANDLE, color_result = E_HANDLE, size_result = E_HANDLE,
            int_result = E_HANDLE, origin_result = E_HANDLE;
    COLORREF color = 0;
    SIZE size = {0};
    int image_count = 0;
    PROPERTYORIGIN origin = PO_NOTFOUND;
    BOOL defined = FALSE;
    HTHEME theme = dpi && open_theme_data_for_dpi
                  ? open_theme_data_for_dpi(window, class_name, dpi)
                  : OpenThemeData(window, class_name);
    if (theme) {
        defined = IsThemePartDefined(theme, part, 0);
        color_result = GetThemeColor(theme, part, state, TMT_TEXTCOLOR_ID, &color);
        int_result = GetThemeInt(theme, part, state, TMT_IMAGECOUNT_ID, &image_count);
        origin_result = GetThemePropertyOrigin(theme, part, state, TMT_TEXTCOLOR_ID, &origin);
        size_result = GetThemePartSize(theme, dc, part, state, &rect, TS_TRUE, &size);
        draw = DrawThemeBackground(theme, dc, part, state, &rect, NULL);
        CloseThemeData(theme);
    }
    GdiFlush();

    DWORD changed = 0, hash = 2166136261u;
    for (unsigned i = 0; i < DIB_WIDTH * DIB_HEIGHT; ++i) {
        DWORD pixel = pixels[i] & 0x00ffffff;
        if (pixel != (marker & 0x00ffffff)) ++changed;
        hash = (hash ^ pixel) * 16777619u;
    }

    StringCchPrintfA(message, ARRAYSIZE(message),
             "themetest %s part=%d state=%d defined=%d draw=%08lx pixels=%lu hash=%08lx "
             "size=%08lx %ldx%ld color=%08lx/%06lx origin=%08lx/%d images=%08lx/%d\n",
             label, part, state, defined, (unsigned long)draw, (unsigned long)changed,
             (unsigned long)hash, (unsigned long)size_result, (long)size.cx, (long)size.cy,
             (unsigned long)color_result, (unsigned long)color,
             (unsigned long)origin_result, origin, (unsigned long)int_result, image_count);
    log_message(message);
    return SUCCEEDED(draw) ? changed : 0;
}

static void verify_theme_icon(HWND window, HDC dc, DWORD *pixels)
{
    char message[128];
    DWORD source_pixels[16 * 16];
    for (unsigned i = 0; i < ARRAYSIZE(source_pixels); ++i) source_pixels[i] = 0xff28a0e8;
    BITMAPINFO info = {0};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = 16;
    info.bmiHeader.biHeight = -16;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP image = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, NULL, 0);
    HIMAGELIST list = ImageList_Create(16, 16, ILC_COLOR32, 1, 1);
    int index = -1;
    if (image && bits && list) {
        DWORD *dib_pixels = (DWORD *)bits;
        for (unsigned i = 0; i < ARRAYSIZE(source_pixels); ++i)
            dib_pixels[i] = source_pixels[i];
        index = ImageList_Add(list, image, NULL);
    }
    for (unsigned i = 0; i < DIB_WIDTH * DIB_HEIGHT; ++i) pixels[i] = 0xffc7ad93;
    RECT rect = {30, 6, 82, 22};
    HTHEME theme = OpenThemeData(window, L"BUTTON");
    HRESULT draw = theme && index >= 0
                 ? DrawThemeIcon(theme, dc, 1, 1, &rect, list, index) : E_HANDLE;
    GdiFlush();
    unsigned inside = 0, outside = 0;
    for (int y = 0; y < DIB_HEIGHT; ++y) for (int x = 0; x < DIB_WIDTH; ++x) {
        DWORD pixel = pixels[y * DIB_WIDTH + x] & 0x00ffffff;
        if (x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom) {
            if (pixel != 0x00c7ad93) ++inside;
        } else if (pixel != 0x00c7ad93) ++outside;
    }
    StringCchPrintfA(message, ARRAYSIZE(message), "themetest DrawThemeIcon hr=%08lx inside=%u outside=%u\n",
             (unsigned long)draw, inside, outside);
    log_message(message);
    if (theme) CloseThemeData(theme);
    if (list) ImageList_Destroy(list);
    if (image) DeleteObject(image);
}

static void verify_theme(HWND window)
{
    static const struct {
        LPCWSTR class_name;
        const char *label;
        int part, state;
    } samples[] = {
        {L"BUTTON", "BUTTON push", 1, 1},
        {L"BUTTON", "BUTTON hot", 1, 2},
        {L"BUTTON", "BUTTON pressed", 1, 3},
        {L"BUTTON", "BUTTON disabled", 1, 4},
        {L"BUTTON", "BUTTON checked", 3, 5},
        {L"BUTTON", "BUTTON radio", 2, 5},
        {L"EDIT", "EDIT", 1, 1},
        {L"COMBOBOX", "COMBOBOX", 1, 1},
        {L"SCROLLBAR", "SCROLLBAR", 1, 1},
        {L"MENU", "MENU", 14, 2},
        {L"LISTVIEW", "LISTVIEW", 1, 3},
        {L"TREEVIEW", "TREEVIEW", 2, 1},
        {L"TAB", "TAB", 1, 3},
        {L"PROGRESS", "PROGRESS", 5, 1},
        {L"TRACKBAR", "TRACKBAR", 3, 1},
        {L"TOOLBAR", "TOOLBAR", 1, 2},
        {L"HEADER", "HEADER", 1, 1},
        {L"STATUS", "STATUS", 1, 1},
        {L"TOOLTIP", "TOOLTIP", 1, 1},
        {L"WINDOW", "WINDOW active caption", 1, 1},
        {L"WINDOW", "WINDOW inactive caption", 1, 2},
        {L"WINDOW", "WINDOW close", 18, 1},
    };

    SetLastError(0);
    WCHAR theme_path[MAX_PATH] = {0};
    HRESULT name = GetCurrentThemeName(theme_path, MAX_PATH, NULL, 0, NULL, 0);
    char path_utf8[MAX_PATH * 4] = {0};
    WideCharToMultiByte(CP_UTF8, 0, theme_path, -1, path_utf8, sizeof(path_utf8), NULL, NULL);
    char message[sizeof(path_utf8) + 128];
    BOOL active = IsThemeActive();
    StringCchPrintfA(message, ARRAYSIZE(message),
             "themetest x%u active=%d app=%d WM_THEMECHANGED=%u current=%08lx path=%s\n",
             (unsigned)(sizeof(void *) * 8), active, IsAppThemed(), theme_changes,
             (unsigned long)name, path_utf8);
    log_message(message);

    HDC dc = CreateCompatibleDC(NULL);
    BITMAPINFO info = {0};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = DIB_WIDTH;
    info.bmiHeader.biHeight = -DIB_HEIGHT;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    DWORD *pixels = NULL;
    HBITMAP bitmap = dc ? CreateDIBSection(dc, &info, DIB_RGB_COLORS, (void **)&pixels, NULL, 0) : NULL;
    unsigned rasterized = 0;
    if (bitmap && pixels) {
        HGDIOBJ old = SelectObject(dc, bitmap);
        if (old && old != (HGDIOBJ)(INT_PTR)-1) {
            if (IsThemeActive()) verify_theme_icon(window, dc, pixels);
            for (unsigned i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i) {
                if (verify_part(window, dc, pixels, samples[i].class_name, samples[i].label,
                                samples[i].part, samples[i].state, 0)) ++rasterized;
            }
            static const UINT dpis[] = {96, 120, 144, 192};
            unsigned dpi_rasterized = 0;
            for (unsigned i = 0; i < sizeof(dpis) / sizeof(dpis[0]); ++i) {
                char label[48];
                StringCchPrintfA(label, ARRAYSIZE(label), "BUTTON dpi=%u", dpis[i]);
                if (verify_part(window, dc, pixels, L"BUTTON", label, 1, 1, dpis[i]))
                    ++dpi_rasterized;
                StringCchPrintfA(label, ARRAYSIZE(label), "WINDOW caption dpi=%u", dpis[i]);
                if (verify_part(window, dc, pixels, L"WINDOW", label, 1, 1, dpis[i]))
                    ++dpi_rasterized;
                StringCchPrintfA(label, ARRAYSIZE(label), "WINDOW close dpi=%u", dpis[i]);
                if (verify_part(window, dc, pixels, L"WINDOW", label, 18, 1, dpis[i]))
                    ++dpi_rasterized;
            }
            SelectObject(dc, old);
            StringCchPrintfA(message, ARRAYSIZE(message), "themetest DPI x%u  |  samples painted %u/%u\n",
                     (unsigned)(sizeof(void *) * 8), dpi_rasterized,
                     (unsigned)(3 * sizeof(dpis) / sizeof(dpis[0])));
            log_message(message);
        }
    }
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);

    StringCchPrintfA(message, ARRAYSIZE(message), "x%u  |  %s  |  DIB parts painted %u/%u  |  WM_THEMECHANGED %u",
             (unsigned)(sizeof(void *) * 8), active ? "Visual styles active" : "Classic rendering",
             rasterized, (unsigned)(sizeof(samples) / sizeof(samples[0])), theme_changes);
    WCHAR wide[220];
    if (MultiByteToWideChar(CP_ACP, 0, message, -1, wide, sizeof(wide) / sizeof(wide[0])))
        SendMessageW(status, SB_SETTEXTW, 0, (LPARAM)wide);
}

static HWND child(HWND parent, LPCWSTR cls, LPCWSTR title, DWORD style, DWORD exstyle,
                  int x, int y, int w, int h, int id)
{
    HWND window = CreateWindowExW(exstyle, cls, title, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                                  parent, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    if (window) {
        SendMessageW(window, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), 0);
    } else {
        DWORD error = GetLastError();
        char label[80] = {0}, message[140];
        WideCharToMultiByte(CP_ACP, 0, cls, -1, label, sizeof(label), NULL, NULL);
        StringCchPrintfA(message, ARRAYSIZE(message), "themetest: cannot create %s (error %lu)\n", label,
                 (unsigned long)error);
        log_message(message);
    }
    return window;
}

static void add_menu(HWND window)
{
    HMENU bar = CreateMenu();
    HMENU menu = CreatePopupMenu();
    if (!bar || !menu) {
        if (bar) DestroyMenu(bar);
        if (menu) DestroyMenu(menu);
        return;
    }
    AppendMenuW(menu, MF_STRING, ID_OPEN_THEME, L"Open .theme file...");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, ID_EXIT, L"E&xit");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING | MF_CHECKED, ID_TOOLTIP, L"Show &tooltip");
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Disabled menu item");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)menu, L"&Theme");
    SetMenu(window, bar);
}

static void toolbar(HWND parent)
{
    HWND bar = child(parent, TOOLBARCLASSNAMEW, NULL,
                     TBSTYLE_FLAT | TBSTYLE_LIST | CCS_NORESIZE | CCS_NOPARENTALIGN,
                     0, 16, 44, 684, 31, 0);
    SendMessageW(bar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    static const WCHAR labels[] = L"Tooltip\0Disabled\0";
    LRESULT strings = SendMessageW(bar, TB_ADDSTRINGW, 0, (LPARAM)labels);
    if (strings < 0) return;
    TBBUTTON buttons[] = {
        {.iBitmap = 10, .fsStyle = BTNS_SEP},
        {.iBitmap = I_IMAGENONE, .idCommand = ID_TOOLTIP, .fsState = TBSTATE_ENABLED | TBSTATE_CHECKED,
         .fsStyle = BTNS_CHECK | BTNS_AUTOSIZE | BTNS_SHOWTEXT, .iString = strings},
        {.iBitmap = I_IMAGENONE, .idCommand = ID_EXAMPLE,
         .fsStyle = BTNS_AUTOSIZE | BTNS_SHOWTEXT, .iString = strings + 1}
    };
    SendMessageW(bar, TB_ADDBUTTONSW, sizeof(buttons) / sizeof(buttons[0]), (LPARAM)buttons);
}

static void listview(HWND parent)
{
    HWND list = child(parent, WC_LISTVIEWW, NULL,
                      LVS_REPORT | LVS_SHOWSELALWAYS | WS_TABSTOP | WS_BORDER,
                      0, 365, 85, 335, 130, 0);
    LVCOLUMNW col = {.mask = LVCF_TEXT | LVCF_WIDTH, .cx = 156, .pszText = L"ListView"};
    SendMessageW(list, LVM_INSERTCOLUMNW, 0, (LPARAM)&col);
    col.pszText = L"Value";
    SendMessageW(list, LVM_INSERTCOLUMNW, 1, (LPARAM)&col);
    LPCWSTR captions[] = {L"Normal row", L"Selected row", L"Another row"};
    for (int i = 0; i < 3; ++i) {
        LVITEMW item = {.mask = LVIF_TEXT | LVIF_STATE, .iItem = i,
                        .state = i == 1 ? LVIS_SELECTED : 0, .stateMask = LVIS_SELECTED,
                        .pszText = (LPWSTR)captions[i]};
        SendMessageW(list, LVM_INSERTITEMW, 0, (LPARAM)&item);
        item.iSubItem = 1;
        item.pszText = i == 1 ? L"Selected" : L"Ready";
        SendMessageW(list, LVM_SETITEMTEXTW, i, (LPARAM)&item);
    }
}

static void treeview(HWND parent)
{
    HWND tree = child(parent, WC_TREEVIEWW, NULL, WS_BORDER | WS_TABSTOP | TVS_HASLINES |
                      TVS_LINESATROOT | TVS_HASBUTTONS | TVS_SHOWSELALWAYS, 0, 365, 227, 335, 130, 0);
    TVINSERTSTRUCTW item = {.hParent = TVI_ROOT, .hInsertAfter = TVI_LAST,
                            .item = {.mask = TVIF_TEXT, .pszText = L"TreeView"}};
    HTREEITEM root = (HTREEITEM)SendMessageW(tree, TVM_INSERTITEMW, 0, (LPARAM)&item);
    item.hParent = root;
    item.item.pszText = L"Selected branch";
    HTREEITEM selected = (HTREEITEM)SendMessageW(tree, TVM_INSERTITEMW, 0, (LPARAM)&item);
    item.item.pszText = L"Another branch";
    SendMessageW(tree, TVM_INSERTITEMW, 0, (LPARAM)&item);
    item.hParent = selected;
    item.item.pszText = L"Nested item";
    SendMessageW(tree, TVM_INSERTITEMW, 0, (LPARAM)&item);
    SendMessageW(tree, TVM_EXPAND, TVE_EXPAND, (LPARAM)root);
    SendMessageW(tree, TVM_SELECTITEM, TVGN_CARET, (LPARAM)selected);
}

static void update_tip(HWND owner, BOOL visible)
{
    if (!tip) return;
    RECT rect;
    if (!GetWindowRect(track, &rect)) return;
    SendMessageW(tip, TTM_TRACKPOSITION, 0, MAKELPARAM(rect.left + 115, rect.bottom - 3));
    SendMessageW(tip, TTM_TRACKACTIVATE, show_tip && visible, (LPARAM)&tip_tool);
    HMENU menu = GetSubMenu(GetMenu(owner), 0);
    if (menu) CheckMenuItem(menu, ID_TOOLTIP, MF_BYCOMMAND | (show_tip ? MF_CHECKED : MF_UNCHECKED));
}

static HWND make_gallery(HWND window)
{
    add_menu(window);
    WCHAR current_path[MAX_PATH] = {0};
    GetCurrentThemeName(current_path, MAX_PATH, NULL, 0, NULL, 0);
    child(window, L"STATIC", L"Windows .theme file:", SS_LEFT, 0, 16, 16, 140, 20, 0);
    theme_path_edit = child(window, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL,
                            WS_EX_CLIENTEDGE, 158, 13, 410, 24, 0);
    child(window, L"BUTTON", L"Browse...", WS_TABSTOP | BS_PUSHBUTTON, 0,
          576, 11, 64, 28, ID_BROWSE_THEME);
    child(window, L"BUTTON", L"Open", WS_TABSTOP | BS_DEFPUSHBUTTON, 0,
          648, 11, 52, 28, ID_OPEN_THEME);
    if (current_path[0]) {
        /* Show the active style path in the gallery's debug log, not as an
           applyable file: Windows opens .theme files, not standalone .msstyles. */
        char active_path[MAX_PATH * 4] = {0};
        WideCharToMultiByte(CP_UTF8, 0, current_path, -1, active_path,
                            sizeof(active_path), NULL, NULL);
        OutputDebugStringA("themetest active visual style: ");
        OutputDebugStringA(active_path);
        OutputDebugStringA("\n");
    }
    toolbar(window);

    child(window, L"BUTTON", L"Push button", WS_TABSTOP | BS_PUSHBUTTON, 0, 16, 86, 101, 28, ID_EXAMPLE);
    HWND pressed = child(window, L"BUTTON", L"Pressed", WS_TABSTOP | BS_PUSHBUTTON, 0, 127, 86, 95, 28, ID_EXAMPLE);
    SendMessageW(pressed, BM_SETSTATE, TRUE, 0);
    child(window, L"BUTTON", L"Disabled", WS_DISABLED | BS_PUSHBUTTON, 0, 232, 86, 101, 28, 0);

    HWND checked = child(window, L"BUTTON", L"Checked", WS_TABSTOP | BS_AUTOCHECKBOX, 0, 16, 125, 88, 23, 0);
    SendMessageW(checked, BM_SETCHECK, BST_CHECKED, 0);
    child(window, L"BUTTON", L"Unchecked", WS_TABSTOP | BS_AUTOCHECKBOX, 0, 121, 125, 100, 23, 0);
    HWND mixed = child(window, L"BUTTON", L"Mixed", WS_TABSTOP | BS_AUTO3STATE, 0, 233, 125, 100, 23, 0);
    SendMessageW(mixed, BM_SETCHECK, BST_INDETERMINATE, 0);

    HWND radio = child(window, L"BUTTON", L"Radio selected", WS_GROUP | WS_TABSTOP | BS_AUTORADIOBUTTON,
                       0, 16, 153, 111, 23, 0);
    SendMessageW(radio, BM_SETCHECK, BST_CHECKED, 0);
    child(window, L"BUTTON", L"Unselected", BS_AUTORADIOBUTTON, 0, 133, 153, 100, 23, 0);
    child(window, L"BUTTON", L"Disabled", WS_DISABLED | BS_AUTORADIOBUTTON, 0, 233, 153, 100, 23, 0);

    HWND focus = child(window, L"EDIT", L"Editable text", WS_TABSTOP | WS_GROUP | ES_AUTOHSCROLL,
                       WS_EX_CLIENTEDGE, 16, 185, 173, 25, 0);
    child(window, L"EDIT", L"Read-only text", ES_READONLY | ES_AUTOHSCROLL,
          WS_EX_CLIENTEDGE, 198, 185, 135, 25, 0);
    HWND combo = child(window, L"COMBOBOX", NULL, WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                       0, 16, 224, 317, 127, 0);
    SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"Combo box");
    SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"Alternate selection");
    SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"Third option");
    SendMessageW(combo, CB_SETCURSEL, 0, 0);

    HWND scroll = child(window, L"SCROLLBAR", NULL, WS_TABSTOP | SBS_HORZ, 0, 16, 266, 317, 19, ID_SCROLL);
    SCROLLINFO scroll_info = {.cbSize = sizeof(scroll_info), .fMask = SIF_RANGE | SIF_PAGE | SIF_POS,
                              .nMin = 0, .nMax = 100, .nPage = 10, .nPos = 35};
    SetScrollInfo(scroll, SB_CTL, &scroll_info, TRUE);

    HWND tabs = child(window, WC_TABCONTROLW, NULL, WS_TABSTOP, 0, 16, 302, 317, 108, 0);
    LPCWSTR tab_titles[] = {L"First tab", L"Selected tab", L"Third tab"};
    for (int i = 0; i < 3; ++i) {
        TCITEMW item = {.mask = TCIF_TEXT, .pszText = (LPWSTR)tab_titles[i]};
        SendMessageW(tabs, TCM_INSERTITEMW, i, (LPARAM)&item);
    }
    SendMessageW(tabs, TCM_SETCURSEL, 1, 0);
    HWND progress = child(window, PROGRESS_CLASSW, NULL, PBS_SMOOTH, 0, 16, 435, 317, 25, 0);
    SendMessageW(progress, PBM_SETPOS, 62, 0);

    listview(window);
    treeview(window);
    HWND header = child(window, WC_HEADERW, NULL, HDS_BUTTONS, 0, 365, 374, 335, 25, 0);
    HDITEMW heading = {.mask = HDI_WIDTH | HDI_TEXT | HDI_FORMAT, .cxy = 172,
                       .pszText = L"Header", .fmt = HDF_STRING | HDF_LEFT | HDF_SORTUP};
    SendMessageW(header, HDM_INSERTITEMW, 0, (LPARAM)&heading);
    heading.pszText = L"Second column";
    heading.fmt = HDF_STRING | HDF_LEFT;
    SendMessageW(header, HDM_INSERTITEMW, 1, (LPARAM)&heading);

    track = child(window, TRACKBAR_CLASSW, NULL, WS_TABSTOP | TBS_AUTOTICKS, 0, 365, 428, 335, 38, ID_TRACK);
    SendMessageW(track, TBM_SETTICFREQ, 10, 0);
    SendMessageW(track, TBM_SETPOS, TRUE, 42);
    tip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, TOOLTIPS_CLASSW, NULL,
                          WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0,
                          window, NULL, GetModuleHandleW(NULL), NULL);
    tip_tool = (TOOLINFOW){.cbSize = sizeof(tip_tool), .hwnd = window,
                         .uFlags = TTF_TRACK | TTF_ABSOLUTE, .uId = ID_TRACK,
                         .lpszText = L"Tracking tooltip"};
    if (tip) SendMessageW(tip, TTM_ADDTOOLW, 0, (LPARAM)&tip_tool);
    status = child(window, STATUSCLASSNAMEW, NULL, SBARS_SIZEGRIP, 0, 0, 0, 0, 0, 0);
    SendMessageW(status, WM_SIZE, 0, 0);
    return focus;
}

static void log_bounds(HWND window)
{
    RECT frame = {0};
    GetWindowRect(window, &frame);
    char message[200];
    StringCchPrintfA(message, ARRAYSIZE(message), "themetest bounds=%ld,%ld,%ld,%ld\n",
             (long)frame.left, (long)frame.top, (long)frame.right, (long)frame.bottom);
    log_message(message);
}

static void browse_theme_file(HWND owner)
{
    WCHAR path[MAX_PATH] = {0};
    OPENFILENAMEW dialog = {0};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"Windows theme files (*.theme)\0*.theme\0All files (*.*)\0*.*\0\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = ARRAYSIZE(path);
    dialog.lpstrTitle = L"Select a Windows theme file";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&dialog)) SetWindowTextW(theme_path_edit, path);
}

static void open_theme_file(HWND owner)
{
    WCHAR path[MAX_PATH] = {0};
    if (!GetWindowTextW(theme_path_edit, path, ARRAYSIZE(path))) {
        MessageBoxW(owner, L"Select a .theme file first.", L"ThemeTest",
                    MB_OK | MB_ICONINFORMATION);
        return;
    }

    SHELLEXECUTEINFOW execute = {.cbSize = sizeof(execute), .hwnd = owner,
                                 .lpVerb = L"open", .lpFile = path,
                                 .nShow = SW_SHOWNORMAL};
    if (!ShellExecuteExW(&execute)) {
        WCHAR message[256];
        StringCchPrintfW(message, ARRAYSIZE(message),
                         L"Windows could not open this theme file (ShellExecute error %lu).\n\n"
                         L"Choose a valid .theme file. A standalone .msstyles file cannot be opened here.",
                         (unsigned long)GetLastError());
        MessageBoxW(owner, message, L"ThemeTest", MB_OK | MB_ICONERROR);
        return;
    }
    log_message("themetest: opened .theme with the Windows shell\n");
}

static LRESULT CALLBACK gallery_proc(HWND window, UINT msg, WPARAM wparam, LPARAM lparam)
{
    switch (msg) {
    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case ID_BROWSE_THEME:
            browse_theme_file(window);
            return 0;
        case ID_OPEN_THEME:
            open_theme_file(window);
            return 0;
        case ID_TOOLTIP:
            show_tip = !show_tip;
            update_tip(window, TRUE);
            return 0;
        case ID_EXIT:
            DestroyWindow(window);
            return 0;
        }
        break;

    case WM_HSCROLL:
        if ((HWND)lparam && (HWND)lparam != track) {
            HWND scroll = (HWND)lparam;
            SCROLLINFO info = {.cbSize = sizeof(info), .fMask = SIF_POS | SIF_PAGE | SIF_TRACKPOS};
            if (!GetScrollInfo(scroll, SB_CTL, &info)) return 0;
            int pos = info.nPos;
            switch (LOWORD(wparam)) {
            case SB_LINELEFT: --pos; break;
            case SB_LINERIGHT: ++pos; break;
            case SB_PAGELEFT: pos -= info.nPage ? (int)info.nPage : 1; break;
            case SB_PAGERIGHT: pos += info.nPage ? (int)info.nPage : 1; break;
            case SB_THUMBTRACK: pos = info.nTrackPos; break;
            case SB_THUMBPOSITION: pos = HIWORD(wparam); break;
            default: return 0;
            }
            SetScrollPos(scroll, SB_CTL, pos, TRUE);
        }
        return 0;

    case WM_THEMECHANGED:
        ++theme_changes;
        log_message("themetest: WM_THEMECHANGED\n");
        if (status) verify_theme(window);
        InvalidateRect(window, NULL, TRUE);
        return 0;

    case WM_APP_VERIFY_THEME:
        verify_theme(window);
        return 0;

    case WM_SIZE:
        if (status) SendMessageW(status, WM_SIZE, wparam, lparam);
        return 0;

    case WM_MOVE:
        if (tip && GetActiveWindow() == window) update_tip(window, TRUE);
        return 0;

    case WM_ACTIVATE:
        update_tip(window, LOWORD(wparam) != WA_INACTIVE);
        break;

    case WM_DESTROY:
        if (tip && IsWindow(tip)) DestroyWindow(tip);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, msg, wparam, lparam);
}

int main(void)
{
    HINSTANCE instance = GetModuleHandleW(NULL);
    HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
    union {
        FARPROC proc;
        OpenThemeDataForDpiFn function;
    } dpi_api = {0};
    if (ux) dpi_api.proc = GetProcAddress(ux, "OpenThemeDataForDpi");
    open_theme_data_for_dpi = dpi_api.function;
    INITCOMMONCONTROLSEX init = {sizeof(init), ICC_WIN95_CLASSES | ICC_STANDARD_CLASSES};
    if (!InitCommonControlsEx(&init)) {
        MessageBoxW(NULL, L"Windows could not initialize the common controls.",
                    L"ThemeTest startup error", MB_OK | MB_ICONERROR);
        return 1;
    }

    const WCHAR class_name[] = L"ThemeTestGallery";
    WNDCLASSEXW wc = {.cbSize = sizeof(wc), .lpfnWndProc = gallery_proc, .hInstance = instance,
                      .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)),
                      .hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1), .lpszClassName = class_name};
    if (!RegisterClassExW(&wc)) {
        WCHAR message[128];
        StringCchPrintfW(message, ARRAYSIZE(message),
                         L"Windows could not register the application window (error %lu).",
                         (unsigned long)GetLastError());
        MessageBoxW(NULL, message, L"ThemeTest startup error", MB_OK | MB_ICONERROR);
        return 1;
    }
    HWND window = CreateWindowExW(0, class_name, sizeof(void *) == 8 ? L"Visual Style Gallery (x64)" :
                                  L"Visual Style Gallery (x86)",
                                  WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                  CW_USEDEFAULT, CW_USEDEFAULT, 736, 555, NULL, NULL, instance, NULL);
    if (!window) {
        WCHAR message[128];
        StringCchPrintfW(message, ARRAYSIZE(message),
                         L"Windows could not create the application window (error %lu).",
                         (unsigned long)GetLastError());
        MessageBoxW(NULL, message, L"ThemeTest startup error", MB_OK | MB_ICONERROR);
        return 1;
    }
    HWND focus = make_gallery(window);

    ShowWindow(window, SW_SHOWNORMAL);
    UpdateWindow(window);
    if (focus) SetFocus(focus);
    log_bounds(window);
    update_tip(window, TRUE);
    PostMessageW(window, WM_APP_VERIFY_THEME, 0, 0);
    MSG message;
    BOOL next;
    while ((next = GetMessageW(&message, NULL, 0, 0)) > 0) {
        if (IsDialogMessageW(window, &message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return next < 0 ? 1 : (int)message.wParam;
}
