/* File Explorer is a Win32 application with a process-owned directory model. */
#include <windows.h>
#include <objbase.h>
#include <stdbool.h>
#include <stdio.h>
#include <limits.h>
#include <string.h>
#include <wchar.h>
#include <shellapi.h>
#include <commctrl.h>
#include <commdlg.h>

#include "fileexplorer/directory.h"
#include "fileexplorer/icons.h"
#include "fileexplorer/preview.h"
#include "fileexplorer/tabs.h"
#include "fileexplorer/status.h"
#include "fileexplorer/sort.h"
#include "fileexplorer/home.h"

LPWSTR *WINAPI CommandLineToArgvW(LPCWSTR, int *);

static ExplorerDirectory directory;
static ExplorerTabs *tabs;
static ExplorerStatusBar status_bar;
static ExplorerHome recent_items;
static HWND command_bar;
static HWND address_bar;
static HWND navigation_tree;
static HWND file_list;
static HWND preview_heading;
static HWND preview_bitmap;
static HWND preview_icon;
static HWND preview_name;
static HWND preview_type;
static HWND preview_size;
static HWND preview_dimensions;
static HWND preview_prompt;
static HWND preview_open_button;
static HWND preview_copy_button;
static HIMAGELIST file_images;
static int selection = -1;
static ExplorerSortMode sort_mode = EXPLORER_SORT_NAME;
static BOOL sort_descending;
static BOOL home_view;
static WCHAR startup_tab_path[MAX_PATH];

#define EXPLORER_HOME_PATH L"::{HOME}"
static ExplorerPreview preview;
static int preview_selection = -1;
static UINT dpi = 96;
static HFONT font;
static BOOL fonts(HWND w);

static int px(int value) { return MulDiv(value, dpi, 96); }
static int logical(int value) { return MulDiv(value, 96, dpi); }
static RECT client(HWND window)
{
    RECT rect = {0};
    GetClientRect(window, &rect);
    return rect;
}

static bool selected_path(WCHAR path[MAX_PATH]);
static void populate_file_list(void);
static void populate_home_list(void);
static void sync_navigation_selection(void);
static void layout_preview_panel(HWND w);
static void update_preview_panel(HWND w);
static void update_command_bar(void);
static void set_status(const char *text);
static SIZE_T active_item_count(void)
{
    return home_view ? recent_items.count : directory.count;
}

enum {
    CMD_EXPLORER_BACK = 2001,
    CMD_EXPLORER_FORWARD,
    CMD_EXPLORER_UP,
    CMD_EXPLORER_COPY,
    CMD_EXPLORER_PASTE,
    CMD_EXPLORER_NEW_FOLDER,
    CMD_EXPLORER_NEW_FILE,
    CMD_EXPLORER_IMPORT,
    CMD_EXPLORER_ADDRESS,
    CMD_EXPLORER_PREVIEW_OPEN,
    CMD_EXPLORER_PREVIEW_COPY,
};

#define WM_EXPLORER_GOTO_ADDRESS (WM_APP + 17)

static void update_command_bar(void)
{
    if (!command_bar) return;
    SIZE_T item_count = active_item_count();
    BOOL has_selection = selection >= 0 && (SIZE_T)selection < item_count;
    WCHAR selected[MAX_PATH];
    BOOL has_selected_path = has_selection && selected_path(selected);
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_BACK,
                 MAKELONG(ExplorerTabsCanBack(tabs), 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_FORWARD,
                 MAKELONG(ExplorerTabsCanForward(tabs), 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_UP, MAKELONG(directory.path[0] != 0, 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_COPY,
                 MAKELONG(has_selected_path, 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_PASTE,
                 MAKELONG(directory.path[0] != 0 && IsClipboardFormatAvailable(CF_HDROP), 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_NEW_FOLDER,
                 MAKELONG(directory.path[0] != 0, 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_NEW_FILE,
                 MAKELONG(directory.path[0] != 0, 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_IMPORT,
                 MAKELONG(directory.path[0] != 0, 0));
}
static const struct { const WCHAR *label; const WCHAR *path; } places[] = {
    {L"This PC", L""}, {L"Documents", L"C:\\Documents"},
    {L"Downloads", L"C:\\Downloads"}, {L"Pictures", L"C:\\Pictures"},
    {L"Personal", L"C:\\Personal"}, {L"Projects", L"C:\\Projects"},
    {L"Windows", L"C:\\Windows"},
};

static HTREEITEM navigation_items[ARRAYSIZE(places)];
static bool updating_navigation_selection;

static BOOL create_navigation_tree(HWND w)
{
    navigation_tree = CreateWindowExW(WS_EX_CLIENTEDGE, WC_TREEVIEWW, NULL,
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_HASBUTTONS |
                                          TVS_LINESATROOT | TVS_SHOWSELALWAYS,
                                      0, 0, 0, 0, w, (HMENU)(INT_PTR)101,
                                      GetModuleHandleW(NULL), NULL);
    if (!navigation_tree) return FALSE;

    for (unsigned i = 0; i < ARRAYSIZE(places); ++i) {
        if (i) {
            DWORD attributes = GetFileAttributesW(places[i].path);
            if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        }
        WCHAR label[64];
        wcscpy(label, places[i].label);
        TVINSERTSTRUCTW insert;
        memset(&insert, 0, sizeof(insert));
        insert.hParent = i ? navigation_items[0] : TVI_ROOT;
        insert.hInsertAfter = TVI_LAST;
        insert.item.mask = TVIF_TEXT | TVIF_PARAM;
        insert.item.pszText = label;
        insert.item.lParam = (LPARAM)i + 1;
        navigation_items[i] = (HTREEITEM)SendMessageW(navigation_tree, TVM_INSERTITEMW, 0,
                                                       (LPARAM)&insert);
        if (!navigation_items[i]) {
            DestroyWindow(navigation_tree);
            navigation_tree = NULL;
            memset(navigation_items, 0, sizeof(navigation_items));
            return FALSE;
        }
    }
    updating_navigation_selection = TRUE;
    if (navigation_items[0]) TreeView_Expand(navigation_tree, navigation_items[0], TVE_EXPAND);
    updating_navigation_selection = FALSE;
    sync_navigation_selection();
    return TRUE;
}

static void sync_navigation_selection(void)
{
    if (!navigation_tree) return;
    if (home_view) {
        updating_navigation_selection = TRUE;
        TreeView_SelectItem(navigation_tree, NULL);
        updating_navigation_selection = FALSE;
        return;
    }
    for (unsigned i = 0; i < ARRAYSIZE(places); ++i) {
        if (navigation_items[i] &&
            CompareStringOrdinal(directory.path, -1, places[i].path, -1, TRUE) == CSTR_EQUAL) {
            updating_navigation_selection = TRUE;
            TreeView_SelectItem(navigation_tree, navigation_items[i]);
            updating_navigation_selection = FALSE;
            return;
        }
    }
    updating_navigation_selection = TRUE;
    TreeView_SelectItem(navigation_tree, NULL);
    updating_navigation_selection = FALSE;
}

static HWND create_preview_static(HWND parent, const WCHAR *text, DWORD style, int id)
{
    return CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | style,
                           0, 0, 0, 0, parent, (HMENU)(INT_PTR)id,
                           GetModuleHandleW(NULL), NULL);
}

static BOOL create_preview_panel(HWND w)
{
    preview_heading = create_preview_static(w, L"Preview", SS_LEFT | SS_NOPREFIX, 110);
    preview_bitmap = create_preview_static(w, L"", SS_BITMAP | SS_CENTERIMAGE, 111);
    preview_icon = create_preview_static(w, L"", SS_ICON | SS_CENTERIMAGE, 112);
    preview_name = create_preview_static(w, L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 113);
    preview_type = create_preview_static(w, L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 114);
    preview_size = create_preview_static(w, L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 115);
    preview_dimensions = create_preview_static(w, L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 116);
    preview_prompt = create_preview_static(w, L"Select a file to see its details.",
                                           SS_LEFT | SS_NOPREFIX, 117);
    preview_open_button = CreateWindowExW(0, L"BUTTON", L"Open", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                          0, 0, 0, 0, w, (HMENU)(INT_PTR)CMD_EXPLORER_PREVIEW_OPEN,
                                          GetModuleHandleW(NULL), NULL);
    preview_copy_button = CreateWindowExW(0, L"BUTTON", L"Copy path", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                          0, 0, 0, 0, w, (HMENU)(INT_PTR)CMD_EXPLORER_PREVIEW_COPY,
                                          GetModuleHandleW(NULL), NULL);
    if (!preview_heading || !preview_bitmap || !preview_icon || !preview_name || !preview_type ||
        !preview_size || !preview_dimensions || !preview_prompt || !preview_open_button ||
        !preview_copy_button)
        return FALSE;
    layout_preview_panel(w);
    update_preview_panel(w);
    return TRUE;
}

static void place_preview_control(HWND control, int x, int y, int width, int height)
{
    if (control)
        SetWindowPos(control, NULL, px(x), px(y), px(width > 0 ? width : 0), px(height > 0 ? height : 0),
                     SWP_NOZORDER | SWP_NOACTIVATE);
}

static void layout_preview_panel(HWND w)
{
    RECT c = client(w);
    int client_width = logical(c.right);
    int client_height = logical(c.bottom);
    int preview_width = client_width >= 700 ? 220 : 0;
    BOOL visible = preview_width != 0;
    if (!visible) {
        HWND controls[] = {preview_heading, preview_bitmap, preview_icon, preview_name, preview_type,
                           preview_size, preview_dimensions, preview_prompt, preview_open_button,
                           preview_copy_button};
        for (unsigned i = 0; i < ARRAYSIZE(controls); ++i)
            if (controls[i]) ShowWindow(controls[i], SW_HIDE);
        return;
    }

    int x = client_width - preview_width + 16, y = 18, width = preview_width - 32;
    if (width < 1) width = 1;
    int image_y = y + 34;
    place_preview_control(preview_heading, x, y, width, 20);
    place_preview_control(preview_bitmap, x, image_y, width, 112);
    place_preview_control(preview_icon, x, image_y, width, 112);
    place_preview_control(preview_name, x, y + 174, width, 22);
    place_preview_control(preview_type, x, y + 198, width, 20);
    place_preview_control(preview_size, x, y + 220, width, 20);
    place_preview_control(preview_dimensions, x, y + 242, width, 20);
    place_preview_control(preview_prompt, x, image_y + 24, width, 48);

    int buttons_y = client_height - 38;
    int button_width = (width - 8) / 2;
    place_preview_control(preview_open_button, x, buttons_y, button_width, 28);
    place_preview_control(preview_copy_button, x + button_width + 8, buttons_y, button_width, 28);
    HWND controls[] = {preview_heading, preview_bitmap, preview_icon, preview_name, preview_type,
                       preview_size, preview_dimensions, preview_prompt, preview_open_button,
                       preview_copy_button};
    for (unsigned i = 0; i < ARRAYSIZE(controls); ++i)
        if (controls[i]) ShowWindow(controls[i], SW_SHOW);
}

static void update_preview_panel(HWND w)
{
    (void)w;
    RECT c = client(w);
    if (logical(c.right) < 700) {
        ExplorerPreviewClear(&preview);
        preview_selection = -1;
        return;
    }

    SIZE_T item_count = active_item_count();
    BOOL selected = selection >= 0 && (SIZE_T)selection < item_count;
    if (!selected) {
        ExplorerPreviewClear(&preview);
        preview_selection = -1;
        SetWindowTextW(preview_name, L"");
        SetWindowTextW(preview_dimensions, L"");
        SetWindowTextW(preview_prompt, L"Select a file to see its details.");
        EnableWindow(preview_open_button, FALSE);
        EnableWindow(preview_copy_button, FALSE);
        ExplorerPreviewPresent(&preview, preview_bitmap, preview_icon, preview_type, preview_size);
        ShowWindow(preview_prompt, SW_SHOW);
        return;
    }

    ExplorerEntry recent_entry = {0};
    const ExplorerEntry *entry;
    if (home_view) {
        ExplorerRecentEntry *recent = &recent_items.entries[selection];
        lstrcpynW(recent_entry.name, recent->name, MAX_PATH);
        recent_entry.attributes = recent->attributes;
        recent_entry.last_write = recent->updated;
        WIN32_FILE_ATTRIBUTE_DATA data;
        if (GetFileAttributesExW(recent->path, GetFileExInfoStandard, &data))
            recent_entry.bytes = ((ULONGLONG)data.nFileSizeHigh << 32) | data.nFileSizeLow;
        entry = &recent_entry;
    } else {
        entry = &directory.entries[selection];
    }
    BOOL refresh = preview_selection != selection;
    if (refresh) {
        WCHAR path[MAX_PATH];
        if (selected_path(path)) ExplorerPreviewLoad(&preview, entry, path);
        else ExplorerPreviewClear(&preview);
        preview_selection = selection;
    }
    SetWindowTextW(preview_name, entry->name);
    if (preview.width && preview.height) {
        WCHAR dimensions[48];
        swprintf(dimensions, ARRAYSIZE(dimensions), L"%u × %u pixels", preview.width, preview.height);
        SetWindowTextW(preview_dimensions, dimensions);
    } else {
        SetWindowTextW(preview_dimensions, L"");
    }
    SetWindowTextW(preview_prompt, L"");
    EnableWindow(preview_open_button, TRUE);
    EnableWindow(preview_copy_button, TRUE);
    if (refresh || preview.bitmap_window != preview_bitmap || preview.icon_window != preview_icon ||
        preview.type_window != preview_type || preview.size_window != preview_size)
        ExplorerPreviewPresent(&preview, preview_bitmap, preview_icon, preview_type, preview_size);
    ShowWindow(preview_prompt, SW_HIDE);
}

static void file_size(char *text, size_t capacity, ULONGLONG bytes)
{
    static const char *const suffix[] = {"bytes", "KB", "MB", "GB", "TB"};
    unsigned unit = 0;
    while (bytes >= 1024 && unit + 1 < sizeof(suffix) / sizeof(*suffix)) {
        bytes /= 1024;
        ++unit;
    }
    snprintf(text, capacity, "%llu %s", bytes, suffix[unit]);
}

static void size_text(WCHAR *text, int capacity, ULONGLONG bytes)
{
    char narrow[48];
    file_size(narrow, sizeof(narrow), bytes);
    MultiByteToWideChar(CP_UTF8, 0, narrow, -1, text, capacity);
}

static void populate_file_list(void)
{
    if (!file_list) return;
    static const WCHAR *labels[] = {L"Name", L"Type", L"Size"};
    for (int i = 0; i < ARRAYSIZE(labels); ++i) {
        LVCOLUMNW column = {.mask = LVCF_TEXT, .pszText = (LPWSTR)labels[i]};
        SendMessageW(file_list, LVM_SETCOLUMNW, i, (LPARAM)&column);
    }
    SendMessageW(file_list, LVM_DELETEALLITEMS, 0, 0);
    HIMAGELIST replacement = ImageList_Create(px(16), px(16), ILC_COLOR32 | ILC_MASK, 0, 16);
    bool images_ready = replacement != NULL;
    if (replacement) {
        for (SIZE_T i = 0; i < directory.count; ++i) {
            WCHAR path[MAX_PATH];
            HICON icon = ExplorerJoinPath(path, directory.path, directory.entries[i].name)
                             ? ExplorerFileIcon(path, directory.entries[i].attributes, px(16))
                             : NULL;
            if (icon) {
                ImageList_ReplaceIcon(replacement, -1, icon);
                DestroyIcon(icon);
            } else {
                ImageList_ReplaceIcon(replacement, -1, LoadIconW(NULL, (LPCWSTR)(UINT_PTR)32512));
            }
        }
        HIMAGELIST old = (HIMAGELIST)SendMessageW(file_list, LVM_SETIMAGELIST, LVSIL_SMALL, (LPARAM)replacement);
        if (old) ImageList_Destroy(old);
        file_images = replacement;
    }
    for (SIZE_T i = 0; i < directory.count && i <= INT_MAX; ++i) {
        ExplorerEntry *entry = &directory.entries[i];
        LVITEMW item = {.mask = LVIF_TEXT | (images_ready ? LVIF_IMAGE : 0), .iItem = (int)i,
                        .pszText = entry->name, .iImage = images_ready ? (int)i : -1};
        if (SendMessageW(file_list, LVM_INSERTITEMW, 0, (LPARAM)&item) < 0) break;

        WCHAR type[MAX_PATH];
        if (!directory.path[0]) wcscpy(type, L"Drive");
        else wcscpy(type, (entry->attributes & FILE_ATTRIBUTE_DIRECTORY) ? L"Folder" : L"File");
        item.iSubItem = 1;
        item.pszText = type;
        SendMessageW(file_list, LVM_SETITEMTEXTW, i, (LPARAM)&item);

        WCHAR size[48];
        if (!directory.path[0] && entry->capacity_known) size_text(size, ARRAYSIZE(size), entry->free_bytes);
        else if (entry->attributes & FILE_ATTRIBUTE_DIRECTORY) size[0] = 0;
        else size_text(size, ARRAYSIZE(size), entry->bytes);
        item.iSubItem = 2;
        item.pszText = size;
        SendMessageW(file_list, LVM_SETITEMTEXTW, i, (LPARAM)&item);
    }
    if (selection >= 0 && (SIZE_T)selection < directory.count) {
        LVITEMW state = {.state = LVIS_SELECTED | LVIS_FOCUSED, .stateMask = LVIS_SELECTED | LVIS_FOCUSED};
        SendMessageW(file_list, LVM_SETITEMSTATE, selection, (LPARAM)&state);
        SendMessageW(file_list, LVM_ENSUREVISIBLE, selection, FALSE);
    }
}

static void populate_home_list(void)
{
    if (!file_list) return;
    static const WCHAR *labels[] = {L"Name", L"Location", L"Modified"};
    for (int i = 0; i < ARRAYSIZE(labels); ++i) {
        LVCOLUMNW column = {.mask = LVCF_TEXT, .pszText = (LPWSTR)labels[i]};
        SendMessageW(file_list, LVM_SETCOLUMNW, i, (LPARAM)&column);
    }
    SendMessageW(file_list, LVM_DELETEALLITEMS, 0, 0);
    HIMAGELIST replacement = ImageList_Create(px(16), px(16), ILC_COLOR32 | ILC_MASK, 0, 16);
    bool images_ready = replacement != NULL;
    if (replacement) {
        for (SIZE_T i = 0; i < recent_items.count; ++i) {
            HICON icon = ExplorerFileIcon(recent_items.entries[i].path,
                                          recent_items.entries[i].attributes, px(16));
            if (icon) {
                ImageList_ReplaceIcon(replacement, -1, icon);
                DestroyIcon(icon);
            } else {
                ImageList_ReplaceIcon(replacement, -1,
                                      LoadIconW(NULL, (LPCWSTR)(UINT_PTR)32512));
            }
        }
        HIMAGELIST old = (HIMAGELIST)SendMessageW(file_list, LVM_SETIMAGELIST,
                                                  LVSIL_SMALL, (LPARAM)replacement);
        if (old) ImageList_Destroy(old);
        file_images = replacement;
    }
    for (SIZE_T i = 0; i < recent_items.count && i <= INT_MAX; ++i) {
        ExplorerRecentEntry *entry = &recent_items.entries[i];
        LVITEMW item = {.mask = LVIF_TEXT | (images_ready ? LVIF_IMAGE : 0), .iItem = (int)i,
                        .pszText = entry->name, .iImage = images_ready ? (int)i : -1};
        if (SendMessageW(file_list, LVM_INSERTITEMW, 0, (LPARAM)&item) < 0) break;
        item.iSubItem = 1;
        item.pszText = entry->path;
        SendMessageW(file_list, LVM_SETITEMTEXTW, i, (LPARAM)&item);
        SYSTEMTIME modified;
        WCHAR date[64] = L"";
        if (FileTimeToSystemTime(&entry->updated, &modified))
            GetDateFormatW(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &modified, NULL,
                           date, ARRAYSIZE(date));
        item.iSubItem = 2;
        item.pszText = date;
        SendMessageW(file_list, LVM_SETITEMTEXTW, i, (LPARAM)&item);
    }
    if (selection >= 0 && (SIZE_T)selection < recent_items.count) {
        LVITEMW state = {.state = LVIS_SELECTED | LVIS_FOCUSED,
                         .stateMask = LVIS_SELECTED | LVIS_FOCUSED};
        SendMessageW(file_list, LVM_SETITEMSTATE, selection, (LPARAM)&state);
        SendMessageW(file_list, LVM_ENSUREVISIBLE, selection, FALSE);
    }
}

static void select_file_row(int row)
{
    if (!file_list) return;
    LVITEMW item = {.stateMask = LVIS_SELECTED | LVIS_FOCUSED};
    SendMessageW(file_list, LVM_SETITEMSTATE, (WPARAM)-1, (LPARAM)&item);
    if (row >= 0 && (SIZE_T)row < active_item_count()) {
        item.state = LVIS_SELECTED | LVIS_FOCUSED;
        SendMessageW(file_list, LVM_SETITEMSTATE, row, (LPARAM)&item);
        SendMessageW(file_list, LVM_ENSUREVISIBLE, row, FALSE);
    }
}

static void layout_file_list(HWND w)
{
    RECT c = client(w);
    int width = c.right;
    int height = c.bottom;
    int tabs_height = px(36), command_height = px(48), side_width = px(184);
    int preview_width = width >= px(700) ? px(220) : 0;
    int status_top = height;
    ExplorerTabsLayout(tabs, 0, 0, width, tabs_height);
    if (command_bar)
        SetWindowPos(command_bar, NULL, 0, tabs_height, width * 2 / 3, command_height,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    if (address_bar)
        SetWindowPos(address_bar, NULL, width * 2 / 3 + px(8), tabs_height + px(8),
                     width - width * 2 / 3 - px(16), px(32), SWP_NOZORDER | SWP_NOACTIVATE);
    ExplorerStatusLayout(&status_bar, width, height, dpi);
    if (status_bar.window) {
        RECT status_rect;
        GetWindowRect(status_bar.window, &status_rect);
        MapWindowPoints(NULL, w, (POINT *)&status_rect, 2);
        status_top = status_rect.top;
    }
    int content_y = tabs_height + command_height;
    int content_height = status_top - content_y;
    if (content_height < 0) content_height = 0;
    if (navigation_tree)
        SetWindowPos(navigation_tree, NULL, 0, content_y, side_width, content_height,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    if (file_list)
        SetWindowPos(file_list, NULL, side_width, content_y,
                     width - side_width - preview_width, content_height,
                     SWP_NOZORDER | SWP_NOACTIVATE);
}

static void scale_file_list_columns(void)
{
    static const int widths[] = {360, 140, 120};
    if (!file_list) return;
    for (int i = 0; i < ARRAYSIZE(widths); ++i)
        SendMessageW(file_list, LVM_SETCOLUMNWIDTH, i, px(widths[i]));
}

static void set_status(const char *text)
{
    WCHAR wide[160] = L"";
    if (text) MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, ARRAYSIZE(wide));
    ExplorerStatusSetText(&status_bar, wide);
}

static BOOL show_directory(HWND w, const WCHAR *path)
{
    WCHAR previous[MAX_PATH];
    wcscpy(previous, directory.path);
    if (!ExplorerReadDirectory(&directory, path)) {
        char message[96];
        snprintf(message, sizeof(message), "Could not open the folder (error %lu)",
                 (unsigned long)directory.error);
        set_status(message);
        sync_navigation_selection();
        return FALSE;
    }
    home_view = FALSE;
    ExplorerSortDirectory(&directory, sort_mode, sort_descending);
    if (directory.path[0] && wcscmp(previous, directory.path))
        SHAddToRecentDocs(SHARD_PATHW, directory.path);
    selection = directory.count ? 0 : -1;
    populate_file_list();
    layout_file_list(w);
    preview_selection = -1;
    ExplorerPreviewClear(&preview);
    set_status("");
    ExplorerStatusSetItemCount(&status_bar, directory.count);
    if (address_bar) SetWindowTextW(address_bar, directory.path[0] ? directory.path : L"This PC");
    sync_navigation_selection();
    update_preview_panel(w);
    update_command_bar();
    return TRUE;
}

static BOOL show_home(HWND w)
{
    if (!ExplorerHomeReadRecent(&recent_items)) {
        char message[96];
        snprintf(message, sizeof(message), "Could not read Recent items (error %lu)",
                 (unsigned long)recent_items.error);
        set_status(message);
        return FALSE;
    }
    home_view = TRUE;
    selection = recent_items.count ? 0 : -1;
    populate_home_list();
    set_status("");
    ExplorerStatusSetItemCount(&status_bar, recent_items.count);
    if (address_bar) SetWindowTextW(address_bar, L"Home");
    sync_navigation_selection();
    preview_selection = -1;
    update_preview_panel(w);
    update_command_bar();
    return TRUE;
}

static void refresh_directory(HWND w)
{
    if (home_view) {
        show_home(w);
        return;
    }
    WCHAR selected[MAX_PATH] = L"";
    if (!selected_path(selected)) selected[0] = 0;
    if (!ExplorerRefreshDirectory(&directory)) {
        char message[96];
        snprintf(message, sizeof(message), "Could not refresh the folder (error %lu)",
                 (unsigned long)directory.error);
        set_status(message);
        return;
    }
    if (!ExplorerSortDirectory(&directory, sort_mode, sort_descending))
        set_status("Could not sort the folder items");
    selection = -1;
    if (selected[0]) {
        for (SIZE_T i = 0; i < directory.count; ++i) {
            WCHAR path[MAX_PATH];
            if (ExplorerJoinPath(path, directory.path, directory.entries[i].name) &&
                CompareStringOrdinal(path, -1, selected, -1, TRUE) == CSTR_EQUAL) {
                selection = (int)i;
                break;
            }
        }
    }
    populate_file_list();
    ExplorerStatusSetItemCount(&status_bar, directory.count);
    preview_selection = -1;
    update_preview_panel(w);
    update_command_bar();
}

static BOOL tab_navigate(void *context, LPCWSTR path)
{
    if (CompareStringOrdinal(path, -1, EXPLORER_HOME_PATH, -1, TRUE) == CSTR_EQUAL)
        return show_home((HWND)context);
    return show_directory((HWND)context, path);
}

static bool navigate(HWND w, const WCHAR *path, bool remember)
{
    BOOL result = remember ? ExplorerTabsNavigate(tabs, path) : show_directory(w, path);
    update_command_bar();
    return result != FALSE;
}

static void back(HWND w)
{
    (void)w;
    ExplorerTabsBack(tabs);
    update_command_bar();
}

static void forward(HWND w)
{
    (void)w;
    ExplorerTabsForward(tabs);
    update_command_bar();
}

static void up(HWND w)
{
    if (home_view) {
        navigate(w, L"", true);
        return;
    }
    WCHAR parent[MAX_PATH];
    wcscpy(parent, directory.path);
    ExplorerParentPath(parent);
    navigate(w, parent, true);
}

static bool selected_path(WCHAR path[MAX_PATH])
{
    if (selection < 0) return false;
    if (home_view)
        return (SIZE_T)selection < recent_items.count &&
               lstrcpynW(path, recent_items.entries[selection].path, MAX_PATH) != NULL;
    return (SIZE_T)selection < directory.count &&
           ExplorerJoinPath(path, directory.path, directory.entries[selection].name);
}

static void open_item(HWND w)
{
    WCHAR path[MAX_PATH];
    if (!selected_path(path)) return;
    DWORD attributes = home_view ? recent_items.entries[selection].attributes
                                 : directory.entries[selection].attributes;
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
        navigate(w, path, true);
        return;
    }
    SHELLEXECUTEINFOW open = {.cbSize = sizeof(open), .hwnd = w, .lpVerb = L"open", .lpFile = path,
                             .lpDirectory = directory.path, .nShow = SW_SHOWNORMAL};
    if (ShellExecuteExW(&open) || GetLastError() == ERROR_CANCELLED) return;
    if (GetLastError() == ERROR_NO_ASSOCIATION) {
        open.lpVerb = L"edit";
        if (ShellExecuteExW(&open)) return;
    }
    set_status("Could not open the file");
}

static void create_item(HWND w, bool folder)
{
    if (!directory.path[0]) return;
    const WCHAR *base = folder ? L"New folder" : L"New Text Document";
    const WCHAR *extension = folder ? L"" : L".txt";
    WCHAR name[MAX_PATH], path[MAX_PATH];
    for (int number = 1; number < 100; ++number) {
        if (number == 1) swprintf(name, MAX_PATH, L"%ls%ls", base, extension);
        else swprintf(name, MAX_PATH, L"%ls (%d)%ls", base, number, extension);
        if (!ExplorerJoinPath(path, directory.path, name)) break;
        BOOL created = FALSE;
        if (folder) created = CreateDirectoryW(path, NULL);
        else {
            HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
            if (file != INVALID_HANDLE_VALUE) {
                CloseHandle(file);
                created = TRUE;
            }
        }
        if (created) {
            if (navigate(w, directory.path, false)) {
                for (SIZE_T i = 0; i < directory.count; ++i) {
                    if (wcscmp(directory.entries[i].name, name)) continue;
                    selection = (int)i;
                    populate_file_list();
                    break;
                }
            }
            update_command_bar();
            return;
        }
        DWORD error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) break;
    }
    set_status("Could not create the item");
}

static void copy_item(HWND w, bool cut)
{
    WCHAR path[MAX_PATH];
    if (!selected_path(path) || !OpenClipboard(w)) return;
    SIZE_T bytes = (wcslen(path) + 2) * sizeof(WCHAR);
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + bytes);
    DROPFILES *drop = data ? GlobalLock(data) : NULL;
    HGLOBAL effect_data = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    DWORD format = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    if (drop) {
        *drop = (DROPFILES){ .pFiles = sizeof(*drop), .fWide = TRUE };
        wcscpy((WCHAR *)(drop + 1), path);
        GlobalUnlock(data);
        if (EmptyClipboard() && SetClipboardData(CF_HDROP, data)) {
            data = NULL;
            DWORD effect = cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
            void *slot = effect_data ? GlobalLock(effect_data) : NULL;
            if (slot) {
                memcpy(slot, &effect, sizeof(effect));
                GlobalUnlock(effect_data);
                if (format && SetClipboardData(format, effect_data)) {
                    effect_data = NULL;
                    set_status(cut ? "Cut" : "Copied");
                } else {
                    set_status(cut ? "Cut queued as copy" : "Copied");
                }
            } else {
                set_status(cut ? "Cut queued as copy" : "Copied");
            }
        }
    }
    if (data) GlobalFree(data);
    if (effect_data) GlobalFree(effect_data);
    CloseClipboard();
}

static void copy_path(HWND w)
{
    WCHAR path[MAX_PATH];
    if (!selected_path(path) || !OpenClipboard(w)) return;
    SIZE_T bytes = (wcslen(path) + 1) * sizeof(*path);
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, bytes);
    void *text = data ? GlobalLock(data) : NULL;
    if (text) {
        memcpy(text, path, bytes);
        GlobalUnlock(data);
        if (EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, data)) {
            data = NULL;
            set_status("Path copied");
        }
    }
    if (data) GlobalFree(data);
    CloseClipboard();
    update_command_bar();
}

static void paste_files(HWND w)
{
    if (!directory.path[0] || !OpenClipboard(w)) return;
    HDROP files = (HDROP)GetClipboardData(CF_HDROP);
    unsigned count = files ? DragQueryFileW(files, (UINT)-1, NULL, 0) : 0;
    DWORD effect_format = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    HGLOBAL effect_data = effect_format ? (HGLOBAL)GetClipboardData(effect_format) : NULL;
    DWORD preferred_effect = 0;
    if (effect_data && GlobalSize(effect_data) >= sizeof(preferred_effect)) {
        const DWORD *effect = GlobalLock(effect_data);
        if (effect) {
            preferred_effect = *effect;
            GlobalUnlock(effect_data);
        }
    }
    SIZE_T chars = 1;
    for (unsigned i = 0; i < count; ++i) {
        UINT needed = DragQueryFileW(files, i, NULL, 0);
        if (!needed || needed >= MAX_PATH || chars > SIZE_MAX - (SIZE_T)needed - 1) continue;
        chars += (SIZE_T)needed + 1;
    }
    WCHAR *sources = chars <= SIZE_MAX / sizeof(WCHAR)
                         ? HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, chars * sizeof(WCHAR))
                         : NULL;
    SIZE_T offset = 0;
    unsigned usable = 0;
    if (sources) {
        for (unsigned i = 0; i < count; ++i) {
            UINT needed = DragQueryFileW(files, i, NULL, 0);
            if (!needed || needed >= MAX_PATH || offset + needed + 1 >= chars) continue;
            if (DragQueryFileW(files, i, sources + offset, needed + 1) != needed) continue;
            offset += (SIZE_T)needed + 1;
            ++usable;
        }
    }
    CloseClipboard();
    if (!sources) {
        set_status("Could not read the clipboard paths");
    } else if (!offset) {
        set_status("Clipboard contains no usable paths");
    } else {
        SHFILEOPSTRUCTW operation = {
            .wFunc = preferred_effect == DROPEFFECT_MOVE ? FO_MOVE : FO_COPY,
            .pFrom = sources,
            .pTo = directory.path,
            .fFlags = FOF_NOERRORUI | (preferred_effect == DROPEFFECT_MOVE ? 0 : FOF_NOCONFIRMATION),
        };
        int error = SHFileOperationW(&operation);
        if (!error && !operation.fAnyOperationsAborted) {
            if (preferred_effect == DROPEFFECT_MOVE && GetClipboardOwner() == w && OpenClipboard(w)) {
                EmptyClipboard();
                CloseClipboard();
            }
            navigate(w, directory.path, false);
            { char message[96]; snprintf(message, sizeof(message), "%s %u item%s",
                     preferred_effect == DROPEFFECT_MOVE ? "Moved" : "Pasted", usable,
                     usable == 1 ? "" : "s"); set_status(message); }
        } else {
            { char message[96]; snprintf(message, sizeof(message), "Could not paste files (error %d)", error); set_status(message); }
        }
    }
    if (sources) HeapFree(GetProcessHeap(), 0, sources);
    update_command_bar();
}

static void import_file(HWND w)
{
    if (!directory.path[0]) return;
    WCHAR source[MAX_PATH + 1] = L"";
    OPENFILENAMEW dialog = {
        .lStructSize = sizeof(dialog),
        .hwndOwner = w,
        .lpstrFilter = L"All files (*.*)\0*.*\0\0",
        .lpstrFile = source,
        .nMaxFile = ARRAYSIZE(source),
        .Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY,
        .lpstrTitle = L"Import file",
    };
    if (!GetOpenFileNameW(&dialog)) {
        if (CommDlgExtendedError()) set_status("Could not open the file picker");
        return;
    }
    source[wcslen(source) + 1] = 0;
    SHFILEOPSTRUCTW operation = {
        .hwnd = w,
        .wFunc = FO_COPY,
        .pFrom = source,
        .pTo = directory.path,
        .fFlags = FOF_NOERRORUI | FOF_NOCONFIRMATION,
    };
    int error = SHFileOperationW(&operation);
    if (!error && !operation.fAnyOperationsAborted) {
        navigate(w, directory.path, false);
        set_status("File imported");
    } else {
        char message[96];
        snprintf(message, sizeof(message), "Could not import file (error %d)", error);
        set_status(message);
    }
}

static BOOL create_command_bar(HWND w)
{
    command_bar = CreateWindowExW(0, TOOLBARCLASSNAMEW, NULL,
                                  WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT | TBSTYLE_LIST | TBSTYLE_TOOLTIPS,
                                  0, 0, 0, 0, w, (HMENU)(INT_PTR)99,
                                  GetModuleHandleW(NULL), NULL);
    if (!command_bar) return FALSE;
    SendMessageW(command_bar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    static const WCHAR labels[] = L"Back\0Forward\0Up\0Copy\0Paste\0New folder\0New text document\0Import file...\0";
    int first_string = (int)SendMessageW(command_bar, TB_ADDSTRINGW, 0, (LPARAM)labels);
    if (first_string < 0) {
        DestroyWindow(command_bar);
        command_bar = NULL;
        return FALSE;
    }
    static const int ids[] = {
        CMD_EXPLORER_BACK, CMD_EXPLORER_FORWARD, CMD_EXPLORER_UP, CMD_EXPLORER_COPY,
        CMD_EXPLORER_PASTE, CMD_EXPLORER_NEW_FOLDER, CMD_EXPLORER_NEW_FILE,
        CMD_EXPLORER_IMPORT,
    };
    TBBUTTON buttons[ARRAYSIZE(ids)];
    memset(buttons, 0, sizeof(buttons));
    for (int i = 0; i < ARRAYSIZE(ids); ++i) {
        buttons[i].iBitmap = -1;
        buttons[i].idCommand = ids[i];
        buttons[i].fsState = TBSTATE_ENABLED;
        buttons[i].fsStyle = BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT;
        buttons[i].iString = first_string + i;
    }
    if (!SendMessageW(command_bar, TB_ADDBUTTONSW, ARRAYSIZE(buttons), (LPARAM)buttons)) {
        DestroyWindow(command_bar);
        command_bar = NULL;
        return FALSE;
    }
    update_command_bar();
    return TRUE;
}

static void navigate_address(HWND w)
{
    if (!address_bar) return;
    int length = GetWindowTextLengthW(address_bar);
    WCHAR path[MAX_PATH];
    if (length < 0 || length >= MAX_PATH ||
        GetWindowTextW(address_bar, path, ARRAYSIZE(path)) != length) {
        set_status("The path is too long");
        SetWindowTextW(address_bar, directory.path[0] ? directory.path : L"This PC");
            return;
    }
    if (CompareStringOrdinal(path, -1, L"Home", -1, TRUE) == CSTR_EQUAL) {
        if (!navigate(w, EXPLORER_HOME_PATH, true))
            SetWindowTextW(address_bar, directory.path[0] ? directory.path : L"This PC");
        return;
    }
    if (CompareStringOrdinal(path, -1, L"This PC", -1, TRUE) == CSTR_EQUAL) path[0] = 0;
    if (!home_view && CompareStringOrdinal(path, -1, directory.path, -1, TRUE) == CSTR_EQUAL) {
        SetWindowTextW(address_bar, directory.path[0] ? directory.path : L"This PC");
        return;
    }
    if (!navigate(w, path, true))
        SetWindowTextW(address_bar, directory.path[0] ? directory.path : L"This PC");
}

static LRESULT CALLBACK address_bar_keys(HWND h, UINT msg, WPARAM wp, LPARAM lp,
                                         UINT_PTR subclass, DWORD_PTR parent)
{
    (void)lp;
    (void)subclass;
    if (msg == WM_KEYDOWN && wp == VK_RETURN) {
        SendMessageW((HWND)parent, WM_EXPLORER_GOTO_ADDRESS, 0, 0);
        return 0;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

static BOOL create_address_bar(HWND w)
{
    address_bar = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT",
                                  directory.path[0] ? directory.path : L"This PC",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                  0, 0, 0, 0, w, (HMENU)(INT_PTR)CMD_EXPLORER_ADDRESS,
                                  GetModuleHandleW(NULL), NULL);
    if (!address_bar) return FALSE;
    SetWindowSubclass(address_bar, address_bar_keys, 2, (DWORD_PTR)w);
    return TRUE;
}

static BOOL fonts(HWND w)
{
    UINT current = GetDpiForWindow(w);
    dpi = current ? current : 96;
    if (font) DeleteObject(font);
    font = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                       ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Inter");
    if (file_list) SendMessageW(file_list, WM_SETFONT, (WPARAM)font, TRUE);
    if (navigation_tree) SendMessageW(navigation_tree, WM_SETFONT, (WPARAM)font, TRUE);
    HWND controls[] = {preview_heading, preview_bitmap, preview_icon, preview_name, preview_type,
                       preview_size, preview_dimensions, preview_prompt, preview_open_button,
                       preview_copy_button};
    for (unsigned i = 0; i < ARRAYSIZE(controls); ++i)
        if (controls[i]) SendMessageW(controls[i], WM_SETFONT, (WPARAM)font, TRUE);
    if (command_bar) SendMessageW(command_bar, WM_SETFONT, (WPARAM)font, TRUE);
    if (address_bar) SendMessageW(address_bar, WM_SETFONT, (WPARAM)font, TRUE);
    return font != NULL;
}

static LRESULT CALLBACK file_list_keys(HWND h, UINT msg, WPARAM wp, LPARAM lp,
                                       UINT_PTR subclass, DWORD_PTR parent)
{
    (void)subclass;
    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        bool control = GetKeyState(VK_CONTROL) < 0;
        bool alt = GetKeyState(VK_MENU) < 0;
        if ((control && (wp == 'C' || wp == 'X' || wp == 'V')) ||
            (alt && (wp == VK_LEFT || wp == VK_RIGHT)) || wp == VK_BACK ||
            wp == VK_RETURN || wp == VK_F5)
            return SendMessageW((HWND)parent, msg, wp, lp);
    }
    return DefSubclassProc(h, msg, wp, lp);
}

static BOOL create_file_list(HWND w)
{
    file_list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, NULL,
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL,
                                0, 0, 0, 0, w, (HMENU)(INT_PTR)100, GetModuleHandleW(NULL), NULL);
    if (!file_list) return FALSE;
    SetWindowSubclass(file_list, file_list_keys, 1, (DWORD_PTR)w);
    SendMessageW(file_list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                 LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    const WCHAR *labels[] = {L"Name", L"Type", L"Size"};
    const int widths[] = {360, 140, 120};
    for (int i = 0; i < 3; ++i) {
        LVCOLUMNW column = {.mask = LVCF_TEXT | LVCF_WIDTH, .cx = px(widths[i]), .pszText = (LPWSTR)labels[i]};
        if (SendMessageW(file_list, LVM_INSERTCOLUMNW, i, (LPARAM)&column) < 0) {
            DestroyWindow(file_list);
            file_list = NULL;
            return FALSE;
        }
    }
    scale_file_list_columns();
    populate_file_list();
    layout_file_list(w);
    return TRUE;
}

static LRESULT CALLBACK window_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        dpi = GetDpiForWindow(w);
        if (!dpi) dpi = 96;
        if (!ExplorerStatusCreate(&status_bar, w, 98, font)) return -1;
        if (!create_command_bar(w)) return -1;
        if (!create_address_bar(w)) {
            DestroyWindow(command_bar);
            command_bar = NULL;
            return -1;
        }
        if (!create_navigation_tree(w)) {
            DestroyWindow(address_bar);
            address_bar = NULL;
            DestroyWindow(command_bar);
            command_bar = NULL;
            return -1;
        }
        if (!create_file_list(w)) {
            DestroyWindow(navigation_tree);
            navigation_tree = NULL;
            DestroyWindow(address_bar);
            address_bar = NULL;
            DestroyWindow(command_bar);
            command_bar = NULL;
            return -1;
        }
        if (!create_preview_panel(w)) return -1;
        tabs = ExplorerTabsCreate(w, GetModuleHandleW(NULL), startup_tab_path, tab_navigate, w);
        if (!tabs) return -1;
        fonts(w);
        if (status_bar.window) SendMessageW(status_bar.window, WM_SETFONT, (WPARAM)font, FALSE);
        ExplorerStatusSetItemCount(&status_bar, directory.count);
        layout_file_list(w);
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == CMD_EXPLORER_ADDRESS) {
            if (HIWORD(wp) == EN_KILLFOCUS) navigate_address(w);
            return 0;
        }
        if (ExplorerTabsHandleCommand(tabs, LOWORD(wp))) {
            update_command_bar();
            layout_file_list(w);
            return 0;
        }
        switch (LOWORD(wp)) {
        case CMD_EXPLORER_BACK: back(w); break;
        case CMD_EXPLORER_FORWARD: forward(w); break;
        case CMD_EXPLORER_UP: up(w); break;
        case CMD_EXPLORER_COPY: copy_item(w, false); break;
        case CMD_EXPLORER_PASTE: paste_files(w); break;
        case CMD_EXPLORER_NEW_FOLDER: create_item(w, true); break;
        case CMD_EXPLORER_NEW_FILE: create_item(w, false); break;
        case CMD_EXPLORER_IMPORT: import_file(w); break;
        case CMD_EXPLORER_PREVIEW_OPEN: open_item(w); break;
        case CMD_EXPLORER_PREVIEW_COPY: copy_path(w); break;
        default: break;
        }
        return 0;
    case WM_EXPLORER_GOTO_ADDRESS:
        navigate_address(w);
        return 0;
    case WM_NOTIFY: {
        NMHDR *header = (NMHDR *)lp;
        if (!header) break;
        if (ExplorerTabsHandleNotify(tabs, header)) {
            update_command_bar();
            update_preview_panel(w);
            return 0;
        }
        if (header->hwndFrom == navigation_tree) {
            if (header->code == TVN_SELCHANGEDW && !updating_navigation_selection) {
                NMTREEVIEWW *change = (NMTREEVIEWW *)lp;
                LPARAM encoded = change->itemNew.lParam;
                if (encoded > 0) {
                    unsigned index = (unsigned)(encoded - 1);
                    if (index < ARRAYSIZE(places)) navigate(w, places[index].path, true);
                }
                return 0;
            }
            break;
        }
        if (header->hwndFrom != file_list) break;
        if (header->code == LVN_ITEMCHANGED) {
            NMLISTVIEW *change = (NMLISTVIEW *)lp;
            if (change->iItem >= 0 && (change->uChanged & LVIF_STATE)) {
                if (change->uNewState & LVIS_SELECTED) selection = change->iItem;
                else if ((change->uOldState & LVIS_SELECTED) && selection == change->iItem) selection = -1;
                update_command_bar();
                preview_selection = -1;
                update_preview_panel(w);
                        }
            return 0;
        }
        if (header->code == NM_DBLCLK) {
            open_item(w);
            return 0;
        }
        break;
    }
    case WM_THEMECHANGED:
        return DefWindowProcW(w, msg, wp, lp);
    case WM_SYSCOLORCHANGE: {
        /* Let the default procedure refresh the native child controls. */
        LRESULT result = DefWindowProcW(w, msg, wp, lp);
        return result;
    }
    case WM_SYSKEYDOWN:
    case WM_KEYDOWN:
        if (GetKeyState(VK_MENU) < 0 && wp == VK_LEFT) { back(w); return 0; }
        if (GetKeyState(VK_MENU) < 0 && wp == VK_RIGHT) { forward(w); return 0; }
        if (GetKeyState(VK_CONTROL) < 0 && wp == 'C') { copy_item(w, false); return 0; }
        if (GetKeyState(VK_CONTROL) < 0 && wp == 'X') { copy_item(w, true); return 0; }
        if (GetKeyState(VK_CONTROL) < 0 && wp == 'V') { paste_files(w); return 0; }
        if (wp == VK_BACK) { up(w); return 0; }
        if (wp == VK_RETURN) { open_item(w); return 0; }
        if (wp == VK_F5) { refresh_directory(w); return 0; }
        if (wp == VK_UP || wp == VK_DOWN) {
            int next = selection + (wp == VK_UP ? -1 : 1);
            if (next >= 0 && (SIZE_T)next < active_item_count()) {
                selection = next;
                select_file_row(next);
                update_command_bar();
                preview_selection = -1;
                update_preview_panel(w);
            }
            return 0;
        }
        break;
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        dpi = HIWORD(wp) ? HIWORD(wp) : 96;
        fonts(w);
        scale_file_list_columns();
        populate_file_list();
        layout_file_list(w);
        layout_preview_panel(w);
        update_preview_panel(w);
        SetWindowPos(w, NULL, r->left, r->top, r->right-r->left, r->bottom-r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE:
        layout_file_list(w);
        layout_preview_panel(w);
        update_preview_panel(w);
        break;
    case WM_ACTIVATE:
        update_command_bar();
        break;
    case WM_DESTROY:
        ExplorerTabsDestroy(tabs);
        tabs = NULL;
        ExplorerStatusDestroy(&status_bar);
        if (file_list) SendMessageW(file_list, LVM_SETIMAGELIST, LVSIL_SMALL, 0);
        if (file_images) { ImageList_Destroy(file_images); file_images = NULL; }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

int main(void)
{
    int argc;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool loaded = ExplorerReadDirectory(&directory, argv && argc > 1 ? argv[1] : NULL);
    if (argv && argc > 1) lstrcpynW(startup_tab_path, directory.path, MAX_PATH);
    else lstrcpynW(startup_tab_path, EXPLORER_HOME_PATH, MAX_PATH);
    if (argv) LocalFree(argv);
    if (!loaded) return 1;
    if (directory.path[0]) SHAddToRecentDocs(SHARD_PATHW, directory.path);
    selection = directory.count ? 0 : -1;

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    InitCommonControls();
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW cls = {
        .style = CS_DBLCLKS, .lpfnWndProc = window_proc, .hInstance = instance,
        .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)),
        .hbrBackground = GetSysColorBrush(COLOR_WINDOW), .lpszClassName = L"NovaFileExplorer",
    };
    if (!RegisterClassW(&cls)) return 1;
    UINT system_dpi = GetDpiForSystem();
    if (system_dpi) dpi = system_dpi;
    RECT frame = {0, 0, px(980), px(620)};
    AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    MONITORINFO monitor = {.cbSize = sizeof(monitor)};
    if (GetMonitorInfoW(MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY), &monitor)) {
        int width = monitor.rcWork.right - monitor.rcWork.left - px(16);
        int height = monitor.rcWork.bottom - monitor.rcWork.top - px(16);
        if (width > 0 && frame.right - frame.left > width) frame.right = frame.left + width;
        if (height > 0 && frame.bottom - frame.top > height) frame.bottom = frame.top + height;
    }
    HWND w = CreateWindowExW(0, cls.lpszClassName, L"File Explorer", WS_OVERLAPPEDWINDOW,
                            CW_USEDEFAULT, CW_USEDEFAULT, frame.right-frame.left, frame.bottom-frame.top,
                            NULL, NULL, instance, NULL);
    if (!w) return 1;
    select_file_row(selection);
    ShowWindow(w, SW_SHOW);
    UpdateWindow(w);
    MSG msg;
    BOOL result;
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (font) DeleteObject(font);
    ExplorerPreviewShutdown(&preview);
    ExplorerFreeDirectory(&directory);
    return result < 0;
}
