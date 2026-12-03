/* File Explorer is a Win32 application with a process-owned directory model. */
#include <windows.h>
#include <objbase.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <string.h>
#include <wchar.h>
#include <shellapi.h>
#include <commctrl.h>
#include <commdlg.h>
#include <propsys.h>
#include <propkey.h>
#include <shobjidl.h>
#include <nova_uxtheme.h>
#include <nova_control_theme.h>

#include "fileexplorer/directory.h"
#include "fileexplorer/icons.h"
#include "fileexplorer/preview.h"
#include "fileexplorer/tabs.h"
#include "fileexplorer/status.h"
#include "fileexplorer/breadcrumb.h"
#include "fileexplorer/sort.h"
#include "fileexplorer/home.h"
#include "fileexplorer/search.h"
#include "fileexplorer/drop.h"

#define SHELL32_RECYCLE_ID_CAP 40
HRESULT WINAPI Shell32RecycleQuery(LPCWSTR volume_root, BOOL all_volumes, UINT index,
                                   WCHAR entry_id[SHELL32_RECYCLE_ID_CAP],
                                   WCHAR display_name[MAX_PATH], WCHAR original_path[MAX_PATH],
                                   ULONGLONG *bytes, DWORD *attributes);
HRESULT WINAPI Shell32RecycleRestore(LPCWSTR entry_id, LPCWSTR destination_override);
HRESULT WINAPI Shell32RecyclePayloadPath(LPCWSTR entry_id, WCHAR path[MAX_PATH]);

LPWSTR *WINAPI CommandLineToArgvW(LPCWSTR, int *);
HRESULT WINAPI SHParseDisplayName(LPCWSTR, void *, void **, DWORD, DWORD *);
HRESULT WINAPI SHBindToParent(const void *, REFIID, void **, const void **);
HRESULT WINAPI SHGetDesktopFolder(void **);

typedef struct ExplorerShellFolder { const void **lpVtbl; } ExplorerShellFolder;
typedef HRESULT (STDMETHODCALLTYPE *ExplorerGetUIObjectOf)(ExplorerShellFolder *, HWND, UINT,
    const void **, REFIID, UINT *, void **);
typedef HRESULT (STDMETHODCALLTYPE *ExplorerBindToObject)(ExplorerShellFolder *, const void *,
    void *, REFIID, void **);
typedef HRESULT (STDMETHODCALLTYPE *ExplorerCreateViewObject)(ExplorerShellFolder *, HWND,
    REFIID, void **);
static const GUID IID_EXPLORER_SHELL_FOLDER = {0x000214e6, 0x0000, 0x0000,
    {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

#define EXPLORER_OPTIONS_CLASS L"LuceExplorerOptions"
#define EXPLORER_OPTIONS_KEY L"Software\\NovaOS\\FileExplorer"
#define EXPLORER_TABS_HEIGHT 37
#define EXPLORER_NAVIGATION_HEIGHT 44
#define EXPLORER_COMMAND_HEIGHT 37
#define EXPLORER_TABS_TOP_GAP 15
#define EXPLORER_TABS_NAV_GAP 5
#define EXPLORER_NAV_COMMAND_GAP 15
#define EXPLORER_PREVIEW_MIN_HEIGHT 540
#define EXPLORER_SELECTION_LIMIT 512u
#define EXPLORER_DIRECTORY_POLL_TIMER 0x4558u
#define EXPLORER_DIRECTORY_POLL_INTERVAL_MS 2000u
static HWND options_edit;
static BOOL options_saved;
static WCHAR options_value[128];
static WINDOWPLACEMENT saved_fullscreen_placement;
static BOOL fullscreen_maximized;

static ExplorerDirectory directory;
static HANDLE directory_change_notification = INVALID_HANDLE_VALUE;
static WCHAR directory_watch_path[MAX_PATH];
static ExplorerTabs *tabs;
static BOOL tabs_initializing;
static ExplorerBreadcrumb *breadcrumb;
static ExplorerStatusBar status_bar;
static ExplorerHome recent_items;
static ExplorerSearch search_results;
typedef struct ExplorerRecycleEntry {
    WCHAR id[SHELL32_RECYCLE_ID_CAP];
    WCHAR name[MAX_PATH];
    WCHAR original_path[MAX_PATH];
    ULONGLONG bytes;
    DWORD attributes;
} ExplorerRecycleEntry;
static ExplorerRecycleEntry *recycle_entries;
static SIZE_T recycle_count;
static BOOL recycle_view;
typedef struct ExplorerSearchJob {
    HWND window;
    volatile BOOL cancel;
    WCHAR root[MAX_PATH];
    WCHAR active_root[MAX_PATH];
    WCHAR query[MAX_PATH];
    BOOL include_hidden;
    SIZE_T posted_count;
    BOOL result_limit_reached;
    ExplorerSearch result;
    HANDLE thread;
    UINT_PTR generation;
    BOOL succeeded;
    volatile LONG completion_post_failed;
} ExplorerSearchJob;
static ExplorerSearchJob *active_search;
static UINT_PTR next_search_generation;
typedef struct ExplorerDirectoryJob {
    HWND window;
    volatile LONG cancel;
    WCHAR path[MAX_PATH];
    ExplorerDirectory result;
    HANDLE thread;
    BOOL succeeded;
    unsigned long view_generation;
    WCHAR selected[MAX_PATH];
    BOOL navigation;
    BOOL remember_navigation;
    BOOL history_navigation;
    ULONGLONG history_token;
    BOOL selection_navigation;
    ULONGLONG selection_token;
    BOOL from_address_edit;
    WCHAR attempted_address[MAX_PATH];
    volatile LONG completion_post_failed;
    struct ExplorerDirectoryJob *next;
} ExplorerDirectoryJob;
static ExplorerDirectoryJob *active_directory_job;
static ExplorerDirectoryJob *directory_jobs;
static BOOL pending_directory_refresh;
#define EXPLORER_HISTORY_QUEUE_LIMIT 32
static BOOL pending_history_directions[EXPLORER_HISTORY_QUEUE_LIMIT];
static SIZE_T pending_history_count;
static unsigned long directory_view_generation;

static void register_directory_job(ExplorerDirectoryJob *job)
{
    if (!job) return;
    job->next = directory_jobs;
    directory_jobs = job;
}

static void unregister_directory_job(ExplorerDirectoryJob *job)
{
    ExplorerDirectoryJob **link = &directory_jobs;
    while (*link && *link != job) link = &(*link)->next;
    if (*link == job) *link = job->next;
    job->next = NULL;
}

static WCHAR pending_search_root[MAX_PATH];
static WCHAR pending_search_query[MAX_PATH];
static WCHAR last_search_root[MAX_PATH];
static BOOL pending_search;
static HWND command_bar;
static HWND command_end_bar;
static HIMAGELIST command_end_images;
static HWND command_band;
static HBRUSH command_band_brush;
static HBRUSH content_surface_brush;
static HWND navigation_bar;
static HIMAGELIST command_images;
static HWND address_bar;
static BOOL address_edit_mode;
static BOOL shell_operation_cancelled;
static HWND navigation_background;
static HWND navigation_quick_heading;
static HWND navigation_network_heading;
static HWND navigation_separator;
static HWND navigation_tree;
static HWND navigation_system_tree;
static HWND file_list;
static HWND owner_data_file_list;
static HWND materialized_file_list;
static ExplorerDropTarget *file_drop_target;
static HWND preview_heading;
static HWND preview_bitmap;
static HWND preview_icon;
static HWND preview_name;
static HWND preview_type;
static HWND preview_size;
static HWND preview_dimensions;
static HWND preview_path;
static HWND preview_modified;
static HWND preview_attributes;
static HWND preview_prompt;
static HWND preview_open_button;
static HWND preview_copy_button;
static HIMAGELIST navigation_images;
static HWND view_switch_bar;
static SIZE view_switch_size;
static HIMAGELIST view_switch_images;
static HICON explorer_icon_big;
static HICON explorer_icon_small;
static HWND search_bar;
static HWND search_icon_window;
static HICON search_icon;
static HBRUSH field_brush;
static HIMAGELIST file_images;
static HIMAGELIST file_large_images;
static int selection = -1;
static ExplorerSortMode sort_mode = EXPLORER_SORT_NAME;
static BOOL sort_descending;
static BOOL home_view;
static BOOL search_view;
static BOOL show_hidden;
static BOOL show_details;
static BOOL column_details = TRUE;
static BOOL home_sort_override;
static int list_style = LVS_REPORT;
static int icon_size = 16;
static BOOL tile_view;
static WCHAR startup_tab_path[MAX_PATH];

#define EXPLORER_HOME_PATH L"::{HOME}"
#define EXPLORER_RECYCLE_PATH L"::{645FF040-5081-101B-9F08-00AA002F954E}"
static ExplorerPreview preview;
static int preview_selection = -1;
static UINT dpi = 96;
static HFONT font;
static HFONT navigation_font;
static HFONT navigation_heading_font;
static BOOL fonts(HWND w);
static bool navigate(HWND w, const WCHAR *path, bool remember);
static BOOL begin_directory_navigation(HWND w, const WCHAR *path, BOOL remember);
static BOOL begin_history_navigation(HWND w, BOOL forward);
static BOOL breadcrumb_navigate(void *context, LPCWSTR path);
static bool selected_path_at(int row, WCHAR path[MAX_PATH]);
static void set_status(const char *text);
static void refresh_system_surface_colors(HWND owner);

static void update_directory_change_notification(void)
{
    BOOL watchable = !home_view && !search_view && !recycle_view && directory.path[0];
    if (watchable && directory_change_notification != INVALID_HANDLE_VALUE &&
        CompareStringOrdinal(directory_watch_path, -1, directory.path, -1, TRUE) == CSTR_EQUAL)
        return;
    if (directory_change_notification != INVALID_HANDLE_VALUE) {
        FindCloseChangeNotification(directory_change_notification);
        directory_change_notification = INVALID_HANDLE_VALUE;
    }
    directory_watch_path[0] = 0;
    if (!watchable) return;
    directory_change_notification = FindFirstChangeNotificationW(
        directory.path, FALSE,
        FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
        FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_LAST_WRITE);
    if (directory_change_notification != INVALID_HANDLE_VALUE)
        wcscpy(directory_watch_path, directory.path);
}

static BOOL drop_destination(void *context, POINTL point, WCHAR path[MAX_PATH])
{
    HWND owner = (HWND)context;
    if (!IsWindow(owner) || home_view || search_view || recycle_view || !directory.path[0]) return FALSE;
    POINT local = {.x = point.x, .y = point.y};
    if (ScreenToClient(file_list, &local)) {
        LVHITTESTINFO hit = {.pt = local};
        int row = (int)SendMessageW(file_list, LVM_HITTEST, 0, (LPARAM)&hit);
        WCHAR candidate[MAX_PATH];
        if (row >= 0 && selected_path_at(row, candidate)) {
            DWORD attributes = home_view ? recent_items.entries[row].attributes :
                               search_view ? search_results.results[row].entry.attributes :
                                             directory.entries[row].attributes;
            if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
                DWORD actual = GetFileAttributesW(candidate);
                if (actual != INVALID_FILE_ATTRIBUTES && (actual & FILE_ATTRIBUTE_DIRECTORY))
                    return lstrcpynW(path, candidate, MAX_PATH) != NULL;
            }
        }
    }
    return lstrcpynW(path, directory.path, MAX_PATH) != NULL;
}

static void drop_completed(void *context, BOOL succeeded, UINT item_count, DWORD error)
{
    HWND owner = (HWND)context;
    if (!IsWindow(owner)) return;
    if (!succeeded) {
        char message[96];
        snprintf(message, sizeof(message), "Could not drop files (error %lu)",
                 (unsigned long)error);
        set_status(message);
        return;
    }
    navigate(owner, directory.path, false);
    char message[96];
    snprintf(message, sizeof(message), "Dropped %u item%s", item_count,
             item_count == 1 ? "" : "s");
    set_status(message);
}

static int px(int value) { return MulDiv(value, dpi, 96); }
static int logical(int value) { return MulDiv(value, 96, dpi); }
static RECT client(HWND window)
{
    RECT rect = {0};
    GetClientRect(window, &rect);
    return rect;
}

static bool selected_path(WCHAR path[MAX_PATH]);
static BOOL collect_selected_paths(WCHAR (**paths)[MAX_PATH], UINT *count);
static int focused_or_selected_row(void);
static void populate_file_list(void);
static void populate_home_list(void);
static void populate_recycle_list(void);
static void sync_navigation_selection(void);
static void layout_file_list(HWND w);
static void layout_preview_panel(HWND w);
static void scale_file_list_columns(void);
static void update_preview_panel(HWND w);
static void update_command_bar(void);
static void refresh_directory(HWND w);
static void cancel_directory_refresh(void);
static void size_text(WCHAR *text, int capacity, ULONGLONG bytes);
static BOOL show_home(HWND w);
static BOOL show_recycle_bin(HWND w);
static void restore_selected_recycle_items(HWND w);
static void empty_recycle_bin(HWND w, BOOL confirm);
static void start_search(HWND w);
static void cancel_search(HWND w);
static void populate_search_list(void);
static void create_item(HWND w, bool folder);
static void import_file(HWND w);
static void run_options_dialog(HWND owner);
static int compare_search_result(const ExplorerSearchResult *left,
                                 const ExplorerSearchResult *right,
                                 ExplorerSortMode mode, BOOL descending);
static int compare_recent_result(const ExplorerRecentEntry *left,
                                 const ExplorerRecentEntry *right,
                                 ExplorerSortMode mode, BOOL descending);
static SIZE_T active_item_count(void)
{
    return search_view ? search_results.count : recycle_view ? recycle_count :
           home_view ? recent_items.count : directory.count;
}

static BOOL file_list_uses_owner_data(void)
{
    return file_list && (GetWindowLongPtrW(file_list, GWL_STYLE) & LVS_OWNERDATA);
}

static BOOL set_file_list_item_count(SIZE_T count, BOOL reset_selection)
{
    if (!file_list) return FALSE;
    if (!file_list_uses_owner_data()) {
        if (reset_selection) SendMessageW(file_list, LVM_DELETEALLITEMS, 0, 0);
        return TRUE;
    }
    if (reset_selection) {
        /* Dropping the owner-data count to zero also clears its per-row
         * selection state before a new model is attached. */
        SendMessageW(file_list, LVM_SETITEMCOUNT, 0, 0);
    }
    int rows = count > INT_MAX ? INT_MAX : (int)count;
    return SendMessageW(file_list, LVM_SETITEMCOUNT, rows, 0) != FALSE;
}

enum { OPTIONS_EDIT_ID = 1, OPTIONS_OK_ID = 2, OPTIONS_CANCEL_ID = 3 };

static LRESULT CALLBACK options_dialog_proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    switch (message) {
    case WM_CREATE: {
        CreateWindowExW(0, L"STATIC", L"Display name", WS_CHILD | WS_VISIBLE,
                        16, 16, 100, 22, window, NULL, GetModuleHandleW(NULL), NULL);
        options_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", options_value,
                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                        16, 42, 300, 26, window, (HMENU)(INT_PTR)OPTIONS_EDIT_ID,
                        GetModuleHandleW(NULL), NULL);
        CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                        160, 88, 74, 28, window, (HMENU)(INT_PTR)OPTIONS_OK_ID,
                        GetModuleHandleW(NULL), NULL);
        CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                        242, 88, 74, 28, window, (HMENU)(INT_PTR)OPTIONS_CANCEL_ID,
                        GetModuleHandleW(NULL), NULL);
        SetFocus(options_edit);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == OPTIONS_OK_ID) {
            GetWindowTextW(options_edit, options_value, ARRAYSIZE(options_value));
            HKEY key = NULL;
            LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, EXPLORER_OPTIONS_KEY, 0, NULL, 0,
                                              KEY_SET_VALUE, NULL, &key, NULL);
            if (status == ERROR_SUCCESS) {
                status = RegSetValueExW(key, L"DisplayName", 0, REG_SZ,
                    (const BYTE *)options_value,
                    ((DWORD)lstrlenW(options_value) + 1) * sizeof(WCHAR));
                RegCloseKey(key);
            }
            if (status != ERROR_SUCCESS) {
                MessageBoxW(window, L"Could not save the display name.", L"Options", MB_OK | MB_ICONERROR);
                return 0;
            }
            options_saved = TRUE;
            DestroyWindow(window);
            return 0;
        }
        if (LOWORD(wp) == OPTIONS_CANCEL_ID) { DestroyWindow(window); return 0; }
        break;
    case WM_CLOSE: DestroyWindow(window); return 0;
    case WM_DESTROY: options_edit = NULL; return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

static void run_options_dialog(HWND owner)
{
    options_value[0] = 0;
    DWORD size = sizeof(options_value), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, EXPLORER_OPTIONS_KEY, L"DisplayName",
                     RRF_RT_REG_SZ, &type, options_value, &size) != ERROR_SUCCESS ||
        !options_value[0]) lstrcpynW(options_value, L"Utente", ARRAYSIZE(options_value));
    WNDCLASSW cls = {0};
    cls.lpfnWndProc = options_dialog_proc;
    cls.hInstance = GetModuleHandleW(NULL);
    cls.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512));
    cls.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    cls.lpszClassName = EXPLORER_OPTIONS_CLASS;
    RegisterClassW(&cls);
    RECT owner_rect = {0};
    GetWindowRect(owner, &owner_rect);
    int x = owner_rect.left + (owner_rect.right - owner_rect.left - 340) / 2;
    int y = owner_rect.top + (owner_rect.bottom - owner_rect.top - 160) / 2;
    options_saved = FALSE;
    HWND dialog = CreateWindowExW(WS_EX_DLGMODALFRAME, EXPLORER_OPTIONS_CLASS, L"Options",
        WS_CAPTION | WS_SYSMENU | WS_POPUP | WS_VISIBLE, x, y, 340, 160, owner, NULL,
        GetModuleHandleW(NULL), NULL);
    if (!dialog) return;
    EnableWindow(owner, FALSE);
    MSG msg;
    while (IsWindow(dialog) && GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(dialog, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
    if (options_saved) set_status("Display name saved");
}

typedef struct ExplorerPropertiesDialog {
    WCHAR name[MAX_PATH];
    WCHAR type[96];
    WCHAR path[MAX_PATH];
    WCHAR size[96];
    WCHAR modified[96];
    WCHAR attributes[96];
} ExplorerPropertiesDialog;

static WORD *properties_dialog_word(WORD *cursor, WORD value)
{
    *cursor++ = value;
    return cursor;
}

static WORD *properties_dialog_text(WORD *cursor, LPCWSTR value)
{
    while (*value) *cursor++ = *value++;
    *cursor++ = 0;
    return cursor;
}

static HWND properties_dialog_label(HWND dialog, int y, LPCWSTR label)
{
    HWND control = CreateWindowExW(0, L"STATIC", label, WS_CHILD | WS_VISIBLE | SS_LEFT,
                                   12, y, 500, 20, dialog, NULL,
                                   GetModuleHandleW(NULL), NULL);
    if (control && font) SendMessageW(control, WM_SETFONT, (WPARAM)font, TRUE);
    return control;
}

static INT_PTR CALLBACK properties_dialog_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp)
{
    ExplorerPropertiesDialog *properties = (ExplorerPropertiesDialog *)GetWindowLongPtrW(
        dialog, DWLP_USER);
    if (message == WM_INITDIALOG) {
        properties = (ExplorerPropertiesDialog *)lp;
        SetWindowLongPtrW(dialog, DWLP_USER, (LONG_PTR)properties);
        SetWindowTextW(dialog, L"Properties");
        WCHAR line[MAX_PATH + 112];
        swprintf(line, ARRAYSIZE(line), L"Name: %ls", properties->name);
        properties_dialog_label(dialog, 12, line);
        swprintf(line, ARRAYSIZE(line), L"Type: %ls", properties->type);
        properties_dialog_label(dialog, 38, line);
        swprintf(line, ARRAYSIZE(line), L"Location: %ls", properties->path);
        properties_dialog_label(dialog, 64, line);
        swprintf(line, ARRAYSIZE(line), L"Size: %ls", properties->size);
        properties_dialog_label(dialog, 90, line);
        swprintf(line, ARRAYSIZE(line), L"Date modified: %ls", properties->modified);
        properties_dialog_label(dialog, 116, line);
        swprintf(line, ARRAYSIZE(line), L"Attributes: %ls", properties->attributes);
        properties_dialog_label(dialog, 142, line);
        HWND ok = CreateWindowExW(0, L"BUTTON", L"OK",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                  432, 178, 72, 26, dialog, (HMENU)(INT_PTR)IDOK,
                                  GetModuleHandleW(NULL), NULL);
        if (ok && font) SendMessageW(ok, WM_SETFONT, (WPARAM)font, TRUE);
        if (ok) SetFocus(ok);
        return FALSE;
    }
    if (message == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
        EndDialog(dialog, LOWORD(wp));
        return TRUE;
    }
    if (message == WM_CLOSE) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

static void properties_get_text(IPropertyStore *store, REFPROPERTYKEY key,
                                WCHAR *output, UINT capacity)
{
    PROPVARIANT value = {0};
    output[0] = 0;
    if (SUCCEEDED(store->lpVtbl->GetValue(store, key, &value))) {
        PropVariantToString(&value, output, capacity);
        PropVariantClear(&value);
    }
}

static void show_properties_dialog(HWND owner)
{
    ExplorerPropertiesDialog properties = {0};
    if (!selected_path(properties.path)) {
        set_status("Select an item to view its properties");
        return;
    }
    IPropertyStore *store = NULL;
    if (FAILED(SHGetPropertyStoreFromParsingName(properties.path, NULL, GPS_DEFAULT,
                                                  &IID_IPropertyStore, (void **)&store)) || !store) {
        set_status("Could not read item properties");
        return;
    }
    properties_get_text(store, &PKEY_ItemNameDisplay, properties.name, ARRAYSIZE(properties.name));
    properties_get_text(store, &PKEY_ItemTypeText, properties.type, ARRAYSIZE(properties.type));
    properties_get_text(store, &PKEY_Size, properties.size, ARRAYSIZE(properties.size));
    properties_get_text(store, &PKEY_DateModified, properties.modified, ARRAYSIZE(properties.modified));
    properties_get_text(store, &PKEY_Attributes, properties.attributes,
                        ARRAYSIZE(properties.attributes));
    store->lpVtbl->Release(store);
    if (!properties.name[0]) {
        LPCWSTR leaf = wcsrchr(properties.path, L'\\');
        lstrcpynW(properties.name, leaf ? leaf + 1 : properties.path, ARRAYSIZE(properties.name));
    }
    if (!properties.type[0]) lstrcpynW(properties.type, L"File", ARRAYSIZE(properties.type));
    if (!properties.size[0]) lstrcpynW(properties.size, L"Not available", ARRAYSIZE(properties.size));
    if (!properties.modified[0])
        lstrcpynW(properties.modified, L"Not available", ARRAYSIZE(properties.modified));
    if (!properties.attributes[0])
        lstrcpynW(properties.attributes, L"Not available", ARRAYSIZE(properties.attributes));

    union { DWORD align; BYTE bytes[128]; } storage;
    BYTE *cursor = storage.bytes;
    DLGTEMPLATE header = {WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME |
                              DS_SETFONT | DS_CENTER,
                          0, 0, 10, 10, 340, 220};
    memcpy(cursor, &header, sizeof(header));
    cursor += sizeof(header);
    WORD *text = (WORD *)cursor;
    text = properties_dialog_word(text, 0); /* menu */
    text = properties_dialog_word(text, 0); /* default dialog class */
    text = properties_dialog_text(text, L"Properties");
    text = properties_dialog_word(text, 9); /* font size */
    properties_dialog_text(text, L"Segoe UI");
    DialogBoxIndirectParamW(GetModuleHandleW(NULL), (LPCDLGTEMPLATEW)storage.bytes,
                            owner, properties_dialog_proc, (LPARAM)&properties);
}

static BOOL show_recycle_shell_menu(HWND owner, BOOL root)
{
    UINT count = 0;
    BOOL attempted = FALSE, prepared = FALSE, shown = FALSE;
    HRESULT invoke_result = E_FAIL;
    ExplorerShellFolder *folder = NULL;
    IContextMenu *context = NULL;
    HMENU menu = NULL;
    int rows[EXPLORER_SELECTION_LIMIT];
    if (!root) {
        int row = -1;
        while ((row = (int)SendMessageW(file_list, LVM_GETNEXTITEM, (WPARAM)row,
                                        LVNI_SELECTED)) >= 0) {
            if ((SIZE_T)row >= recycle_count || count >= ARRAYSIZE(rows)) return FALSE;
            rows[count++] = row;
        }
        if (!count) return FALSE;
    }
    void **pidls = NULL;
    const void **last_items = NULL;
    if (count) {
        pidls = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, count * sizeof(*pidls));
        last_items = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, count * sizeof(*last_items));
        if (!pidls || !last_items) goto done;
        for (UINT i = 0; i < count; ++i) {
            WCHAR parsing_name[MAX_PATH];
            swprintf(parsing_name, ARRAYSIZE(parsing_name), L"%ls\\%ls",
                     EXPLORER_RECYCLE_PATH, recycle_entries[rows[i]].id);
            if (FAILED(SHParseDisplayName(parsing_name, NULL, &pidls[i], 0, NULL)) || !pidls[i])
                goto done;
        }
        for (UINT i = 1; i < count; ++i) {
            const BYTE *item = pidls[i];
            const BYTE *last = NULL;
            while (*(const WORD *)item) { last = item; item += *(const WORD *)item; }
            if (!last) goto done;
            last_items[i] = last;
        }
    } else {
        pidls = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*pidls));
        last_items = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*last_items));
        if (!pidls || !last_items || FAILED(SHParseDisplayName(EXPLORER_RECYCLE_PATH, NULL,
                                                                &pidls[0], 0, NULL)) || !pidls[0])
            goto done;
        const BYTE *item = pidls[0];
        const BYTE *last = NULL;
        while (*(const WORD *)item) { last = item; item += *(const WORD *)item; }
        if (!last) goto done;
        last_items[0] = last;
        count = 1;
    }
    prepared = SUCCEEDED(SHBindToParent(pidls[0], &IID_EXPLORER_SHELL_FOLDER,
                                         (void **)&folder, &last_items[0])) && folder;
    if (!prepared) goto menu_done;
    ExplorerGetUIObjectOf get_ui = (ExplorerGetUIObjectOf)folder->lpVtbl[10];
    if (FAILED(get_ui(folder, owner, count, last_items, &IID_IContextMenu, NULL,
                      (void **)&context)) || !context) goto menu_done;
    menu = CreatePopupMenu();
    if (!menu || FAILED(context->lpVtbl->QueryContextMenu(context, menu, 0, 1, 0x7fff,
                                                           CMF_NORMAL))) goto menu_done;
    shown = TRUE;
    POINT point;
    GetCursorPos(&point);
    UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                  point.x, point.y, 0, owner, NULL);
    BOOL confirmed = TRUE;
    if (command && root)
        confirmed = MessageBoxW(owner, L"Permanently delete all items in the Recycle Bin?",
                                L"Empty Recycle Bin", MB_YESNO | MB_ICONWARNING |
                                MB_DEFBUTTON2) == IDYES;
    if (command && confirmed) {
        attempted = TRUE;
        CMINVOKECOMMANDINFO invoke = {0};
        invoke.cbSize = sizeof(invoke);
        invoke.hwnd = owner;
        invoke.lpVerb = (LPCSTR)(UINT_PTR)(command - 1);
        invoke.nShow = SW_SHOWNORMAL;
        invoke_result = context->lpVtbl->InvokeCommand(context, &invoke);
    }
menu_done:
    if (menu) DestroyMenu(menu);
    if (context) context->lpVtbl->Release(context);
    if (folder) ((ULONG (STDMETHODCALLTYPE *)(ExplorerShellFolder *))folder->lpVtbl[2])(folder);
    if (attempted) {
        if (!show_recycle_bin(owner)) {
            set_status("Shell operation completed, but Recycle Bin could not be refreshed");
        } else if (FAILED(invoke_result)) {
            set_status(root ? "Could not empty Recycle Bin" :
                              "Some selected items could not be restored");
        } else {
            set_status(root ? "Recycle Bin emptied" : "Selected items restored");
        }
    }
done:
    if (pidls) {
        UINT pidl_count = count ? count : (root ? 1u : 0u);
        for (UINT i = 0; i < pidl_count; ++i) if (pidls[i]) LocalFree(pidls[i]);
        HeapFree(GetProcessHeap(), 0, pidls);
    }
    if (last_items) HeapFree(GetProcessHeap(), 0, last_items);
    return shown && prepared;
}

static void show_shell_context_menu(HWND owner)
{
    if (recycle_view) {
        if (!show_recycle_shell_menu(owner, FALSE)) set_status("Could not open Recycle Bin menu");
        return;
    }
    WCHAR (*paths)[MAX_PATH] = NULL;
    UINT count = 0;
    if (!collect_selected_paths(&paths, &count)) {
        set_status("No selected items for context menu");
        return;
    }
    void **pidls = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)count * sizeof(*pidls));
    const void **last_items = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                        (SIZE_T)count * sizeof(*last_items));
    if (!pidls || !last_items) goto done;
    WCHAR parent[MAX_PATH];
    lstrcpynW(parent, paths[0], ARRAYSIZE(parent));
    ExplorerParentPath(parent);
    for (UINT i = 0; i < count; ++i) {
        WCHAR item_parent[MAX_PATH];
        lstrcpynW(item_parent, paths[i], ARRAYSIZE(item_parent));
        ExplorerParentPath(item_parent);
        if (CompareStringOrdinal(parent, -1, item_parent, -1, TRUE) != CSTR_EQUAL) {
            set_status("Shell menu requires items from the same folder");
            goto done;
        }
        if (FAILED(SHParseDisplayName(paths[i], NULL, &pidls[i], 0, NULL)) || !pidls[i]) {
            set_status("Could not resolve selected item for context menu");
            goto done;
        }
    }
    for (UINT i = 1; i < count; ++i) {
        const BYTE *item = pidls[i];
        const BYTE *last = NULL;
        while (*(const WORD *)item) {
            last = item;
            item += *(const WORD *)item;
        }
        if (!last) goto done;
        last_items[i] = last;
    }
    ExplorerShellFolder *folder = NULL;
    if (FAILED(SHBindToParent(pidls[0], &IID_EXPLORER_SHELL_FOLDER,
                              (void **)&folder, &last_items[0])) || !folder) {
        set_status("Could not bind selected item context menu");
        goto done;
    }
    IContextMenu *context = NULL;
    ExplorerGetUIObjectOf get_ui = (ExplorerGetUIObjectOf)folder->lpVtbl[10];
    HRESULT hr = get_ui(folder, owner, count, last_items, &IID_IContextMenu,
                        NULL, (void **)&context);
    if (context) {
        HMENU menu = CreatePopupMenu();
        if (SUCCEEDED(hr) && menu && SUCCEEDED(context->lpVtbl->QueryContextMenu(
                context, menu, 0, 1, 0x7fff, CMF_NORMAL))) {
            POINT point;
            GetCursorPos(&point);
            UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                          point.x, point.y, 0, owner, NULL);
            if (command) {
                CMINVOKECOMMANDINFO invoke = {0};
                invoke.cbSize = sizeof(invoke);
                invoke.hwnd = owner;
                invoke.lpVerb = (LPCSTR)(UINT_PTR)(command - 1);
                invoke.nShow = SW_SHOWNORMAL;
                if (FAILED(context->lpVtbl->InvokeCommand(context, &invoke)))
                    set_status("Shell command failed");
            }
        } else set_status("Could not create selected item context menu");
        if (menu) DestroyMenu(menu);
        context->lpVtbl->Release(context);
    }
    ((ULONG (STDMETHODCALLTYPE *)(ExplorerShellFolder *))folder->lpVtbl[2])(folder);
done:
    if (pidls) {
        for (UINT i = 0; i < count; ++i) if (pidls[i]) LocalFree(pidls[i]);
        HeapFree(GetProcessHeap(), 0, pidls);
    }
    if (last_items) HeapFree(GetProcessHeap(), 0, last_items);
    if (paths) HeapFree(GetProcessHeap(), 0, paths);
}

static void show_shell_background_menu(HWND owner)
{
    if (recycle_view) {
        if (!show_recycle_shell_menu(owner, TRUE))
            set_status("Could not open Recycle Bin menu");
        return;
    }
    if (home_view || search_view) return;
    void *pidl = NULL;
    ExplorerShellFolder *desktop = NULL, *folder = NULL;
    IContextMenu *context = NULL;
    HMENU menu = NULL;
    if (FAILED(SHGetDesktopFolder((void **)&desktop)) || !desktop) {
        set_status("Could not open folder context menu");
        goto done;
    }
    static const GUID iid_folder = {0x000214e6, 0x0000, 0x0000,
        {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
    if (directory.path[0]) {
        if (FAILED(SHParseDisplayName(directory.path, NULL, &pidl, 0, NULL)) || !pidl) {
            set_status("Could not resolve current folder context menu");
            goto done;
        }
        ExplorerBindToObject bind = (ExplorerBindToObject)desktop->lpVtbl[5];
        if (FAILED(bind(desktop, pidl, NULL, &iid_folder, (void **)&folder)) || !folder) {
            set_status("Could not bind current folder context menu");
            goto done;
        }
    } else {
        folder = desktop;
        ((ULONG (STDMETHODCALLTYPE *)(ExplorerShellFolder *))desktop->lpVtbl[1])(desktop);
    }
    ExplorerCreateViewObject create_view = (ExplorerCreateViewObject)folder->lpVtbl[8];
    if (FAILED(create_view(folder, owner, &IID_IContextMenu, (void **)&context)) || !context) {
        set_status("Could not create current folder context menu");
        goto done;
    }
    menu = CreatePopupMenu();
    if (!menu || FAILED(context->lpVtbl->QueryContextMenu(context, menu, 0, 1, 0x7fff,
                                                           CMF_NORMAL))) {
        set_status("Could not build current folder context menu");
        goto done;
    }
    POINT point;
    GetCursorPos(&point);
    UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                  point.x, point.y, 0, owner, NULL);
    if (command) {
        CMINVOKECOMMANDINFO invoke = {0};
        invoke.cbSize = sizeof(invoke);
        invoke.hwnd = owner;
        invoke.lpVerb = (LPCSTR)(UINT_PTR)(command - 1);
        invoke.nShow = SW_SHOWNORMAL;
        if (SUCCEEDED(context->lpVtbl->InvokeCommand(context, &invoke)))
            refresh_directory(owner);
        else set_status("Shell command failed");
    }
done:
    if (menu) DestroyMenu(menu);
    if (context) context->lpVtbl->Release(context);
    if (folder) ((ULONG (STDMETHODCALLTYPE *)(ExplorerShellFolder *))folder->lpVtbl[2])(folder);
    if (desktop) ((ULONG (STDMETHODCALLTYPE *)(ExplorerShellFolder *))desktop->lpVtbl[2])(desktop);
    if (pidl) CoTaskMemFree(pidl);
}

static BOOL invoke_shell_verb(HWND owner, LPCWSTR verb)
{
    shell_operation_cancelled = FALSE;
    WCHAR (*paths)[MAX_PATH] = NULL;
    UINT count = 0;
    if (!verb || !collect_selected_paths(&paths, &count)) return FALSE;
    void **pidls = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)count * sizeof(*pidls));
    const void **last_items = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                        (SIZE_T)count * sizeof(*last_items));
    ExplorerShellFolder *folder = NULL;
    IContextMenu *context = NULL;
    HMENU menu = NULL;
    BOOL invoked = FALSE;
    if (!pidls || !last_items) goto done;
    WCHAR parent[MAX_PATH];
    lstrcpynW(parent, paths[0], ARRAYSIZE(parent));
    ExplorerParentPath(parent);
    BOOL same_parent = TRUE;
    for (UINT i = 0; i < count; ++i) {
        WCHAR item_parent[MAX_PATH];
        lstrcpynW(item_parent, paths[i], ARRAYSIZE(item_parent));
        ExplorerParentPath(item_parent);
        if (CompareStringOrdinal(parent, -1, item_parent, -1, TRUE) != CSTR_EQUAL)
            same_parent = FALSE;
    }
    if (!same_parent && CompareStringOrdinal(verb, -1, L"delete", -1, TRUE) == CSTR_EQUAL) {
        SIZE_T chars = 1;
        for (UINT i = 0; i < count; ++i) {
            SIZE_T length = wcslen(paths[i]);
            if (chars > SIZE_MAX - length - 1) goto done;
            chars += length + 1;
        }
        if (chars > SIZE_MAX / sizeof(WCHAR)) goto done;
        WCHAR *from = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, chars * sizeof(WCHAR));
        if (!from) goto done;
        WCHAR *cursor = from;
        for (UINT i = 0; i < count; ++i) {
            SIZE_T length = wcslen(paths[i]);
            memcpy(cursor, paths[i], (length + 1) * sizeof(WCHAR));
            cursor += length + 1;
        }
        const WCHAR *question = count == 1 ? L"Move this item to the Recycle Bin?" :
                                            L"Move all selected items to the Recycle Bin?";
        if (MessageBoxW(owner, question, L"Confirm delete",
                        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES) {
            SHFILEOPSTRUCTW operation = {.hwnd = owner, .wFunc = FO_DELETE,
                                         .pFrom = from,
                                         .fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION};
            invoked = SHFileOperationW(&operation) == 0 && !operation.fAnyOperationsAborted;
        } else {
            invoked = TRUE; /* Cancellation is a completed user choice. */
            shell_operation_cancelled = TRUE;
        }
        HeapFree(GetProcessHeap(), 0, from);
        goto done;
    }
    if (!same_parent) goto done;
    for (UINT i = 0; i < count; ++i) {
        if (FAILED(SHParseDisplayName(paths[i], NULL, &pidls[i], 0, NULL)) || !pidls[i])
            goto done;
    }
    for (UINT i = 1; i < count; ++i) {
        const BYTE *item = pidls[i];
        const BYTE *last = NULL;
        while (*(const WORD *)item) {
            last = item;
            item += *(const WORD *)item;
        }
        if (!last) goto done;
        last_items[i] = last;
    }
    if (FAILED(SHBindToParent(pidls[0], &IID_EXPLORER_SHELL_FOLDER,
                              (void **)&folder, &last_items[0])) || !folder)
        goto done;
    ExplorerGetUIObjectOf get_ui = (ExplorerGetUIObjectOf)folder->lpVtbl[10];
    if (FAILED(get_ui(folder, owner, count, last_items, &IID_IContextMenu, NULL,
                      (void **)&context)) || !context)
        goto done;
    menu = CreatePopupMenu();
    if (!menu || FAILED(context->lpVtbl->QueryContextMenu(context, menu, 0, 1, 0x7fff,
                                                           CMF_NORMAL)))
        goto done;
    CMINVOKECOMMANDINFOEX invoke = {.cbSize = sizeof(invoke),
                                    .fMask = CMIC_MASK_UNICODE,
                                    .hwnd = owner,
                                    .lpVerbW = verb,
                                    .nShow = SW_SHOWNORMAL};
    invoked = SUCCEEDED(context->lpVtbl->InvokeCommand(
        context, (LPCMINVOKECOMMANDINFO)&invoke));
done:
    if (menu) DestroyMenu(menu);
    if (context) context->lpVtbl->Release(context);
    if (folder) ((ULONG (STDMETHODCALLTYPE *)(ExplorerShellFolder *))folder->lpVtbl[2])(folder);
    if (pidls) {
        for (UINT i = 0; i < count; ++i) if (pidls[i]) LocalFree(pidls[i]);
        HeapFree(GetProcessHeap(), 0, pidls);
    }
    if (last_items) HeapFree(GetProcessHeap(), 0, last_items);
    if (paths) HeapFree(GetProcessHeap(), 0, paths);
    return invoked;
}

static int compare_recent_result(const ExplorerRecentEntry *left,
                                 const ExplorerRecentEntry *right,
                                 ExplorerSortMode mode, BOOL descending)
{
    BOOL left_directory = (left->attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    BOOL right_directory = (right->attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (left_directory != right_directory) return left_directory ? -1 : 1;
    int result = 0;
    switch (mode) {
    case EXPLORER_SORT_DATE_MODIFIED:
        result = CompareFileTime(&left->updated, &right->updated);
        break;
    case EXPLORER_SORT_TYPE: {
        LPCWSTR left_type = wcsrchr(left->path, L'.');
        LPCWSTR right_type = wcsrchr(right->path, L'.');
        result = CompareStringOrdinal(left_type ? left_type : L"", -1,
                                      right_type ? right_type : L"", -1, TRUE) - CSTR_EQUAL;
        break;
    }
    case EXPLORER_SORT_SIZE: {
        WIN32_FILE_ATTRIBUTE_DATA a = {0}, b = {0};
        GetFileAttributesExW(left->path, GetFileExInfoStandard, &a);
        GetFileAttributesExW(right->path, GetFileExInfoStandard, &b);
        ULONGLONG left_size = ((ULONGLONG)a.nFileSizeHigh << 32) | a.nFileSizeLow;
        ULONGLONG right_size = ((ULONGLONG)b.nFileSizeHigh << 32) | b.nFileSizeLow;
        result = left_size < right_size ? -1 : left_size > right_size ? 1 : 0;
        break;
    }
    case EXPLORER_SORT_NAME:
    default:
        result = CompareStringOrdinal(left->name, -1, right->name, -1, TRUE) - CSTR_EQUAL;
        break;
    }
    if (result && descending) result = -result;
    return result ? result :
        CompareStringOrdinal(left->name, -1, right->name, -1, TRUE) - CSTR_EQUAL;
}

enum {
    CMD_EXPLORER_BACK = 2001,
    CMD_EXPLORER_FORWARD,
    CMD_EXPLORER_UP,
    CMD_EXPLORER_REFRESH,
    CMD_EXPLORER_COPY,
    CMD_EXPLORER_PASTE,
    CMD_EXPLORER_NEW_FOLDER,
    CMD_EXPLORER_NEW_FILE,
    CMD_EXPLORER_IMPORT,
    CMD_EXPLORER_ADDRESS,
    CMD_EXPLORER_PREVIEW_OPEN,
    CMD_EXPLORER_PREVIEW_COPY,
    CMD_EXPLORER_RENAME = 2101,
    CMD_EXPLORER_DELETE,
    CMD_EXPLORER_CUT,
    CMD_EXPLORER_SORT = 2201,
    CMD_EXPLORER_VIEW,
    CMD_EXPLORER_SEARCH,
    CMD_EXPLORER_NEW_MENU,
    CMD_EXPLORER_MORE,
    CMD_EXPLORER_SORT_NAME = 2301,
    CMD_EXPLORER_SORT_DATE,
    CMD_EXPLORER_SORT_TYPE,
    CMD_EXPLORER_SORT_SIZE,
    CMD_EXPLORER_SORT_DESC,
    CMD_EXPLORER_VIEW_XLARGE,
    CMD_EXPLORER_VIEW_LARGE,
    CMD_EXPLORER_VIEW_MEDIUM,
    CMD_EXPLORER_VIEW_SMALL,
    CMD_EXPLORER_VIEW_LIST,
    CMD_EXPLORER_VIEW_DETAILS,
    CMD_EXPLORER_VIEW_PANE,
    CMD_EXPLORER_VIEW_HIDDEN,
    CMD_EXPLORER_VIEW_CONTENT,
    CMD_EXPLORER_SELECT_ALL = 2501,
    CMD_EXPLORER_OPEN_TERMINAL,
    CMD_EXPLORER_OPTIONS,
    CMD_EXPLORER_RECYCLE_RESTORE = 2510,
    CMD_EXPLORER_RECYCLE_EMPTY,
};

#define WM_EXPLORER_GOTO_ADDRESS (WM_APP + 17)
#define WM_EXPLORER_SEARCH_DONE (WM_APP + 18)
#define WM_EXPLORER_SEARCH_START (WM_APP + 19)
#define WM_EXPLORER_SEARCH_RESULT (WM_APP + 21)
#define WM_EXPLORER_DIRECTORY_DONE (WM_APP + 22)
#define WM_EXPLORER_EDIT_ADDRESS (WM_APP + 20)
#ifndef EM_SETCUEBANNER
#define EM_SETCUEBANNER 0x1501
#endif

static void update_command_bar(void)
{
    if (!command_bar) return;
    BOOL has_selection = SendMessageW(file_list, LVM_GETNEXTITEM, (WPARAM)-1,
                                      LVNI_SELECTED) >= 0;
    int next_selected = (int)SendMessageW(file_list, LVM_GETNEXTITEM,
                                          (WPARAM)-1, LVNI_SELECTED);
    int second_selected = next_selected >= 0 ? (int)SendMessageW(file_list, LVM_GETNEXTITEM,
                                      (WPARAM)next_selected, LVNI_SELECTED) : -1;
    WCHAR selected[MAX_PATH];
    BOOL has_selected_path = has_selection && selected_path(selected);
    SendMessageW(navigation_bar, TB_ENABLEBUTTON, CMD_EXPLORER_BACK,
                 MAKELONG(ExplorerTabsCanBack(tabs), 0));
    SendMessageW(navigation_bar, TB_ENABLEBUTTON, CMD_EXPLORER_FORWARD,
                 MAKELONG(ExplorerTabsCanForward(tabs), 0));
    SendMessageW(navigation_bar, TB_ENABLEBUTTON, CMD_EXPLORER_UP,
                 MAKELONG(recycle_view || (!home_view && !search_view && directory.path[0] &&
                          directory.path[1] == L':' && directory.path[3] != 0), 0));
    SendMessageW(navigation_bar, TB_ENABLEBUTTON, CMD_EXPLORER_REFRESH, MAKELONG(TRUE, 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_COPY,
                 MAKELONG(has_selected_path && !recycle_view, 0));
    BOOL filesystem_view = !home_view && !search_view && !recycle_view && directory.path[0];
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_CUT,
                 MAKELONG(has_selected_path && !recycle_view, 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_RENAME,
                 MAKELONG(has_selected_path && !recycle_view && second_selected < 0, 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_DELETE,
                 MAKELONG(has_selected_path && !recycle_view, 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_PASTE,
                 MAKELONG(filesystem_view &&
                          IsClipboardFormatAvailable(CF_HDROP), 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_NEW_FOLDER,
                 MAKELONG(filesystem_view, 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_NEW_FILE,
                 MAKELONG(filesystem_view, 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_IMPORT,
                 MAKELONG(filesystem_view, 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_NEW_MENU,
                 MAKELONG(filesystem_view, 0));
    SendMessageW(command_bar, TB_ENABLEBUTTON, CMD_EXPLORER_MORE, MAKELONG(TRUE, 0));
}

static UINT show_popup(HWND owner, HWND toolbar, int command)
{
    HMENU menu = CreatePopupMenu();
    if (!menu) return 0;
    UINT result = 0;
    if (command == CMD_EXPLORER_NEW_MENU) {
        AppendMenuW(menu, MF_STRING, CMD_EXPLORER_NEW_FOLDER, L"New folder");
        AppendMenuW(menu, MF_STRING, CMD_EXPLORER_NEW_FILE, L"New text document");
        AppendMenuW(menu, MF_STRING, CMD_EXPLORER_IMPORT, L"Import file…");
    } else if (command == CMD_EXPLORER_SORT) {
        AppendMenuW(menu, MF_STRING, CMD_EXPLORER_SORT_NAME, L"Name");
        if (!recycle_view)
            AppendMenuW(menu, MF_STRING, CMD_EXPLORER_SORT_DATE, L"Date modified");
        AppendMenuW(menu, MF_STRING, CMD_EXPLORER_SORT_TYPE, L"Type");
        AppendMenuW(menu, MF_STRING, CMD_EXPLORER_SORT_SIZE, L"Size");
        UINT current_sort = CMD_EXPLORER_SORT_NAME + sort_mode;
        if (recycle_view && sort_mode == EXPLORER_SORT_DATE_MODIFIED)
            current_sort = CMD_EXPLORER_SORT_NAME;
        CheckMenuRadioItem(menu, CMD_EXPLORER_SORT_NAME, CMD_EXPLORER_SORT_SIZE,
                           current_sort, MF_BYCOMMAND);
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(menu, MF_STRING | (sort_descending ? MF_CHECKED : 0),
                    CMD_EXPLORER_SORT_DESC, L"Reverse order");
    } else if (command == CMD_EXPLORER_MORE) {
        AppendMenuW(menu, MF_STRING, CMD_EXPLORER_SELECT_ALL, L"Select all");
        if (recycle_view) {
            AppendMenuW(menu, MF_STRING, CMD_EXPLORER_RECYCLE_RESTORE, L"Restore selected items");
            AppendMenuW(menu, MF_STRING, CMD_EXPLORER_RECYCLE_EMPTY, L"Empty Recycle Bin");
        } else {
            AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
            AppendMenuW(menu, MF_STRING, CMD_EXPLORER_OPEN_TERMINAL, L"Open Terminal");
            AppendMenuW(menu, MF_STRING, CMD_EXPLORER_OPTIONS, L"Options");
        }
    } else {
        AppendMenuW(menu, MF_STRING, CMD_EXPLORER_VIEW_XLARGE, L"Extra large icons");
        AppendMenuW(menu, MF_STRING, CMD_EXPLORER_VIEW_LARGE, L"Large icons");
        AppendMenuW(menu, MF_STRING, CMD_EXPLORER_VIEW_MEDIUM, L"Medium icons");
        AppendMenuW(menu, MF_STRING, CMD_EXPLORER_VIEW_SMALL, L"Small icons");
        AppendMenuW(menu, MF_STRING, CMD_EXPLORER_VIEW_LIST, L"List");
        AppendMenuW(menu, MF_STRING, CMD_EXPLORER_VIEW_DETAILS, L"Details");
        AppendMenuW(menu, MF_STRING, CMD_EXPLORER_VIEW_CONTENT, L"Content");
        UINT current = tile_view ? CMD_EXPLORER_VIEW_CONTENT :
                       list_style == LVS_REPORT ? CMD_EXPLORER_VIEW_DETAILS :
                       list_style == LVS_LIST ? CMD_EXPLORER_VIEW_LIST :
                       list_style == LVS_SMALLICON ? CMD_EXPLORER_VIEW_SMALL :
                       icon_size >= 64 ? CMD_EXPLORER_VIEW_XLARGE :
                       icon_size >= 48 ? CMD_EXPLORER_VIEW_LARGE :
                       icon_size >= 32 ? CMD_EXPLORER_VIEW_MEDIUM : CMD_EXPLORER_VIEW_SMALL;
        CheckMenuRadioItem(menu, CMD_EXPLORER_VIEW_XLARGE, CMD_EXPLORER_VIEW_CONTENT,
                           current, MF_BYCOMMAND);
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(menu, MF_STRING | (show_details ? MF_CHECKED : 0),
                    CMD_EXPLORER_VIEW_PANE, L"Details pane");
        AppendMenuW(menu, MF_STRING | (show_hidden ? MF_CHECKED : 0),
                    CMD_EXPLORER_VIEW_HIDDEN, L"Show hidden items");
    }
    POINT cursor;
    GetCursorPos(&cursor);
    result = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                            cursor.x, cursor.y, 0, owner, NULL);
    DestroyMenu(menu);
    (void)toolbar;
    return result;
}

static void apply_sort(HWND w, ExplorerSortMode mode, BOOL descending)
{
    sort_mode = mode;
    sort_descending = descending;
    if (recycle_view) {
        for (SIZE_T i = 1; i < recycle_count; ++i) {
            ExplorerRecycleEntry value = recycle_entries[i];
            SIZE_T j = i;
            while (j) {
                ExplorerRecycleEntry *left = &recycle_entries[j - 1];
                int order;
                if (mode == EXPLORER_SORT_SIZE)
                    order = left->bytes < value.bytes ? -1 : left->bytes > value.bytes ? 1 : 0;
                else if (mode == EXPLORER_SORT_TYPE) {
                    LPCWSTR a = wcsrchr(left->original_path, L'\\');
                    LPCWSTR b = wcsrchr(value.original_path, L'\\');
                    a = wcsrchr(a ? a + 1 : left->original_path, L'.');
                    b = wcsrchr(b ? b + 1 : value.original_path, L'.');
                    order = CompareStringOrdinal(a ? a : L"", -1, b ? b : L"", -1, TRUE) - CSTR_EQUAL;
                } else order = CompareStringOrdinal(left->name, -1, value.name, -1, TRUE) - CSTR_EQUAL;
                if (order && descending) order = -order;
                if (order <= 0) break;
                recycle_entries[j] = recycle_entries[j - 1];
                --j;
            }
            recycle_entries[j] = value;
        }
        selection = -1;
        populate_recycle_list();
        update_command_bar();
        return;
    }
    if (search_view) {
        WCHAR selected[MAX_PATH] = L"";
        if (!selected_path(selected)) selected[0] = 0;
        for (SIZE_T i = 1; i < search_results.count; ++i) {
            ExplorerSearchResult value = search_results.results[i];
            SIZE_T j = i;
            while (j && compare_search_result(&search_results.results[j - 1], &value,
                                               mode, descending) > 0) {
                search_results.results[j] = search_results.results[j - 1];
                --j;
            }
            search_results.results[j] = value;
        }
        selection = -1;
        if (selected[0]) for (SIZE_T i = 0; i < search_results.count; ++i)
            if (CompareStringOrdinal(selected, -1, search_results.results[i].path, -1, TRUE) == CSTR_EQUAL) {
                selection = (int)i;
                break;
            }
        populate_search_list();
        preview_selection = -1;
        update_preview_panel(w);
        update_command_bar();
        return;
    }
    if (home_view) {
        WCHAR selected[MAX_PATH] = L"";
        if (!selected_path(selected)) selected[0] = 0;
        home_sort_override = TRUE;
        if (show_home(w) && selected[0]) {
            selection = -1;
            for (SIZE_T i = 0; i < recent_items.count; ++i) {
                if (CompareStringOrdinal(selected, -1, recent_items.entries[i].path, -1,
                                         TRUE) == CSTR_EQUAL) {
                    selection = (int)i;
                    break;
                }
            }
            populate_home_list();
            preview_selection = -1;
            update_preview_panel(w);
            update_command_bar();
        }
        return;
    }
    WCHAR selected[MAX_PATH] = L"";
    if (!selected_path(selected)) selected[0] = 0;
    if (!ExplorerSortDirectory(&directory, sort_mode, sort_descending)) {
        set_status("Could not sort the folder items");
        return;
    }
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
    preview_selection = -1;
    update_preview_panel(w);
    update_command_bar();
}

static int compare_search_result(const ExplorerSearchResult *left,
                                 const ExplorerSearchResult *right,
                                 ExplorerSortMode mode, BOOL descending)
{
    BOOL left_directory = (left->entry.attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    BOOL right_directory = (right->entry.attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (left_directory != right_directory) return left_directory ? -1 : 1;
    int result = 0;
    switch (mode) {
    case EXPLORER_SORT_DATE_MODIFIED:
        result = CompareFileTime(&left->entry.last_write, &right->entry.last_write);
        break;
    case EXPLORER_SORT_TYPE: {
        LPCWSTR left_type = wcsrchr(left->path, L'.');
        LPCWSTR right_type = wcsrchr(right->path, L'.');
        result = CompareStringOrdinal(left_type ? left_type : L"", -1,
                                      right_type ? right_type : L"", -1, TRUE) - CSTR_EQUAL;
        break;
    }
    case EXPLORER_SORT_SIZE:
        result = left->entry.bytes < right->entry.bytes ? -1 :
                 left->entry.bytes > right->entry.bytes ? 1 : 0;
        break;
    case EXPLORER_SORT_NAME:
    default:
        result = CompareStringOrdinal(left->entry.name, -1, right->entry.name, -1, TRUE) - CSTR_EQUAL;
        break;
    }
    if (result && descending) result = -result;
    return result ? result :
        CompareStringOrdinal(left->entry.name, -1, right->entry.name, -1, TRUE) - CSTR_EQUAL;
}

typedef struct ExplorerListSelectionSnapshot {
    int *rows;
    SIZE_T count;
    int focused_row;
} ExplorerListSelectionSnapshot;

static ExplorerListSelectionSnapshot capture_list_selection(void)
{
    ExplorerListSelectionSnapshot snapshot = {.focused_row = -1};
    if (!file_list) return snapshot;
    snapshot.focused_row = (int)SendMessageW(file_list, LVM_GETNEXTITEM,
                                              (WPARAM)-1, LVNI_FOCUSED);
    int row = -1;
    while ((row = (int)SendMessageW(file_list, LVM_GETNEXTITEM,
                                   (WPARAM)row, LVNI_SELECTED)) >= 0) {
        if (snapshot.count >= SIZE_MAX / sizeof(*snapshot.rows)) break;
        int *rows = realloc(snapshot.rows, (snapshot.count + 1) * sizeof(*rows));
        if (!rows) break;
        snapshot.rows = rows;
        snapshot.rows[snapshot.count++] = row;
    }
    return snapshot;
}

static void restore_list_selection(const ExplorerListSelectionSnapshot *snapshot)
{
    if (!snapshot || !file_list || !snapshot->count) return;
    LVITEMW state = {.stateMask = LVIS_SELECTED | LVIS_FOCUSED, .state = 0};
    SendMessageW(file_list, LVM_SETITEMSTATE, (WPARAM)-1, (LPARAM)&state);
    SIZE_T count = active_item_count();
    for (SIZE_T i = 0; i < snapshot->count; ++i) {
        int row = snapshot->rows[i];
        if (row < 0 || (SIZE_T)row >= count) continue;
        state.state = LVIS_SELECTED |
            (row == snapshot->focused_row ? LVIS_FOCUSED : 0);
        SendMessageW(file_list, LVM_SETITEMSTATE, (WPARAM)row, (LPARAM)&state);
    }
    int focused = snapshot->focused_row;
    if (focused < 0 || (SIZE_T)focused >= count) focused = snapshot->rows[0];
    if (focused >= 0 && (SIZE_T)focused < count) {
        state.state = LVIS_SELECTED | LVIS_FOCUSED;
        SendMessageW(file_list, LVM_SETITEMSTATE, (WPARAM)focused, (LPARAM)&state);
        selection = focused;
        SendMessageW(file_list, LVM_ENSUREVISIBLE, (WPARAM)focused, FALSE);
    }
}

static void set_list_style(HWND w, int style, int size)
{
    if (!file_list) return;
    BOOL want_tile = style == LV_VIEW_TILE;
    BOOL switching_control = tile_view != want_tile;
    ExplorerListSelectionSnapshot selected = switching_control ? capture_list_selection() :
        (ExplorerListSelectionSnapshot){.focused_row = -1};
    if (switching_control) {
        /* LVS_OWNERDATA is fixed when a ListView is created. Tile view needs
         * per-item metadata, so keep it on a separate materialized control. */
        ExplorerDropDestroy(file_drop_target);
        file_drop_target = NULL;
        ShowWindow(file_list, SW_HIDE);
        file_list = want_tile ? materialized_file_list : owner_data_file_list;
        if (!file_list) {
            file_list = want_tile ? owner_data_file_list : materialized_file_list;
            ShowWindow(file_list, SW_SHOW);
            return;
        }
        ShowWindow(file_list, SW_SHOW);
        file_drop_target = ExplorerDropCreate(file_list, drop_destination, drop_completed, w);
    }
    tile_view = want_tile;
    list_style = tile_view ? LVS_ICON : style;
    icon_size = size;
    column_details = tile_view || style == LVS_REPORT;
    if (view_switch_bar) {
        SendMessageW(view_switch_bar, TB_CHECKBUTTON, CMD_EXPLORER_VIEW_LIST,
                     style == LVS_LIST || style == LVS_SMALLICON);
        SendMessageW(view_switch_bar, TB_CHECKBUTTON, CMD_EXPLORER_VIEW_DETAILS,
                     style == LVS_REPORT);
    }
    scale_file_list_columns();
    int view = tile_view ? LV_VIEW_TILE :
               style == LVS_REPORT ? LV_VIEW_DETAILS :
               style == LVS_LIST ? LV_VIEW_LIST :
               style == LVS_SMALLICON ? LV_VIEW_SMALLICON : LV_VIEW_ICON;
    SendMessageW(file_list, LVM_SETVIEW, view, 0);
    if (search_view) populate_search_list();
    else if (home_view) populate_home_list();
    else populate_file_list();
    if (switching_control) restore_list_selection(&selected);
    free(selected.rows);
    layout_file_list(w);
    update_preview_panel(w);
}

static void handle_popup_command(HWND w, UINT command)
{
    switch (command) {
    case CMD_EXPLORER_RECYCLE_RESTORE: restore_selected_recycle_items(w); break;
    case CMD_EXPLORER_RECYCLE_EMPTY: empty_recycle_bin(w, TRUE); break;
    case CMD_EXPLORER_NEW_FOLDER: create_item(w, TRUE); break;
    case CMD_EXPLORER_NEW_FILE: create_item(w, FALSE); break;
    case CMD_EXPLORER_IMPORT: import_file(w); break;
    case CMD_EXPLORER_SORT_NAME: apply_sort(w, EXPLORER_SORT_NAME, sort_descending); break;
    case CMD_EXPLORER_SORT_DATE: apply_sort(w, EXPLORER_SORT_DATE_MODIFIED, sort_descending); break;
    case CMD_EXPLORER_SORT_TYPE: apply_sort(w, EXPLORER_SORT_TYPE, sort_descending); break;
    case CMD_EXPLORER_SORT_SIZE: apply_sort(w, EXPLORER_SORT_SIZE, sort_descending); break;
    case CMD_EXPLORER_SORT_DESC: apply_sort(w, sort_mode, !sort_descending); break;
    case CMD_EXPLORER_VIEW_XLARGE: set_list_style(w, LVS_ICON, 64); break;
    case CMD_EXPLORER_VIEW_LARGE: set_list_style(w, LVS_ICON, 48); break;
    case CMD_EXPLORER_VIEW_MEDIUM: set_list_style(w, LVS_ICON, 32); break;
    case CMD_EXPLORER_VIEW_SMALL: set_list_style(w, LVS_SMALLICON, 16); break;
    case CMD_EXPLORER_VIEW_LIST: set_list_style(w, LVS_LIST, 16); break;
    case CMD_EXPLORER_VIEW_DETAILS: set_list_style(w, LVS_REPORT, 16); break;
    case CMD_EXPLORER_VIEW_CONTENT: set_list_style(w, LV_VIEW_TILE, 48); break;
    case CMD_EXPLORER_VIEW_PANE:
        show_details = !show_details;
        layout_file_list(w);
        layout_preview_panel(w);
        update_preview_panel(w);
        update_command_bar();
        break;
    case CMD_EXPLORER_VIEW_HIDDEN:
        show_hidden = !show_hidden;
        refresh_directory(w);
        break;
    case CMD_EXPLORER_SELECT_ALL: {
        LVITEMW state = {.state = LVIS_SELECTED, .stateMask = LVIS_SELECTED};
        SendMessageW(file_list, LVM_SETITEMSTATE, (WPARAM)-1, (LPARAM)&state);
        selection = focused_or_selected_row();
        update_command_bar();
        preview_selection = -1;
        update_preview_panel(w);
        break;
    }
    case CMD_EXPLORER_OPEN_TERMINAL: {
        SHELLEXECUTEINFOW open = {.cbSize = sizeof(open), .hwnd = w, .lpVerb = L"open",
                                  .lpFile = L"C:\\Windows\\System32\\terminal.exe",
                                  .nShow = SW_SHOWNORMAL};
        if (!ShellExecuteExW(&open)) set_status("Could not open Terminal");
        break;
    }
    case CMD_EXPLORER_OPTIONS:
        run_options_dialog(w);
        break;
    }
}
enum { NAV_HEADER = 0, NAV_HOME = 1, NAV_ONEDRIVE, NAV_FOLDER_BASE = 10,
       NAV_THIS_PC = 20, NAV_LOCAL_DISK, NAV_RECYCLE_BIN, NAV_NETWORK };
enum { QUICK_DESKTOP, QUICK_DOWNLOADS, QUICK_DOCUMENTS, QUICK_PICTURES, QUICK_MUSIC, QUICK_VIDEOS };
static const struct { const WCHAR *label; const WCHAR *path; } quick_places[] = {
    {L"Desktop", L"C:\\Desktop"}, {L"Downloads", L"C:\\Downloads"},
    {L"Documents", L"C:\\Documents"}, {L"Pictures", L"C:\\Pictures"},
    {L"Music", L"C:\\Music"}, {L"Videos", L"C:\\Videos"},
};
static WCHAR quick_paths[ARRAYSIZE(quick_places)][MAX_PATH];
typedef struct ExplorerNavigationItem {
    const WCHAR *label;
    LPARAM route;
    int icon;
} ExplorerNavigationItem;
static const ExplorerNavigationItem navigation_entries[] = {
    {L"Home", NAV_HOME, -1},
    {L"OneDrive", NAV_ONEDRIVE, -1},
    {L"Quick access", NAV_HEADER, -1},
    {L"Desktop", NAV_FOLDER_BASE + QUICK_DESKTOP, -2},
    {L"Downloads", NAV_FOLDER_BASE + QUICK_DOWNLOADS, SIID_NOVA_DOWNLOAD},
    {L"Documents", NAV_FOLDER_BASE + QUICK_DOCUMENTS, SIID_NOVA_DOCUMENT},
    {L"Pictures", NAV_FOLDER_BASE + QUICK_PICTURES, SIID_NOVA_PICTURE},
    {L"Music", NAV_FOLDER_BASE + QUICK_MUSIC, -2},
    {L"Videos", NAV_FOLDER_BASE + QUICK_VIDEOS, -2},
    {L"", NAV_HEADER, -1},
    {L"This PC", NAV_THIS_PC, SIID_DRIVEFIXED},
    {L"Local Disk (C:)", NAV_LOCAL_DISK, SIID_DRIVEFIXED},
    {L"Network", NAV_HEADER, -1},
    {L"Network", NAV_NETWORK, SIID_MYNETWORK},
};
static int navigation_image_indices[ARRAYSIZE(navigation_entries)];

#define CSIDL_DESKTOPDIRECTORY 0x0010
#define CSIDL_MYPICTURES 0x0027

static void resolve_quick_paths(void)
{
    for (unsigned i = 0; i < ARRAYSIZE(quick_places); ++i)
        lstrcpynW(quick_paths[i], quick_places[i].path, MAX_PATH);
    SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, quick_paths[0]);
    SHGetFolderPathW(NULL, CSIDL_PERSONAL, NULL, 0, quick_paths[2]);
    SHGetFolderPathW(NULL, CSIDL_MYPICTURES, NULL, 0, quick_paths[3]);
    SHGetFolderPathW(NULL, 0x000d, NULL, 0, quick_paths[QUICK_MUSIC]);
    SHGetFolderPathW(NULL, 0x000e, NULL, 0, quick_paths[QUICK_VIDEOS]);
}

static HTREEITEM navigation_items[ARRAYSIZE(navigation_entries)];
static bool updating_navigation_selection;

static COLORREF explorer_theme_color(HWND window, LPCWSTR classes, int part, int state,
                                     int property, COLORREF fallback)
{
    HANDLE theme = control_theme_open(window, classes);
    COLORREF color = control_theme_color(theme, part, state, property, fallback);
    control_theme_close(theme);
    return color;
}

static BOOL is_alt_up(UINT message, WPARAM key)
{
    return (message == WM_KEYDOWN || message == WM_SYSKEYDOWN) && key == VK_UP &&
           GetKeyState(VK_MENU) < 0;
}

static LRESULT CALLBACK navigation_keys(HWND h, UINT message, WPARAM wp, LPARAM lp,
                                         UINT_PTR subclass, DWORD_PTR parent)
{
    (void)subclass;
    if (is_alt_up(message, wp)) return SendMessageW((HWND)parent, message, wp, lp);
    if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN) {
        bool control = GetKeyState(VK_CONTROL) < 0;
        bool alt = GetKeyState(VK_MENU) < 0;
        if ((control && (wp == 'A' || wp == 'C' || wp == 'F' || wp == 'L' ||
                         wp == 'N' || wp == 'T' || wp == 'V' || wp == 'W' ||
                         wp == 'X' || wp == VK_TAB)) ||
            (alt && (wp == VK_LEFT || wp == VK_RIGHT || wp == VK_UP)) ||
            wp == VK_F5 || wp == VK_F11 || wp == VK_BACK)
            return SendMessageW((HWND)parent, message, wp, lp);
    }
    return DefSubclassProc(h, message, wp, lp);
}

static BOOL create_navigation_tree(HWND w)
{
    navigation_background = CreateWindowExW(0, L"STATIC", L"",
                                             WS_CHILD | WS_VISIBLE,
                                             0, 0, 0, 0, w, NULL,
                                             GetModuleHandleW(NULL), NULL);
    if (!navigation_background) return FALSE;
    navigation_tree = CreateWindowExW(0, WC_TREEVIEWW, NULL,
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_SHOWSELALWAYS |
                                          TVS_FULLROWSELECT | TVS_HASBUTTONS | TVS_LINESATROOT,
                                      0, 0, 0, 0, w, (HMENU)(INT_PTR)101,
                                      GetModuleHandleW(NULL), NULL);
    if (!navigation_tree) return FALSE;
    SetWindowSubclass(navigation_tree, navigation_keys, 4, (DWORD_PTR)w);
    navigation_system_tree = CreateWindowExW(0, WC_TREEVIEWW, NULL,
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_SHOWSELALWAYS |
                                          TVS_FULLROWSELECT | TVS_HASBUTTONS | TVS_LINESATROOT,
                                      0, 0, 0, 0, w, (HMENU)(INT_PTR)102,
                                      GetModuleHandleW(NULL), NULL);
    if (!navigation_system_tree) {
        DestroyWindow(navigation_tree);
        navigation_tree = NULL;
        return FALSE;
    }
    SetWindowSubclass(navigation_system_tree, navigation_keys, 5, (DWORD_PTR)w);
    SendMessageW(navigation_tree, TVM_SETINDENT, px(12), 0);
    SendMessageW(navigation_system_tree, TVM_SETINDENT, px(12), 0);
    for (unsigned i = 0; i < ARRAYSIZE(navigation_image_indices); ++i)
        navigation_image_indices[i] = -1;

    navigation_images = ImageList_Create(px(24), px(20), ILC_COLOR32 | ILC_MASK,
                                         ARRAYSIZE(navigation_entries), 1);
    if (navigation_images) {
        for (unsigned i = 0; i < ARRAYSIZE(navigation_entries); ++i) {
            const ExplorerNavigationItem *entry = &navigation_entries[i];
            HICON icon = NULL;
            if (entry->route == NAV_HOME) {
                icon = ExplorerFileIcon(EXPLORER_HOME_PATH, FILE_ATTRIBUTE_DIRECTORY, px(16));
            } else if (entry->route == NAV_ONEDRIVE) {
                icon = ExplorerFileIcon(L"::{ONEDRIVE}", FILE_ATTRIBUTE_DIRECTORY, px(16));
            } else if (entry->route == NAV_NETWORK) {
                icon = ExplorerFileIcon(L"::{ONEDRIVE}", FILE_ATTRIBUTE_DIRECTORY, px(16));
            } else if (entry->icon == -2) {
                unsigned folder = (unsigned)(entry->route - NAV_FOLDER_BASE);
                if (folder < ARRAYSIZE(quick_places)) {
                    DWORD attributes = GetFileAttributesW(quick_paths[folder]);
                    if (attributes != INVALID_FILE_ATTRIBUTES)
                        icon = ExplorerFileIcon(quick_paths[folder], attributes, px(16));
                }
            } else if (entry->icon >= 0) {
                SHSTOCKICONINFO stock = {.cbSize = sizeof(stock)};
                if (SUCCEEDED(SHGetStockIconInfo((SHSTOCKICONID)entry->icon,
                                                  SHGSI_ICON | SHGSI_SMALLICON, &stock)))
                    icon = stock.hIcon;
            }
            navigation_image_indices[i] = icon ? ImageList_AddIcon(navigation_images, icon) : -1;
            if (icon) DestroyIcon(icon);
        }
        TreeView_SetImageList(navigation_tree, navigation_images, TVSIL_NORMAL);
        TreeView_SetImageList(navigation_system_tree, navigation_images, TVSIL_NORMAL);
    }

    for (unsigned i = 0; i < ARRAYSIZE(navigation_entries); ++i) {
        /* The blank separator row used to consume a full TreeView row, which
         * pushed This PC and Network below the matching Explorer rail. */
        if (i == 9) continue;
        const ExplorerNavigationItem *entry = &navigation_entries[i];
        WCHAR label[64];
        wcscpy(label, entry->route == NAV_HEADER ? L"" : entry->label);
        HWND tree = i < 9 ? navigation_tree : navigation_system_tree;
        TVINSERTSTRUCTW insert;
        memset(&insert, 0, sizeof(insert));
        insert.hParent = TVI_ROOT;
        insert.hInsertAfter = TVI_LAST;
        insert.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
        insert.item.pszText = label;
        insert.item.lParam = entry->route;
        insert.item.iImage = navigation_image_indices[i];
        insert.item.iSelectedImage = navigation_image_indices[i];
        navigation_items[i] = (HTREEITEM)SendMessageW(tree, TVM_INSERTITEMW, 0,
                                                       (LPARAM)&insert);
        if (!navigation_items[i]) {
            if (navigation_system_tree) DestroyWindow(navigation_system_tree);
            navigation_system_tree = NULL;
            if (navigation_tree) DestroyWindow(navigation_tree);
            navigation_tree = NULL;
            if (navigation_images) ImageList_Destroy(navigation_images);
            navigation_images = NULL;
            memset(navigation_items, 0, sizeof(navigation_items));
            return FALSE;
        }
        if (entry->route == NAV_HEADER) {
            TVITEMW item = {.mask = TVIF_STATE, .hItem = navigation_items[i],
                            .stateMask = TVIS_BOLD, .state = TVIS_BOLD};
            SendMessageW(tree, TVM_SETITEMW, 0, (LPARAM)&item);
        }
    }
    SendMessageW(navigation_tree, TVM_SETITEMHEIGHT, px(52), 0);
    SendMessageW(navigation_system_tree, TVM_SETITEMHEIGHT, px(52), 0);
    /* Keep CLR_DEFAULT so TreeView can inherit the active theme's colors. */
    navigation_quick_heading = CreateWindowExW(0, L"STATIC", L"Quick access",
        WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE, 0, 0, 0, 0, w, NULL,
        GetModuleHandleW(NULL), NULL);
    navigation_network_heading = CreateWindowExW(0, L"STATIC", L"Network",
        WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE, 0, 0, 0, 0, w, NULL,
        GetModuleHandleW(NULL), NULL);
    navigation_separator = CreateWindowExW(0, L"STATIC", L"",
        WS_CHILD | WS_VISIBLE | SS_BLACKRECT, 0, 0, 0, 0, w, NULL,
        GetModuleHandleW(NULL), NULL);
    if (!navigation_quick_heading || !navigation_network_heading || !navigation_separator)
        return FALSE;
    sync_navigation_selection();
    return TRUE;
}

static void sync_navigation_selection(void)
{
    if (!navigation_tree || !navigation_system_tree) return;
    if (recycle_view) {
        updating_navigation_selection = TRUE;
        TreeView_SelectItem(navigation_tree, NULL);
        HTREEITEM item = NULL;
        for (unsigned i = 0; i < ARRAYSIZE(navigation_entries); ++i)
            if (navigation_entries[i].route == NAV_RECYCLE_BIN) {
                item = navigation_items[i];
                break;
            }
        TreeView_SelectItem(navigation_system_tree, item);
        updating_navigation_selection = FALSE;
        return;
    }
    if (home_view) {
        updating_navigation_selection = TRUE;
        TreeView_SelectItem(navigation_tree, navigation_items[0]);
        TreeView_SelectItem(navigation_system_tree, NULL);
        updating_navigation_selection = FALSE;
        return;
    }
    for (unsigned i = 0; i < ARRAYSIZE(navigation_entries); ++i) {
        const ExplorerNavigationItem *entry = &navigation_entries[i];
        LPCWSTR path = NULL;
        if (entry->route == NAV_THIS_PC) path = L"";
        else if (entry->route == NAV_LOCAL_DISK) path = L"C:\\";
        else if (entry->route == NAV_RECYCLE_BIN && recycle_view) path = EXPLORER_RECYCLE_PATH;
        else if (entry->route >= NAV_FOLDER_BASE && entry->route < NAV_FOLDER_BASE + ARRAYSIZE(quick_places))
            path = quick_paths[entry->route - NAV_FOLDER_BASE];
        if (navigation_items[i] && path &&
            CompareStringOrdinal(directory.path, -1, path, -1, TRUE) == CSTR_EQUAL) {
            updating_navigation_selection = TRUE;
        HWND tree = i < 9 ? navigation_tree : navigation_system_tree;
            TreeView_SelectItem(i < 9 ? navigation_system_tree : navigation_tree, NULL);
            TreeView_SelectItem(tree, navigation_items[i]);
            updating_navigation_selection = FALSE;
            return;
        }
    }
    updating_navigation_selection = TRUE;
    TreeView_SelectItem(navigation_tree, NULL);
    TreeView_SelectItem(navigation_system_tree, NULL);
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
    preview_heading = create_preview_static(w, L"Details", SS_LEFT | SS_NOPREFIX, 110);
    preview_bitmap = create_preview_static(w, L"", SS_BITMAP | SS_CENTERIMAGE, 111);
    preview_icon = create_preview_static(w, L"", SS_ICON | SS_CENTERIMAGE, 112);
    preview_name = create_preview_static(w, L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 113);
    preview_type = create_preview_static(w, L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 114);
    preview_size = create_preview_static(w, L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 115);
    preview_dimensions = create_preview_static(w, L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 116);
    preview_path = create_preview_static(w, L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 118);
    preview_modified = create_preview_static(w, L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 119);
    preview_attributes = create_preview_static(w, L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 120);
    preview_prompt = create_preview_static(w, L"Select a file to see its details.",
                                           SS_LEFT | SS_NOPREFIX, 117);
    preview_open_button = CreateWindowExW(0, L"BUTTON", L"Open", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                          0, 0, 0, 0, w, (HMENU)(INT_PTR)CMD_EXPLORER_PREVIEW_OPEN,
                                          GetModuleHandleW(NULL), NULL);
    preview_copy_button = CreateWindowExW(0, L"BUTTON", L"Copy path", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                          0, 0, 0, 0, w, (HMENU)(INT_PTR)CMD_EXPLORER_PREVIEW_COPY,
                                          GetModuleHandleW(NULL), NULL);
    if (!preview_heading || !preview_bitmap || !preview_icon || !preview_name || !preview_type ||
        !preview_size || !preview_dimensions || !preview_path || !preview_modified ||
        !preview_attributes || !preview_prompt || !preview_open_button ||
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
    BOOL visible = preview_width != 0 && show_details &&
                   client_height >= EXPLORER_PREVIEW_MIN_HEIGHT;
    if (!visible) {
        HWND controls[] = {preview_heading, preview_bitmap, preview_icon, preview_name, preview_type,
                           preview_size, preview_dimensions, preview_prompt, preview_open_button,
                           preview_copy_button, preview_path, preview_modified, preview_attributes};
        for (unsigned i = 0; i < ARRAYSIZE(controls); ++i)
            if (controls[i]) ShowWindow(controls[i], SW_HIDE);
        return;
    }

    int x = client_width - preview_width + 16;
    int y = EXPLORER_TABS_TOP_GAP + EXPLORER_TABS_HEIGHT + EXPLORER_TABS_NAV_GAP +
            EXPLORER_NAVIGATION_HEIGHT + EXPLORER_NAV_COMMAND_GAP +
            EXPLORER_COMMAND_HEIGHT + 18;
    int width = preview_width - 32;
    if (width < 1) width = 1;
    /* Match the fixed Explorer footer band; toolbar ideal size includes its
     * internal padding and made this panel extend too far above the footer. */
    int status_height = 28;
    int buttons_y = client_height - status_height - 38;
    /* At short window heights keep the image and all Details fields above
     * the footer instead of letting the fixed-height panel overlap it. */
    BOOL compact = buttons_y < y + 360;
    int image_height = compact ? 64 : 112;
    int name_y = compact ? y + 116 : y + 174;
    int image_y = y + 34;
    place_preview_control(preview_heading, x, y, width, 20);
    place_preview_control(preview_bitmap, x, image_y, width, image_height);
    place_preview_control(preview_icon, x, image_y, width, image_height);
    place_preview_control(preview_name, x, name_y, width, 22);
    place_preview_control(preview_type, x, name_y + 24, width, 20);
    place_preview_control(preview_size, x, name_y + 46, width, 20);
    place_preview_control(preview_dimensions, x, name_y + 68, width, 20);
    place_preview_control(preview_path, x, name_y + 92, width, 34);
    place_preview_control(preview_modified, x, name_y + 130, width, 20);
    place_preview_control(preview_attributes, x, name_y + 154, width, 20);
    place_preview_control(preview_prompt, x, image_y + 24, width, 48);

    int button_width = (width - 8) / 2;
    place_preview_control(preview_open_button, x, buttons_y, button_width, 28);
    place_preview_control(preview_copy_button, x + button_width + 8, buttons_y, button_width, 28);
    /* The preview service owns visibility of its mutually exclusive bitmap
     * and icon controls. Revealing both here lets a blank icon STATIC cover
     * the bitmap after a restore/layout pass. */
    HWND controls[] = {preview_heading, preview_name, preview_type,
                       preview_size, preview_dimensions, preview_prompt, preview_open_button,
                       preview_copy_button, preview_path, preview_modified, preview_attributes};
    for (unsigned i = 0; i < ARRAYSIZE(controls); ++i)
        if (controls[i]) ShowWindow(controls[i], SW_SHOW);
}

static void update_preview_panel(HWND w)
{
    (void)w;
    RECT c = client(w);
    if (logical(c.right) < 700 || !show_details) {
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
        SetWindowTextW(preview_path, L"");
        SetWindowTextW(preview_modified, L"");
        SetWindowTextW(preview_attributes, L"");
        SetWindowTextW(preview_prompt, L"Select a file to see its details.");
        EnableWindow(preview_open_button, FALSE);
        EnableWindow(preview_copy_button, FALSE);
        ExplorerPreviewPresent(&preview, preview_bitmap, preview_icon, preview_type, preview_size);
        ShowWindow(preview_prompt, SW_SHOW);
        return;
    }

    ExplorerEntry recent_entry = {0};
    ExplorerEntry recycled_entry = {0};
    const ExplorerEntry *entry;
    if (recycle_view) {
        ExplorerRecycleEntry *recycled = &recycle_entries[selection];
        lstrcpynW(recycled_entry.name, recycled->name, MAX_PATH);
        recycled_entry.bytes = recycled->bytes;
        recycled_entry.attributes = recycled->attributes;
        entry = &recycled_entry;
    } else if (search_view) {
        entry = &search_results.results[selection].entry;
    } else if (home_view) {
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
        if (recycle_view && SUCCEEDED(Shell32RecyclePayloadPath(
                recycle_entries[selection].id, path)))
            ExplorerPreviewLoad(&preview, entry, path);
        else if (selected_path(path)) ExplorerPreviewLoad(&preview, entry, path);
        else ExplorerPreviewClear(&preview);
        preview_selection = selection;
    }
    SetWindowTextW(preview_name, entry->name);
    WCHAR selected_item_path[MAX_PATH];
    IPropertyStore *property_store = NULL;
    if (selected_path(selected_item_path) && SUCCEEDED(SHGetPropertyStoreFromParsingName(
            selected_item_path, NULL, GPS_DEFAULT, &IID_IPropertyStore,
            (void **)&property_store)) && property_store) {
        PROPVARIANT value = {0};
        WCHAR path_text[MAX_PATH + 16];
        swprintf(path_text, ARRAYSIZE(path_text), L"Location: %ls", selected_item_path);
        SetWindowTextW(preview_path, path_text);
        if (SUCCEEDED(property_store->lpVtbl->GetValue(property_store, &PKEY_ItemTypeText, &value))) {
            WCHAR text[96] = L"";
            PropVariantToString(&value, text, ARRAYSIZE(text));
            SetWindowTextW(preview_type, text);
            PropVariantClear(&value);
        }
        if (!(entry->attributes & FILE_ATTRIBUTE_DIRECTORY) &&
            SUCCEEDED(property_store->lpVtbl->GetValue(property_store, &PKEY_Size, &value))) {
            WCHAR text[96] = L"";
            PropVariantToString(&value, text, ARRAYSIZE(text));
            WCHAR size_text_buffer[112];
            swprintf(size_text_buffer, ARRAYSIZE(size_text_buffer), L"Size: %ls", text);
            SetWindowTextW(preview_size, size_text_buffer);
            PropVariantClear(&value);
        }
        if (SUCCEEDED(property_store->lpVtbl->GetValue(property_store, &PKEY_DateModified, &value))) {
            WCHAR text[96] = L"";
            PropVariantToString(&value, text, ARRAYSIZE(text));
            WCHAR modified_text[128];
            swprintf(modified_text, ARRAYSIZE(modified_text), L"Date modified: %ls", text);
            SetWindowTextW(preview_modified, modified_text);
            PropVariantClear(&value);
        }
        if (SUCCEEDED(property_store->lpVtbl->GetValue(property_store, &PKEY_Attributes, &value))) {
            WCHAR text[64] = L"Attributes: ";
            PropVariantToString(&value, text + 12, ARRAYSIZE(text) - 12);
            SetWindowTextW(preview_attributes, text);
            PropVariantClear(&value);
        }
        property_store->lpVtbl->Release(property_store);
    } else {
        SetWindowTextW(preview_path, selected_path(selected_item_path) ? selected_item_path : L"");
        SetWindowTextW(preview_modified, L"");
        SetWindowTextW(preview_attributes, L"");
    }
    if (preview.width && preview.height) {
        WCHAR dimensions[48];
        swprintf(dimensions, ARRAYSIZE(dimensions), L"%u × %u pixels", preview.width, preview.height);
        SetWindowTextW(preview_dimensions, dimensions);
    } else {
        SetWindowTextW(preview_dimensions, L"");
    }
    SetWindowTextW(preview_prompt, L"");
    EnableWindow(preview_open_button, TRUE);
    EnableWindow(preview_copy_button, !recycle_view);
    if (refresh || preview.bitmap_window != preview_bitmap || preview.icon_window != preview_icon ||
        preview.type_window != preview_type || preview.size_window != preview_size ||
        ExplorerPreviewPresentationStale(&preview, preview_bitmap))
        ExplorerPreviewPresent(&preview, preview_bitmap, preview_icon, preview_type, preview_size);
    if (recycle_view) {
        ExplorerRecycleEntry *recycled = &recycle_entries[selection];
        SHFILEINFOW info = {0};
        WCHAR type[80] = L"File";
        if (SHGetFileInfoW(recycled->original_path, recycled->attributes, &info, sizeof(info),
                           SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES) && info.szTypeName[0])
            lstrcpynW(type, info.szTypeName, ARRAYSIZE(type));
        WCHAR line[MAX_PATH + 24], size[48];
        swprintf(line, ARRAYSIZE(line), L"Original location: %ls", recycled->original_path);
        size_text(size, ARRAYSIZE(size), recycled->bytes);
        SetWindowTextW(preview_name, recycled->name);
        SetWindowTextW(preview_type, type);
        SetWindowTextW(preview_size, size);
        SetWindowTextW(preview_path, line);
        SetWindowTextW(preview_modified, L"Deleted item");
        SetWindowTextW(preview_attributes, L"");
        SetWindowTextW(preview_open_button, L"Restore");
    } else {
        SetWindowTextW(preview_open_button, L"Open");
    }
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

static void format_modified_time(const FILETIME *value, WCHAR *text, int capacity)
{
    text[0] = 0;
    if (!value || !capacity) return;
    SYSTEMTIME modified;
    if (FileTimeToSystemTime(value, &modified))
        GetDateFormatW(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &modified, NULL, text, capacity);
}

static HIMAGELIST build_image_list(int source, int size)
{
    HIMAGELIST images = ImageList_Create(px(size), px(size), ILC_COLOR32 | ILC_MASK, 0, 16);
    if (!images) return NULL;
    SIZE_T count = source == 3 ? recycle_count : source == 2 ? search_results.count :
                   source == 1 ? recent_items.count : directory.count;
    for (SIZE_T i = 0; i < count; ++i) {
        WCHAR path[MAX_PATH];
        DWORD attributes;
        if (source == 3) {
            lstrcpynW(path, recycle_entries[i].original_path, MAX_PATH);
            attributes = recycle_entries[i].attributes;
        } else if (source == 2) {
            lstrcpynW(path, search_results.results[i].path, MAX_PATH);
            attributes = search_results.results[i].entry.attributes;
        } else if (source == 1) {
            lstrcpynW(path, recent_items.entries[i].path, MAX_PATH);
            attributes = recent_items.entries[i].attributes;
        } else {
            attributes = directory.entries[i].attributes;
            if (!ExplorerJoinPath(path, directory.path, directory.entries[i].name)) path[0] = 0;
        }
        HICON icon = path[0] ? ExplorerFileIcon(path, attributes, px(size)) : NULL;
        if (icon) {
            ImageList_ReplaceIcon(images, -1, icon);
            DestroyIcon(icon);
        } else {
            ImageList_ReplaceIcon(images, -1, LoadIconW(NULL, (LPCWSTR)(UINT_PTR)32512));
        }
    }
    return images;
}

static void install_image_lists(BOOL recent)
{
    int source = recycle_view ? 3 : search_view ? 2 : recent ? 1 : 0;
    HIMAGELIST small = build_image_list(source, 16);
    HIMAGELIST large = build_image_list(source, icon_size);
    HIMAGELIST old_small = (HIMAGELIST)SendMessageW(file_list, LVM_SETIMAGELIST,
                                                    LVSIL_SMALL, (LPARAM)small);
    HIMAGELIST old_large = (HIMAGELIST)SendMessageW(file_list, LVM_SETIMAGELIST,
                                                    LVSIL_NORMAL, (LPARAM)large);
    if (old_small) ImageList_Destroy(old_small);
    if (old_large) ImageList_Destroy(old_large);
    file_images = small;
    file_large_images = large;
}

static void shell_type_text(LPCWSTR path, DWORD attributes, WCHAR *text, int capacity)
{
    SHFILEINFOW info = {0};
    lstrcpynW(text, L"File", capacity);
    if (path && path[0] && SHGetFileInfoW(path, attributes, &info, sizeof(info),
            SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES) && info.szTypeName[0])
        lstrcpynW(text, info.szTypeName, capacity);
}

static void file_list_text(int row, int column, WCHAR *text, int capacity)
{
    if (!text || capacity <= 0) return;
    text[0] = 0;
    if (row < 0) return;

    if (search_view) {
        if ((SIZE_T)row >= search_results.count) return;
        ExplorerSearchResult *item = &search_results.results[row];
        switch (column) {
        case 0: lstrcpynW(text, item->entry.name, capacity); break;
        case 1: lstrcpynW(text, item->path, capacity); break;
        case 2: format_modified_time(&item->entry.last_write, text, capacity); break;
        case 3:
            if (!(item->entry.attributes & FILE_ATTRIBUTE_DIRECTORY))
                size_text(text, capacity, item->entry.bytes);
            break;
        }
        return;
    }
    if (recycle_view) {
        if ((SIZE_T)row >= recycle_count) return;
        ExplorerRecycleEntry *item = &recycle_entries[row];
        switch (column) {
        case 0: lstrcpynW(text, item->name, capacity); break;
        case 1: lstrcpynW(text, item->original_path, capacity); break;
        case 2: size_text(text, capacity, item->bytes); break;
        case 3: shell_type_text(item->original_path, item->attributes, text, capacity); break;
        }
        return;
    }
    if (home_view) {
        if ((SIZE_T)row >= recent_items.count) return;
        ExplorerRecentEntry *item = &recent_items.entries[row];
        switch (column) {
        case 0: lstrcpynW(text, item->name, capacity); break;
        case 1: lstrcpynW(text, item->path, capacity); break;
        case 2: format_modified_time(&item->updated, text, capacity); break;
        case 3: shell_type_text(item->path, item->attributes, text, capacity); break;
        }
        return;
    }
    if ((SIZE_T)row >= directory.count) return;
    ExplorerEntry *item = &directory.entries[row];
    switch (column) {
    case 0:
        lstrcpynW(text, item->name, capacity);
        break;
    case 1:
        if (column_details || (item->attributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (!lstrcmpiW(wcsrchr(item->name, L'.') ? wcsrchr(item->name, L'.') : L"", L".txt") ||
             !lstrcmpiW(wcsrchr(item->name, L'.') ? wcsrchr(item->name, L'.') : L"", L".md")))
            lstrcpynW(text, column_details ? item->type_name :
                     (item->attributes & FILE_ATTRIBUTE_DIRECTORY ? L"File folder" : L"Text Document"),
                     capacity);
        else
            lstrcpynW(text, item->type_name, capacity);
        break;
    case 2:
        if (column_details) format_modified_time(&item->last_write, text, capacity);
        break;
    case 3:
        if (!directory.path[0] && item->capacity_known)
            size_text(text, capacity, item->free_bytes);
        else if (!(item->attributes & FILE_ATTRIBUTE_DIRECTORY))
            size_text(text, capacity, item->bytes);
        break;
    }
}

static void file_list_get_display_info(NMLVDISPINFOW *display)
{
    if (!display) return;
    LVITEMW *item = &display->item;
    if ((item->mask & LVIF_TEXT) && item->pszText && item->cchTextMax > 0)
        file_list_text(item->iItem, item->iSubItem, item->pszText, item->cchTextMax);
    if (item->mask & LVIF_IMAGE)
        item->iImage = file_images ? item->iItem : -1;
}

static BOOL insert_materialized_file_row(int row)
{
    WCHAR text[MAX_PATH];
    file_list_text(row, 0, text, ARRAYSIZE(text));
    LVITEMW item = {.mask = LVIF_TEXT | (file_images ? LVIF_IMAGE : 0),
                    .iItem = row, .pszText = text,
                    .iImage = file_images ? row : -1};
    if (SendMessageW(file_list, LVM_INSERTITEMW, 0, (LPARAM)&item) < 0) return FALSE;
    for (int column = 1; column < 4; ++column) {
        file_list_text(row, column, text, ARRAYSIZE(text));
        item.iSubItem = column;
        SendMessageW(file_list, LVM_SETITEMTEXTW, row, (LPARAM)&item);
    }
    return TRUE;
}

static void populate_materialized_file_rows(void)
{
    SIZE_T count = active_item_count();
    if (count > INT_MAX) count = INT_MAX;
    for (SIZE_T row = 0; row < count; ++row)
        if (!insert_materialized_file_row((int)row)) break;
}

static void populate_file_list(void)
{
    if (!file_list) return;
    if (recycle_view) {
        populate_recycle_list();
        return;
    }
    static const WCHAR *detail_labels[] = {L"Name", L"Type", L"Date modified", L"Size"};
    static const WCHAR *compact_labels[] = {L"Name", L"Type", L"Date modified", L"Size"};
    const WCHAR **labels = column_details ? detail_labels : compact_labels;
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW column = {.mask = LVCF_TEXT, .pszText = (LPWSTR)labels[i]};
        SendMessageW(file_list, LVM_SETCOLUMNW, i, (LPARAM)&column);
    }
    set_file_list_item_count(0, TRUE);
    install_image_lists(FALSE);
    if (file_list_uses_owner_data() && !set_file_list_item_count(directory.count, FALSE)) {
        set_status("Could not display folder items");
        return;
    }
    if (!file_list_uses_owner_data()) populate_materialized_file_rows();
    if (selection >= 0 && (SIZE_T)selection < directory.count) {
        LVITEMW state = {.state = LVIS_SELECTED | LVIS_FOCUSED, .stateMask = LVIS_SELECTED | LVIS_FOCUSED};
        SendMessageW(file_list, LVM_SETITEMSTATE, selection, (LPARAM)&state);
        SendMessageW(file_list, LVM_ENSUREVISIBLE, selection, FALSE);
    }
}

static void populate_recycle_list(void)
{
    if (!file_list) return;
    static const WCHAR *labels[] = {L"Name", L"Original location", L"Size", L"Type"};
    for (int i = 0; i < ARRAYSIZE(labels); ++i) {
        LVCOLUMNW column = {.mask = LVCF_TEXT, .pszText = (LPWSTR)labels[i]};
        SendMessageW(file_list, LVM_SETCOLUMNW, i, (LPARAM)&column);
    }
    set_file_list_item_count(0, TRUE);
    install_image_lists(FALSE);
    if (file_list_uses_owner_data() && !set_file_list_item_count(recycle_count, FALSE)) {
        set_status("Could not display Recycle Bin items");
        return;
    }
    if (!file_list_uses_owner_data()) populate_materialized_file_rows();
    if (selection >= 0 && (SIZE_T)selection < recycle_count) {
        LVITEMW state = {.state = LVIS_SELECTED | LVIS_FOCUSED,
                         .stateMask = LVIS_SELECTED | LVIS_FOCUSED};
        SendMessageW(file_list, LVM_SETITEMSTATE, selection, (LPARAM)&state);
        SendMessageW(file_list, LVM_ENSUREVISIBLE, selection, FALSE);
    }
}

static void populate_home_list(void)
{
    if (!file_list) return;
    static const WCHAR *labels[] = {L"Name", L"Location", L"Date modified", L"Type"};
    for (int i = 0; i < ARRAYSIZE(labels); ++i) {
        LVCOLUMNW column = {.mask = LVCF_TEXT, .pszText = (LPWSTR)labels[i]};
        SendMessageW(file_list, LVM_SETCOLUMNW, i, (LPARAM)&column);
    }
    set_file_list_item_count(0, TRUE);
    install_image_lists(TRUE);
    if (file_list_uses_owner_data() && !set_file_list_item_count(recent_items.count, FALSE)) {
        set_status("Could not display Home items");
        return;
    }
    if (!file_list_uses_owner_data()) populate_materialized_file_rows();
    if (selection >= 0 && (SIZE_T)selection < recent_items.count) {
        LVITEMW state = {.state = LVIS_SELECTED | LVIS_FOCUSED,
                         .stateMask = LVIS_SELECTED | LVIS_FOCUSED};
        SendMessageW(file_list, LVM_SETITEMSTATE, selection, (LPARAM)&state);
        SendMessageW(file_list, LVM_ENSUREVISIBLE, selection, FALSE);
    }
}

static void populate_search_list(void)
{
    if (!file_list) return;
    static const WCHAR *labels[] = {L"Name", L"Location", L"Date modified", L"Size"};
    for (int i = 0; i < ARRAYSIZE(labels); ++i) {
        LVCOLUMNW column = {.mask = LVCF_TEXT, .pszText = (LPWSTR)labels[i]};
        SendMessageW(file_list, LVM_SETCOLUMNW, i, (LPARAM)&column);
    }
    set_file_list_item_count(0, TRUE);
    install_image_lists(FALSE);
    if (file_list_uses_owner_data() && !set_file_list_item_count(search_results.count, FALSE)) {
        set_status("Could not display search results");
        return;
    }
    if (!file_list_uses_owner_data()) populate_materialized_file_rows();
    if (selection >= 0 && (SIZE_T)selection < search_results.count) {
        LVITEMW state = {.state = LVIS_SELECTED | LVIS_FOCUSED,
                         .stateMask = LVIS_SELECTED | LVIS_FOCUSED};
        SendMessageW(file_list, LVM_SETITEMSTATE, selection, (LPARAM)&state);
        SendMessageW(file_list, LVM_ENSUREVISIBLE, selection, FALSE);
    }
}

static BOOL append_live_search_result(const ExplorerSearchResult *entry)
{
    if (!entry || search_results.count >= INT_MAX ||
        search_results.count >= SIZE_MAX / sizeof(*search_results.results)) return FALSE;
    SIZE_T index = search_results.count;
    ExplorerSearchResult *results = realloc(search_results.results,
        (index + 1) * sizeof(*search_results.results));
    if (!results) return FALSE;
    search_results.results = results;
    search_results.results[index] = *entry;
    search_results.count = index + 1;

    HICON placeholder = LoadIconW(NULL, (LPCWSTR)(UINT_PTR)IDI_APPLICATION);
    HICON small_icon = ExplorerFileIcon(entry->path, entry->entry.attributes, 16);
    if (file_images)
        ImageList_AddIcon(file_images, small_icon ? small_icon : placeholder);
    if (small_icon) DestroyIcon(small_icon);
    HICON large_icon = ExplorerFileIcon(entry->path, entry->entry.attributes, icon_size);
    if (file_large_images)
        ImageList_AddIcon(file_large_images, large_icon ? large_icon : placeholder);
    if (large_icon) DestroyIcon(large_icon);

    BOOL populated = file_list_uses_owner_data() ?
        (BOOL)SendMessageW(file_list, LVM_SETITEMCOUNT, (WPARAM)search_results.count, 0) :
        insert_materialized_file_row((int)index);
    if (!populated) {
        search_results.count = index;
        return FALSE;
    }
    ExplorerStatusSetItemCount(&status_bar, search_results.count);
    return TRUE;
}

static BOOL search_result_is_hidden(const ExplorerSearchResult *result, LPCWSTR root);

static BOOL post_search_result(void *context, const ExplorerSearchResult *result,
                               DWORD *callback_error)
{
    ExplorerSearchJob *job = context;
    if (!job || !result || !callback_error) return FALSE;
    if (job->cancel) {
        *callback_error = ERROR_CANCELLED;
        return FALSE;
    }
    if (job->posted_count >= EXPLORER_SEARCH_MAX_RESULTS) {
        job->result_limit_reached = TRUE;
        *callback_error = ERROR_MORE_DATA;
        return FALSE;
    }
    if (!job->include_hidden && search_result_is_hidden(result, job->active_root)) return TRUE;
    ExplorerSearchResult *copy = HeapAlloc(GetProcessHeap(), 0, sizeof(*copy));
    if (!copy) {
        *callback_error = ERROR_NOT_ENOUGH_MEMORY;
        return FALSE;
    }
    *copy = *result;
    if (!PostMessageW(job->window, WM_EXPLORER_SEARCH_RESULT,
                      (WPARAM)job->generation, (LPARAM)copy)) {
        HeapFree(GetProcessHeap(), 0, copy);
        *callback_error = ERROR_INVALID_WINDOW_HANDLE;
        return FALSE;
    }
    ++job->posted_count;
    return TRUE;
}

static DWORD WINAPI search_worker(LPVOID parameter)
{
    ExplorerSearchJob *job = parameter;
    if (!lstrcmpW(job->root, L"*")) {
        WCHAR drives[512] = {0};
        DWORD length = GetLogicalDriveStringsW(ARRAYSIZE(drives), drives);
        if (!length || length >= ARRAYSIZE(drives)) {
            job->result.error = GetLastError();
            if (!job->result.error) job->result.error = ERROR_PATH_NOT_FOUND;
        } else {
            for (LPCWSTR drive = drives; *drive && !job->cancel; drive += wcslen(drive) + 1) {
                lstrcpynW(job->active_root, drive, MAX_PATH);
                ExplorerSearch part = {0};
                BOOL ok = ExplorerSearchRunStreaming(&part, drive, job->query,
                    job->include_hidden, &job->cancel, post_search_result, job);
                job->succeeded |= ok;
                job->result.visited += part.visited;
                job->result.truncated |= part.truncated;
                if (part.error && part.error != ERROR_MORE_DATA &&
                    !job->result.error) job->result.error = part.error;
                if (job->result_limit_reached) {
                    job->result.truncated = TRUE;
                    break;
                }
                if (part.cancelled) job->result.cancelled = TRUE;
                ExplorerFreeSearch(&part);
            }
        }
    } else {
        lstrcpynW(job->active_root, job->root, MAX_PATH);
        job->succeeded = ExplorerSearchRunStreaming(&job->result, job->root, job->query,
            job->include_hidden, &job->cancel, post_search_result, job);
        if (job->result_limit_reached) {
            job->result.truncated = TRUE;
            job->result.error = ERROR_SUCCESS;
            job->result.cancelled = FALSE;
        }
    }
    if (job->cancel) job->result.cancelled = TRUE;
    if (!PostMessageW(job->window, WM_EXPLORER_SEARCH_DONE, 0, (LPARAM)job))
        InterlockedExchange(&job->completion_post_failed, TRUE);
    return 0;
}

static BOOL search_result_is_hidden(const ExplorerSearchResult *result, LPCWSTR root)
{
    if (result->entry.attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) return TRUE;
    WCHAR path[MAX_PATH];
    lstrcpynW(path, result->path, MAX_PATH);
    while (path[0] && CompareStringOrdinal(path, -1, root, -1, TRUE) != CSTR_EQUAL) {
        ExplorerParentPath(path);
        if (!path[0]) break;
        DWORD attributes = GetFileAttributesW(path);
        if (attributes != INVALID_FILE_ATTRIBUTES &&
            (attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) return TRUE;
        if (wcslen(path) <= 3) break;
    }
    return FALSE;
}

static BOOL launch_search(HWND w, LPCWSTR root, LPCWSTR query)
{
    ExplorerSearchJob *job = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*job));
    if (!job) {
        set_status("Could not start search");
        return FALSE;
    }
    job->window = w;
    job->generation = ++next_search_generation;
    if (!job->generation) job->generation = ++next_search_generation;
    lstrcpynW(job->root, root, MAX_PATH);
    lstrcpynW(job->query, query, MAX_PATH);
    job->include_hidden = show_hidden;
    lstrcpynW(last_search_root, root, MAX_PATH);
    job->thread = CreateThread(NULL, 0, search_worker, job, 0, NULL);
    if (!job->thread) {
        HeapFree(GetProcessHeap(), 0, job);
        set_status("Could not start search");
        return FALSE;
    }
    active_search = job;
    cancel_directory_refresh();
    ExplorerFreeSearch(&search_results);
    search_view = TRUE;
    selection = -1;
    preview_selection = -1;
    populate_search_list();
    ExplorerStatusSetItemCount(&status_bar, 0);
    layout_file_list(w);
    layout_preview_panel(w);
    update_preview_panel(w);
    update_command_bar();
    set_status("Searching files...");
    return TRUE;
}

static void start_search(HWND w)
{
    if (recycle_view) {
        set_status("Search is not available in Recycle Bin");
        return;
    }
    if (!search_bar) return;
    int length = GetWindowTextLengthW(search_bar);
    if (length <= 0 || length >= MAX_PATH) {
        cancel_search(w);
        if (home_view) {
            populate_home_list();
            ExplorerStatusSetItemCount(&status_bar, recent_items.count);
        } else {
            populate_file_list();
            ExplorerStatusSetItemCount(&status_bar, directory.count);
        }
        update_preview_panel(w);
        update_command_bar();
        set_status("");
        return;
    }
    WCHAR query[MAX_PATH], root[MAX_PATH] = L"C:\\";
    if (GetWindowTextW(search_bar, query, ARRAYSIZE(query)) != length) return;
    if (search_view && last_search_root[0]) {
        lstrcpynW(root, last_search_root, MAX_PATH);
    } else if (home_view) {
        lstrcpynW(root, L"*", MAX_PATH); /* Home search spans all mounted volumes. */
    } else if (!search_view && directory.path[0]) {
        lstrcpynW(root, directory.path, MAX_PATH);
    } else if (!search_view && !directory.path[0]) {
        lstrcpynW(root, L"*", MAX_PATH); /* Search every mounted logical volume. */
    }
    if (active_search) {
        active_search->cancel = TRUE;
        lstrcpynW(pending_search_root, root, MAX_PATH);
        lstrcpynW(pending_search_query, query, MAX_PATH);
        pending_search = TRUE;
        set_status("Stopping previous search...");
        return;
    }
    lstrcpynW(last_search_root, root, MAX_PATH);
    launch_search(w, root, query);
}

static void cancel_search(HWND w)
{
    if (active_search) active_search->cancel = TRUE;
    pending_search = FALSE;
    ExplorerFreeSearch(&search_results);
    search_view = FALSE;
    (void)w;
}

static void finish_search(HWND w, ExplorerSearchJob *job)
{
    if (!job) return;
    if (job->thread) {
        CloseHandle(job->thread);
        job->thread = NULL;
    }
    if (job != active_search) {
        ExplorerFreeSearch(&job->result);
        HeapFree(GetProcessHeap(), 0, job);
        return;
    }
    active_search = NULL;
    if (!job->cancel && !job->result.cancelled && job->succeeded) {
        search_results.visited = job->result.visited;
        search_results.error = job->result.error;
        search_results.truncated = job->result.truncated;
        WCHAR selected_path[MAX_PATH] = L"";
        if (selection >= 0 && (SIZE_T)selection < search_results.count)
            lstrcpynW(selected_path, search_results.results[selection].path, MAX_PATH);
        for (SIZE_T i = 1; i < search_results.count; ++i) {
            ExplorerSearchResult value = search_results.results[i];
            SIZE_T j = i;
            while (j && compare_search_result(&search_results.results[j - 1], &value,
                                               sort_mode, sort_descending) > 0) {
                search_results.results[j] = search_results.results[j - 1];
                --j;
            }
            search_results.results[j] = value;
        }
        search_view = TRUE;
        selection = -1;
        if (selected_path[0]) for (SIZE_T i = 0; i < search_results.count; ++i)
            if (CompareStringOrdinal(selected_path, -1, search_results.results[i].path,
                                     -1, TRUE) == CSTR_EQUAL) {
                selection = (int)i;
                break;
            }
        if (selection < 0 && search_results.count) selection = 0;
        preview_selection = -1;
        populate_search_list();
        ExplorerStatusSetItemCount(&status_bar, search_results.count);
        if (search_results.truncated) set_status("Search results are limited");
        else if (search_results.error) set_status("Search completed with access errors");
        else set_status("Search complete");
        layout_file_list(w);
        layout_preview_panel(w);
        update_preview_panel(w);
        update_command_bar();
    } else if (pending_search) {
        /* Launch the newest request after the canceled worker exits. */
    } else if (!job->cancel && job->result.error && job->result.error != ERROR_CANCELLED) {
        char message[96];
        snprintf(message, sizeof(message), "Search failed (error %lu)",
                 (unsigned long)job->result.error);
        set_status(message);
    }
    ExplorerFreeSearch(&job->result);
    HeapFree(GetProcessHeap(), 0, job);
    if (pending_search) {
        WCHAR root[MAX_PATH], query[MAX_PATH];
        lstrcpynW(root, pending_search_root, MAX_PATH);
        lstrcpynW(query, pending_search_query, MAX_PATH);
        pending_search = FALSE;
        launch_search(w, root, query);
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
    int tabs_height = px(EXPLORER_TABS_HEIGHT);
    int navigation_height = px(EXPLORER_NAVIGATION_HEIGHT);
    int command_height = px(EXPLORER_COMMAND_HEIGHT);
    int tabs_top = px(EXPLORER_TABS_TOP_GAP);
    int navigation_y = tabs_top + tabs_height + px(EXPLORER_TABS_NAV_GAP);
    int command_y = navigation_y + navigation_height + px(EXPLORER_NAV_COMMAND_GAP);
    int navigation_width = px(200), search_width = px(272), side_width = px(258);
    int preview_width = show_details && width >= px(900) &&
                        logical(height) >= EXPLORER_PREVIEW_MIN_HEIGHT ? px(220) : 0;
    int status_top = height;
    int tabs_inset = px(8);
    ExplorerTabsLayout(tabs, tabs_inset, tabs_top, width - tabs_inset, tabs_height);
    if (width < navigation_width + px(160)) {
        navigation_width = width / 3;
        if (navigation_width < px(80)) navigation_width = width > px(80) ? px(80) : width;
    }
    if (navigation_bar)
        SetWindowPos(navigation_bar, NULL, 0, navigation_y + px(6), navigation_width,
                     navigation_height - px(12),
                     SWP_NOZORDER | SWP_NOACTIVATE);
    BOOL search_visible = width >= px(820) &&
                          width - search_width - navigation_width >= px(180);
    int address_left = navigation_width + px(8);
    int address_right = search_visible ? width - search_width - px(8) : width - px(8);
    if (address_right < address_left) address_right = address_left;
    /* Center the 34px address/search controls in the 44px navigation band.
     * The old +7 inset left only 3px below the controls (versus 7px above),
     * which made the breadcrumb look visibly low. */
    int address_height = px(34);
    int address_top = navigation_y + (navigation_height - address_height) / 2 + px(2);
    if (breadcrumb)
        ExplorerBreadcrumbLayout(breadcrumb, address_left, address_top,
                                 address_right - address_left, address_height);
    if (address_bar)
        SetWindowPos(address_bar, NULL, address_left, address_top,
                     address_right - address_left, address_height, SWP_NOZORDER | SWP_NOACTIVATE);
    if (address_bar) ShowWindow(address_bar, address_edit_mode ? SW_SHOW : SW_HIDE);
    if (breadcrumb)
        ShowWindow(ExplorerBreadcrumbWindow(breadcrumb), address_edit_mode ? SW_HIDE : SW_SHOW);
    if (search_bar) {
        ShowWindow(search_bar, search_visible ? SW_SHOW : SW_HIDE);
        if (search_icon_window)
            ShowWindow(search_icon_window, search_visible ? SW_SHOW : SW_HIDE);
        if (search_visible)
            SetWindowPos(search_bar, NULL, width - search_width, address_top,
                         search_width - px(24), address_height, SWP_NOZORDER | SWP_NOACTIVATE);
        if (search_visible && search_icon_window)
            SetWindowPos(search_icon_window, NULL, width - search_width + px(13),
                         address_top + (address_height - px(16)) / 2,
                         px(16), px(16), SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (command_band)
        SetWindowPos(command_band, NULL, 0, command_y, width, command_height,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    int end_bar_width = px(144);
    if (end_bar_width > width / 2) end_bar_width = width / 2;
    if (command_bar)
        SetWindowPos(command_bar, NULL, px(16), command_y + px(2),
                     width - end_bar_width - px(16), command_height - px(2),
                     SWP_NOZORDER | SWP_NOACTIVATE);
    if (command_end_bar)
        SetWindowPos(command_end_bar, NULL, width - end_bar_width, command_y + px(2),
                     end_bar_width, command_height - px(2), SWP_NOZORDER | SWP_NOACTIVATE);
    int status_x = side_width;
    int view_width = view_switch_bar ? view_switch_size.cx : 0;
    if (view_width > width) view_width = width;
    int status_width = width - status_x - view_width;
    if (status_width < 0) status_width = 0;
    ExplorerStatusLayout(&status_bar, status_width, height, dpi);
    if (status_bar.window) {
        RECT status_rect;
        /* The oracle footer is a fixed-height band. Do not reuse the status
         * control's previous bounds here: native controls can report a larger
         * ideal height after a resize and permanently inflate the footer. */
        int status_height = px(28);
        if (status_height > height) status_height = height;
        int status_top_local = height - status_height;
        SetWindowPos(status_bar.window, HWND_TOP, status_x, status_top_local,
                     status_width, status_height, SWP_NOACTIVATE);
        GetWindowRect(status_bar.window, &status_rect);
        MapWindowPoints(NULL, w, (POINT *)&status_rect, 2);
        status_top = status_rect.top;
    }
    if (view_switch_bar) {
        int band_height = height - status_top;
        int actual_view_width = width < view_width ? width : view_width;
        int toolbar_height = view_switch_size.cy;
        if (toolbar_height > band_height) toolbar_height = band_height;
        if (toolbar_height < 0) toolbar_height = 0;
        int toolbar_top = status_top + (band_height - toolbar_height) / 2;
        SetWindowPos(view_switch_bar, HWND_TOP, width - actual_view_width, toolbar_top,
                     actual_view_width, toolbar_height, SWP_NOACTIVATE);
    }
    int content_y = command_y + command_height;
    int content_height = status_top - content_y;
    if (content_height < 0) content_height = 0;
    if (navigation_tree) {
        /* Keep the native tree view's rows clear of both the command band and
         * status bar, while matching Explorer's inset navigation content. */
        int navigation_inset = px(19);
        int navigation_top_inset = px(11);
        int navigation_row_height = px(34);
        int navigation_tree_height = content_height - navigation_top_inset;
        if (navigation_tree_height > 9 * navigation_row_height)
            navigation_tree_height = 9 * navigation_row_height;
        if (navigation_tree_height < 0) navigation_tree_height = 0;
        SetWindowPos(navigation_tree, NULL, navigation_inset,
                     content_y + navigation_top_inset,
                     side_width > navigation_inset + px(8)
                         ? side_width - navigation_inset - px(8) : 0,
                     navigation_tree_height,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    int navigation_inset = px(19);
    int navigation_top_inset = px(11);
    int navigation_row_height = px(34);
    int navigation_top = content_y + navigation_top_inset;
    /* This PC starts just below the compact divider after Videos. A separate
     * native tree avoids making the divider occupy a full 68px item row. */
    int system_navigation_top = content_y + px(333);
    if (navigation_system_tree)
        SetWindowPos(navigation_system_tree, NULL, navigation_inset,
                     system_navigation_top,
                     side_width > navigation_inset + px(8)
                         ? side_width - navigation_inset - px(8) : 0,
                     content_height > px(333) ? content_height - px(333) : 0,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    if (navigation_background)
        /* It was created before the TreeView and headings, so leave it at the
         * back of the child z-order while it only tracks the sidebar bounds. */
        SetWindowPos(navigation_background, NULL, 0, content_y, side_width,
                     content_height, SWP_NOZORDER | SWP_NOACTIVATE);
    if (file_list) {
        int list_inset = px(23), list_top_inset = px(13);
        SetWindowPos(file_list, NULL, side_width + list_inset, content_y + list_top_inset,
                     width - side_width - preview_width - list_inset,
                     content_height > list_top_inset ? content_height - list_top_inset : 0,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    int heading_x = px(26);
    int heading_width = side_width > heading_x + px(12)
                            ? side_width - heading_x - px(12) : 0;
    if (navigation_quick_heading)
        SetWindowPos(navigation_quick_heading, NULL, heading_x,
                     navigation_top + 2 * navigation_row_height + px(6), heading_width,
                     navigation_row_height, SWP_NOZORDER | SWP_NOACTIVATE);
    if (navigation_network_heading)
        SetWindowPos(navigation_network_heading, NULL, heading_x,
                     system_navigation_top + 2 * navigation_row_height + px(5), heading_width,
                     navigation_row_height, SWP_NOZORDER | SWP_NOACTIVATE);
    if (navigation_separator)
        SetWindowPos(navigation_separator, NULL, px(12),
                     navigation_top + 9 * navigation_row_height + px(6),
                     side_width > px(24) ? side_width - px(24) : 0, px(1),
                     SWP_NOZORDER | SWP_NOACTIVATE);
}

static void scale_file_list_columns(void)
{
    static const int detail_widths[] = {123, 150, 0, 0};
    static const int compact_widths[] = {150, 170, 0, 0};
    const int *widths = column_details ? detail_widths : compact_widths;
    if (!file_list) return;
    for (int i = 0; i < 4; ++i)
        SendMessageW(file_list, LVM_SETCOLUMNWIDTH, i, px(widths[i]));
}

static void set_status(const char *text)
{
    WCHAR wide[160] = L"";
    if (text) MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, ARRAYSIZE(wide));
    ExplorerStatusSetText(&status_bar, wide);
}

static void refresh_system_surface_colors(HWND owner)
{
    COLORREF face = GetSysColor(COLOR_3DFACE);
    COLORREF content_surface = explorer_theme_color(owner,
        L"ItemsView::ListView;Explorer::ListView;LISTVIEW", LVP_LISTITEM,
        ITEM_NORMAL, TMT_FILLCOLOR, GetSysColor(COLOR_WINDOW));
    COLORREF field = explorer_theme_color(owner, L"Explorer::Edit;Edit", EP_BACKGROUND,
                                          EPBS_NORMAL, TMT_FILLCOLOR,
                                          GetSysColor(COLOR_WINDOW));
    if (command_band) {
        HBRUSH replacement = CreateSolidBrush(face);
        if (replacement) {
            if (command_band_brush) DeleteObject(command_band_brush);
            command_band_brush = replacement;
        }
        InvalidateRect(command_band, NULL, TRUE);
    }
    HBRUSH surface_replacement = CreateSolidBrush(content_surface);
    if (surface_replacement) {
        if (content_surface_brush) DeleteObject(content_surface_brush);
        content_surface_brush = surface_replacement;
    }
    HBRUSH replacement = CreateSolidBrush(field);
    if (replacement) {
        if (field_brush) DeleteObject(field_brush);
        field_brush = replacement;
    }
    /* Do not pin themed controls to the system face/window palette. */
    HWND toolbars[] = {navigation_bar, command_bar, command_end_bar, view_switch_bar};
    for (unsigned i = 0; i < ARRAYSIZE(toolbars); ++i)
        if (toolbars[i]) InvalidateRect(toolbars[i], NULL, TRUE);
    if (navigation_tree) InvalidateRect(navigation_tree, NULL, TRUE);
    if (navigation_system_tree) InvalidateRect(navigation_system_tree, NULL, TRUE);
    HWND file_lists[] = {owner_data_file_list, materialized_file_list};
    for (unsigned i = 0; i < ARRAYSIZE(file_lists); ++i) if (file_lists[i]) {
        InvalidateRect(file_lists[i], NULL, TRUE);
    }
    if (navigation_background) InvalidateRect(navigation_background, NULL, TRUE);
    if (navigation_quick_heading) InvalidateRect(navigation_quick_heading, NULL, TRUE);
    if (navigation_network_heading) InvalidateRect(navigation_network_heading, NULL, TRUE);
    if (address_bar) InvalidateRect(address_bar, NULL, TRUE);
    if (search_bar) InvalidateRect(search_bar, NULL, TRUE);
    if (search_icon_window) InvalidateRect(search_icon_window, NULL, TRUE);
    HWND preview_controls[] = {preview_heading, preview_bitmap, preview_icon, preview_name,
        preview_type, preview_size, preview_dimensions, preview_path, preview_modified,
        preview_attributes, preview_prompt, preview_open_button, preview_copy_button};
    for (unsigned i = 0; i < ARRAYSIZE(preview_controls); ++i)
        if (preview_controls[i]) InvalidateRect(preview_controls[i], NULL, TRUE);
    ExplorerTabsRefreshSystemColors(tabs);
    ExplorerStatusRefreshSystemColors(&status_bar);
    ExplorerBreadcrumbRefreshSystemColors(breadcrumb);
    if (owner) InvalidateRect(owner, NULL, TRUE);
}

static void filter_hidden_entries(void)
{
    if (show_hidden || !directory.entries) return;
    SIZE_T output = 0;
    for (SIZE_T i = 0; i < directory.count; ++i) {
        if (directory.entries[i].attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        if (output != i) directory.entries[output] = directory.entries[i];
        ++output;
    }
    directory.count = output;
}

static LPCWSTR current_location_label(void)
{
    if (recycle_view) return L"Recycle Bin";
    if (home_view) return L"Home";
    if (!directory.path[0]) return L"This PC";
    for (unsigned i = 0; i < ARRAYSIZE(quick_places); ++i)
        if (CompareStringOrdinal(directory.path, -1, quick_paths[i], -1, TRUE) == CSTR_EQUAL)
            return quick_places[i].label;
    LPCWSTR separator = wcsrchr(directory.path, L'\\');
    return separator && separator[1] ? separator + 1 : directory.path;
}

static void update_window_title(HWND w)
{
    WCHAR title[MAX_PATH + 32];
    swprintf(title, ARRAYSIZE(title), L"%ls - File Explorer", current_location_label());
    title[ARRAYSIZE(title) - 1] = 0;
    SetWindowTextW(w, title);
    if (search_bar) {
        WCHAR cue[MAX_PATH + 32];
        swprintf(cue, ARRAYSIZE(cue), L"Search in %ls", current_location_label());
        cue[ARRAYSIZE(cue) - 1] = 0;
        SendMessageW(search_bar, EM_SETCUEBANNER, TRUE, (LPARAM)cue);
    }
}

static DWORD WINAPI directory_worker(LPVOID parameter)
{
    ExplorerDirectoryJob *job = parameter;
    job->succeeded = ExplorerReadDirectoryCancelable(&job->result, job->path,
                                                      &job->cancel);
    if (!PostMessageW(job->window, WM_EXPLORER_DIRECTORY_DONE, 0, (LPARAM)job))
        InterlockedExchange(&job->completion_post_failed, TRUE);
    return 0;
}

static void cancel_directory_refresh(void)
{
    ++directory_view_generation;
    pending_directory_refresh = FALSE;
    if (active_directory_job) InterlockedExchange(&active_directory_job->cancel, TRUE);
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
    cancel_directory_refresh();
    pending_history_count = 0;
    cancel_search(w);
    if (search_bar) SetWindowTextW(search_bar, L"");
    recycle_view = FALSE;
    home_view = FALSE;
    update_directory_change_notification();
    filter_hidden_entries();
    ExplorerSortDirectory(&directory, sort_mode, sort_descending);
    if (directory.path[0] && wcscmp(previous, directory.path))
        SHAddToRecentDocs(SHARD_PATHW, directory.path);
    selection = -1;
    populate_file_list();
    layout_file_list(w);
    preview_selection = -1;
    ExplorerPreviewClear(&preview);
    set_status("");
    ExplorerStatusSetItemCount(&status_bar, directory.count);
    if (address_bar) SetWindowTextW(address_bar, directory.path[0] ? directory.path : L"This PC");
    if (breadcrumb) ExplorerBreadcrumbSetPath(breadcrumb, directory.path);
    address_edit_mode = FALSE;
    if (address_bar) ShowWindow(address_bar, SW_HIDE);
    if (breadcrumb) ShowWindow(ExplorerBreadcrumbWindow(breadcrumb), SW_SHOW);
    update_window_title(w);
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
    cancel_directory_refresh();
    cancel_search(w);
    if (search_bar) SetWindowTextW(search_bar, L"");
    recycle_view = FALSE;
    if (home_sort_override) {
        for (SIZE_T i = 1; i < recent_items.count; ++i) {
            ExplorerRecentEntry value = recent_items.entries[i];
            SIZE_T j = i;
            while (j && compare_recent_result(&recent_items.entries[j - 1], &value,
                                               sort_mode, sort_descending) > 0) {
                recent_items.entries[j] = recent_items.entries[j - 1];
                --j;
            }
            recent_items.entries[j] = value;
        }
    }
    home_view = TRUE;
    update_directory_change_notification();
    selection = -1;
    populate_home_list();
    set_status("");
    ExplorerStatusSetItemCount(&status_bar, recent_items.count);
    if (address_bar) SetWindowTextW(address_bar, EXPLORER_HOME_PATH);
    if (breadcrumb) ExplorerBreadcrumbSetPath(breadcrumb, EXPLORER_HOME_PATH);
    address_edit_mode = FALSE;
    if (address_bar) ShowWindow(address_bar, SW_HIDE);
    if (breadcrumb) ShowWindow(ExplorerBreadcrumbWindow(breadcrumb), SW_SHOW);
    update_window_title(w);
    sync_navigation_selection();
    layout_file_list(w);
    preview_selection = -1;
    update_preview_panel(w);
    update_command_bar();
    return TRUE;
}

static BOOL load_recycle_entries(void)
{
    ExplorerRecycleEntry *loaded = NULL;
    SIZE_T count = 0, capacity = 0;
    for (UINT index = 0; index < 65536; ++index) {
        ExplorerRecycleEntry entry = {0};
        HRESULT hr = Shell32RecycleQuery(NULL, TRUE, index, entry.id, entry.name,
                                         entry.original_path, &entry.bytes,
                                         &entry.attributes);
        if (FAILED(hr)) {
            if (HRESULT_CODE(hr) != ERROR_NO_MORE_FILES) {
                if (loaded) HeapFree(GetProcessHeap(), 0, loaded);
                SetLastError(HRESULT_CODE(hr));
                return FALSE;
            }
            break;
        }
        if (count == capacity) {
            SIZE_T next = capacity ? capacity * 2 : 16;
            if (next > 65536 || next > SIZE_MAX / sizeof(*loaded)) {
                if (loaded) HeapFree(GetProcessHeap(), 0, loaded);
                SetLastError(ERROR_NOT_ENOUGH_MEMORY);
                return FALSE;
            }
            ExplorerRecycleEntry *grown = loaded
                ? HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, loaded, next * sizeof(*loaded))
                : HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, next * sizeof(*loaded));
            if (!grown) {
                if (loaded) HeapFree(GetProcessHeap(), 0, loaded);
                SetLastError(ERROR_NOT_ENOUGH_MEMORY);
                return FALSE;
            }
            loaded = grown;
            capacity = next;
        }
        loaded[count++] = entry;
    }
    if (recycle_entries) HeapFree(GetProcessHeap(), 0, recycle_entries);
    recycle_entries = loaded;
    recycle_count = count;
    return TRUE;
}

static BOOL show_recycle_bin(HWND w)
{
    if (!load_recycle_entries()) {
        char message[96];
        snprintf(message, sizeof(message), "Could not read Recycle Bin (error %lu)",
                 (unsigned long)GetLastError());
        set_status(message);
        return FALSE;
    }
    cancel_directory_refresh();
    cancel_search(w);
    if (search_bar) SetWindowTextW(search_bar, L"");
    home_view = FALSE;
    recycle_view = TRUE;
    update_directory_change_notification();
    selection = -1;
    preview_selection = -1;
    ExplorerPreviewClear(&preview);
    populate_recycle_list();
    layout_file_list(w);
    set_status("");
    ExplorerStatusSetItemCount(&status_bar, recycle_count);
    if (address_bar) SetWindowTextW(address_bar, L"Recycle Bin");
    if (breadcrumb) ExplorerBreadcrumbSetPath(breadcrumb, EXPLORER_RECYCLE_PATH);
    address_edit_mode = FALSE;
    if (address_bar) ShowWindow(address_bar, SW_HIDE);
    if (breadcrumb) ShowWindow(ExplorerBreadcrumbWindow(breadcrumb), SW_SHOW);
    update_window_title(w);
    sync_navigation_selection();
    update_preview_panel(w);
    update_command_bar();
    return TRUE;
}

static void restore_selected_recycle_items(HWND w)
{
    if (!recycle_view || !file_list) return;
    UINT restored = 0, failed = 0;
    int row = -1;
    while ((row = (int)SendMessageW(file_list, LVM_GETNEXTITEM, (WPARAM)row,
                                    LVNI_SELECTED)) >= 0) {
        if ((SIZE_T)row >= recycle_count) { ++failed; continue; }
        HRESULT hr = Shell32RecycleRestore(recycle_entries[row].id, NULL);
        if (SUCCEEDED(hr)) ++restored;
        else ++failed;
    }
    if (!restored && !failed) return;
    if (!show_recycle_bin(w)) {
        set_status("Items restored, but the Recycle Bin view could not be refreshed");
        return;
    }
    if (failed) set_status(restored ? "Some items could not be restored" :
                                     "Could not restore the selected items");
    else {
        char message[64];
        snprintf(message, sizeof(message), "Restored %u item%s", restored,
                 restored == 1 ? "" : "s");
        set_status(message);
    }
}

static void restore_recycle_row(HWND w, int row)
{
    if (!recycle_view || row < 0 || (SIZE_T)row >= recycle_count) return;
    HRESULT hr = Shell32RecycleRestore(recycle_entries[row].id, NULL);
    if (FAILED(hr)) {
        set_status("Could not restore the selected item");
        return;
    }
    if (!show_recycle_bin(w)) {
        set_status("Item restored, but the Recycle Bin view could not be refreshed");
        return;
    }
    set_status("Item restored");
}

static void empty_recycle_bin(HWND w, BOOL confirm)
{
    if (confirm && MessageBoxW(w, L"Permanently delete all items in the Recycle Bin?",
                               L"Empty Recycle Bin", MB_YESNO | MB_ICONWARNING |
                               MB_DEFBUTTON2) != IDYES) return;
    HRESULT hr = SHEmptyRecycleBinW(w, NULL, SHERB_NOCONFIRMATION);
    if (FAILED(hr)) {
        set_status("Could not empty Recycle Bin");
        return;
    }
    if (!show_recycle_bin(w)) {
        set_status("Recycle Bin emptied, but the view could not be refreshed");
        return;
    }
    set_status("Recycle Bin emptied");
}

static void apply_directory_refresh(HWND w, const WCHAR *selected)
{
    filter_hidden_entries();
    if (!ExplorerSortDirectory(&directory, sort_mode, sort_descending))
        set_status("Could not sort the folder items");
    selection = -1;
    if (selected && selected[0]) {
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
    update_directory_change_notification();
}

static void refresh_directory(HWND w)
{
    if (recycle_view) {
        show_recycle_bin(w);
        return;
    }
    if (search_view) {
        start_search(w);
        return;
    }
    if (home_view) {
        show_home(w);
        return;
    }
    WCHAR selected[MAX_PATH] = L"";
    if (!selected_path(selected)) selected[0] = 0;
    if (active_directory_job) {
        pending_directory_refresh = TRUE;
        return;
    }
    ExplorerDirectoryJob *job = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                           sizeof(*job));
    if (!job) {
        set_status("Could not start folder refresh");
        return;
    }
    job->window = w;
    lstrcpynW(job->path, directory.path, MAX_PATH);
    lstrcpynW(job->selected, selected, MAX_PATH);
    job->view_generation = directory_view_generation;
    job->thread = CreateThread(NULL, 0, directory_worker, job, 0, NULL);
    if (!job->thread) {
        HeapFree(GetProcessHeap(), 0, job);
        set_status("Could not start folder refresh");
        return;
    }
    register_directory_job(job);
    active_directory_job = job;
    set_status("Refreshing folder...");
}

static BOOL begin_directory_navigation(HWND w, const WCHAR *path, BOOL remember)
{
    if (!path || wcslen(path) >= MAX_PATH) return FALSE;
    pending_history_count = 0;
    ExplorerDirectoryJob *job = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                           sizeof(*job));
    if (!job) {
        set_status("Could not start folder navigation");
        return FALSE;
    }
    cancel_directory_refresh();
    cancel_search(w);
    if (active_directory_job) InterlockedExchange(&active_directory_job->cancel, TRUE);
    job->window = w;
    lstrcpynW(job->path, path, MAX_PATH);
    job->view_generation = directory_view_generation;
    job->navigation = TRUE;
    job->remember_navigation = remember;
    job->from_address_edit = address_edit_mode;
    if (job->from_address_edit && address_bar)
        GetWindowTextW(address_bar, job->attempted_address, ARRAYSIZE(job->attempted_address));
    job->thread = CreateThread(NULL, 0, directory_worker, job, 0, NULL);
    if (!job->thread) {
        HeapFree(GetProcessHeap(), 0, job);
        set_status("Could not start folder navigation");
        return FALSE;
    }
    register_directory_job(job);
    active_directory_job = job;
    pending_directory_refresh = FALSE;
    if (search_bar) SetWindowTextW(search_bar, L"");
    set_status("Opening folder...");
    return TRUE;
}

static BOOL begin_history_navigation(HWND w, BOOL forward)
{
    WCHAR target[MAX_PATH];
    ULONGLONG token = 0;
    BOOL began = forward
        ? ExplorerTabsBeginForward(tabs, &token, target)
        : ExplorerTabsBeginBack(tabs, &token, target);
    if (!began) return FALSE;
    if (CompareStringOrdinal(target, -1, EXPLORER_HOME_PATH, -1, TRUE) == CSTR_EQUAL ||
        CompareStringOrdinal(target, -1, EXPLORER_RECYCLE_PATH, -1, TRUE) == CSTR_EQUAL) {
        ExplorerTabsCancelHistoryNavigation(tabs, token);
        return forward ? ExplorerTabsForward(tabs) : ExplorerTabsBack(tabs);
    }
    ExplorerDirectoryJob *job = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                           sizeof(*job));
    if (!job) {
        ExplorerTabsCancelHistoryNavigation(tabs, token);
        set_status("Could not start folder navigation");
        return FALSE;
    }
    cancel_directory_refresh();
    cancel_search(w);
    if (active_directory_job) InterlockedExchange(&active_directory_job->cancel, TRUE);
    job->window = w;
    lstrcpynW(job->path, target, MAX_PATH);
    job->view_generation = directory_view_generation;
    job->navigation = TRUE;
    job->history_navigation = TRUE;
    job->history_token = token;
    job->thread = CreateThread(NULL, 0, directory_worker, job, 0, NULL);
    if (!job->thread) {
        ExplorerTabsCancelHistoryNavigation(tabs, token);
        HeapFree(GetProcessHeap(), 0, job);
        set_status("Could not start folder navigation");
        return FALSE;
    }
    register_directory_job(job);
    active_directory_job = job;
    pending_directory_refresh = FALSE;
    if (search_bar) SetWindowTextW(search_bar, L"");
    set_status("Opening folder...");
    return TRUE;
}

static BOOL begin_tab_selection(HWND w, int target_index)
{
    WCHAR target[MAX_PATH];
    ULONGLONG token = 0;
    if (!ExplorerTabsBeginSelect(tabs, target_index, &token, target)) return FALSE;
    pending_history_count = 0;
    cancel_directory_refresh();
    cancel_search(w);
    if (active_directory_job) InterlockedExchange(&active_directory_job->cancel, TRUE);

    BOOL shown = FALSE;
    if (CompareStringOrdinal(target, -1, EXPLORER_HOME_PATH, -1, TRUE) == CSTR_EQUAL)
        shown = show_home(w);
    else if (CompareStringOrdinal(target, -1, EXPLORER_RECYCLE_PATH, -1, TRUE) == CSTR_EQUAL)
        shown = show_recycle_bin(w);
    if (shown) {
        if (!ExplorerTabsCommitSelect(tabs, token)) {
            ExplorerTabsCancelSelect(tabs, token);
            return FALSE;
        }
        update_window_title(w);
        update_command_bar();
        return TRUE;
    }
    if (CompareStringOrdinal(target, -1, EXPLORER_HOME_PATH, -1, TRUE) == CSTR_EQUAL ||
        CompareStringOrdinal(target, -1, EXPLORER_RECYCLE_PATH, -1, TRUE) == CSTR_EQUAL) {
        ExplorerTabsCancelSelect(tabs, token);
        return FALSE;
    }

    ExplorerDirectoryJob *job = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                           sizeof(*job));
    if (!job) {
        ExplorerTabsCancelSelect(tabs, token);
        set_status("Could not start folder selection");
        return FALSE;
    }
    job->window = w;
    lstrcpynW(job->path, target, MAX_PATH);
    job->view_generation = directory_view_generation;
    job->navigation = TRUE;
    job->selection_navigation = TRUE;
    job->selection_token = token;
    job->thread = CreateThread(NULL, 0, directory_worker, job, 0, NULL);
    if (!job->thread) {
        ExplorerTabsCancelSelect(tabs, token);
        HeapFree(GetProcessHeap(), 0, job);
        set_status("Could not start folder selection");
        return FALSE;
    }
    register_directory_job(job);
    active_directory_job = job;
    pending_directory_refresh = FALSE;
    if (search_bar) SetWindowTextW(search_bar, L"");
    set_status("Opening folder...");
    return TRUE;
}

static BOOL apply_directory_navigation(HWND w, ExplorerDirectoryJob *job)
{
    WCHAR previous[MAX_PATH];
    lstrcpynW(previous, directory.path, MAX_PATH);
    BOOL committed = job->selection_navigation
        ? ExplorerTabsCommitSelect(tabs, job->selection_token)
        : job->history_navigation
            ? ExplorerTabsCommitHistoryNavigation(tabs, job->history_token)
            : ExplorerTabsSetCurrentPath(tabs, job->result.path, job->remember_navigation);
    if (!committed) {
        set_status("Could not update folder history");
        return FALSE;
    }
    ExplorerFreeDirectory(&directory);
    directory = job->result;
    memset(&job->result, 0, sizeof(job->result));
    recycle_view = FALSE;
    home_view = FALSE;
    update_directory_change_notification();
    filter_hidden_entries();
    ExplorerSortDirectory(&directory, sort_mode, sort_descending);
    if (directory.path[0] && wcscmp(previous, directory.path))
        SHAddToRecentDocs(SHARD_PATHW, directory.path);
    selection = -1;
    populate_file_list();
    layout_file_list(w);
    preview_selection = -1;
    ExplorerPreviewClear(&preview);
    set_status("");
    ExplorerStatusSetItemCount(&status_bar, directory.count);
    if (address_bar) SetWindowTextW(address_bar, directory.path[0] ? directory.path : L"This PC");
    if (breadcrumb) ExplorerBreadcrumbSetPath(breadcrumb, directory.path);
    address_edit_mode = FALSE;
    if (address_bar) ShowWindow(address_bar, SW_HIDE);
    if (breadcrumb) ShowWindow(ExplorerBreadcrumbWindow(breadcrumb), SW_SHOW);
    update_window_title(w);
    sync_navigation_selection();
    update_preview_panel(w);
    update_command_bar();
    return TRUE;
}

static void finish_directory_refresh(HWND w, ExplorerDirectoryJob *job)
{
    if (!job) return;
    if (job->thread) CloseHandle(job->thread);
    BOOL current = job == active_directory_job;
    if (current) active_directory_job = NULL;
    BOOL was_history_navigation = job->history_navigation;
    BOOL navigation_committed = FALSE;
    BOOL apply = current && job->succeeded &&
        InterlockedCompareExchange(&job->cancel, 0, 0) == 0 &&
        job->view_generation == directory_view_generation &&
        (!job->history_navigation ||
         ExplorerTabsIsNavigationTokenCurrent(tabs, job->history_token)) &&
        (!job->selection_navigation ||
         ExplorerTabsIsSelectionTokenCurrent(tabs, job->selection_token)) &&
        (job->navigation || (!home_view && !search_view && !recycle_view &&
         CompareStringOrdinal(job->path, -1, directory.path, -1, TRUE) == CSTR_EQUAL));
    if (apply && job->navigation) {
        navigation_committed = apply_directory_navigation(w, job);
        if (!navigation_committed) {
            /* Keep the committed tab and the displayed folder unchanged. */
            if (address_bar)
                SetWindowTextW(address_bar, directory.path[0] ? directory.path : L"This PC");
        }
    } else if (apply) {
        ExplorerFreeDirectory(&directory);
        directory = job->result;
        memset(&job->result, 0, sizeof(job->result));
        set_status("");
        apply_directory_refresh(w, job->selected);
    } else if (current && InterlockedCompareExchange(&job->cancel, 0, 0) == 0 && !job->succeeded &&
               job->view_generation == directory_view_generation &&
               (job->navigation || (!home_view && !search_view && !recycle_view &&
                CompareStringOrdinal(job->path, -1, directory.path, -1, TRUE) == CSTR_EQUAL))) {
        char message[96];
        snprintf(message, sizeof(message), job->navigation
                 ? "Could not open the folder (error %lu)"
                 : "Could not refresh the folder (error %lu)",
                 (unsigned long)job->result.error);
        set_status(message);
        if (job->navigation && breadcrumb)
            ExplorerBreadcrumbSetPath(breadcrumb, directory.path);
        if (job->navigation && job->from_address_edit && address_bar) {
            SetWindowTextW(address_bar, job->attempted_address);
            address_edit_mode = TRUE;
            ShowWindow(address_bar, SW_SHOW);
            if (breadcrumb) ShowWindow(ExplorerBreadcrumbWindow(breadcrumb), SW_HIDE);
        }
    }
    if (job->history_navigation)
        ExplorerTabsCancelHistoryNavigation(tabs, job->history_token);
    if (job->selection_navigation)
        ExplorerTabsCancelSelect(tabs, job->selection_token);
    unregister_directory_job(job);
    ExplorerFreeDirectory(&job->result);
    HeapFree(GetProcessHeap(), 0, job);
    BOOL started_history_followup = FALSE;
    if (current && was_history_navigation) {
        if (navigation_committed && pending_history_count) {
            /* Home and Recycle Bin history entries complete synchronously. Keep
             * consuming those entries until a filesystem navigation starts a
             * worker, otherwise the remaining rapid key presses get stranded. */
            while (navigation_committed && pending_history_count) {
                BOOL next_forward = pending_history_directions[0];
                BOOL refresh_after_history = pending_directory_refresh;
                --pending_history_count;
                if (pending_history_count)
                    memmove(pending_history_directions, pending_history_directions + 1,
                            pending_history_count * sizeof(pending_history_directions[0]));
                BOOL accepted = begin_history_navigation(w, next_forward);
                if (!accepted) {
                    navigation_committed = FALSE;
                    break;
                }
                started_history_followup = active_directory_job != NULL;
                if (started_history_followup) {
                    pending_directory_refresh = refresh_after_history;
                    break;
                }
                /* The virtual destination was applied synchronously. Continue
                 * draining the queue against the newly committed tab history. */
            }
        }
        if (!started_history_followup) pending_history_count = 0;
    }
    if (current && !started_history_followup && pending_directory_refresh) {
        pending_directory_refresh = FALSE;
        refresh_directory(w);
    }
}

static BOOL tab_navigate(void *context, LPCWSTR path)
{
    if (CompareStringOrdinal(path, -1, EXPLORER_HOME_PATH, -1, TRUE) == CSTR_EQUAL)
        return show_home((HWND)context);
    if (CompareStringOrdinal(path, -1, EXPLORER_RECYCLE_PATH, -1, TRUE) == CSTR_EQUAL)
        return show_recycle_bin((HWND)context);
    if (tabs_initializing)
        return begin_directory_navigation((HWND)context, path, FALSE);
    return show_directory((HWND)context, path);
}

static BOOL breadcrumb_navigate(void *context, LPCWSTR path)
{
    return navigate((HWND)context, path, true) ? TRUE : FALSE;
}

static bool navigate(HWND w, const WCHAR *path, bool remember)
{
    BOOL result;
    if (CompareStringOrdinal(path, -1, EXPLORER_HOME_PATH, -1, TRUE) == CSTR_EQUAL)
        result = remember ? ExplorerTabsNavigate(tabs, path) : show_home(w);
    else if (CompareStringOrdinal(path, -1, EXPLORER_RECYCLE_PATH, -1, TRUE) == CSTR_EQUAL)
        result = remember ? ExplorerTabsNavigate(tabs, path) : show_recycle_bin(w);
    else if (remember)
        result = begin_directory_navigation(w, path, TRUE);
    else result = begin_directory_navigation(w, path, FALSE);
    update_command_bar();
    return result != FALSE;
}

static void back(HWND w)
{
    if (active_directory_job && active_directory_job->history_navigation) {
        if (pending_history_count < EXPLORER_HISTORY_QUEUE_LIMIT)
            pending_history_directions[pending_history_count++] = FALSE;
        else set_status("Navigation queue is full");
        update_command_bar();
        return;
    }
    begin_history_navigation(w, FALSE);
    update_command_bar();
}

static void forward(HWND w)
{
    if (active_directory_job && active_directory_job->history_navigation) {
        if (pending_history_count < EXPLORER_HISTORY_QUEUE_LIMIT)
            pending_history_directions[pending_history_count++] = TRUE;
        else set_status("Navigation queue is full");
        update_command_bar();
        return;
    }
    begin_history_navigation(w, TRUE);
    update_command_bar();
}

static void up(HWND w)
{
    if (recycle_view) {
        navigate(w, L"", true);
        return;
    }
    if (home_view) {
        if (search_view) show_home(w);
        else navigate(w, L"", true);
        return;
    }
    WCHAR parent[MAX_PATH];
    wcscpy(parent, directory.path);
    ExplorerParentPath(parent);
    navigate(w, parent, true);
}

static bool selected_path(WCHAR path[MAX_PATH])
{
    int row = selection >= 0 ? selection : focused_or_selected_row();
    return selected_path_at(row, path);
}

static bool selected_path_at(int row, WCHAR path[MAX_PATH])
{
    if (row < 0) return false;
    if (recycle_view) return false;
    if (search_view)
        return (SIZE_T)row < search_results.count &&
               lstrcpynW(path, search_results.results[row].path, MAX_PATH) != NULL;
    if (home_view)
        return (SIZE_T)row < recent_items.count &&
               lstrcpynW(path, recent_items.entries[row].path, MAX_PATH) != NULL;
    return (SIZE_T)row < directory.count &&
           ExplorerJoinPath(path, directory.path, directory.entries[row].name);
}

static int focused_or_selected_row(void)
{
    if (!file_list) return -1;
    int row = (int)SendMessageW(file_list, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_FOCUSED);
    if (row < 0 || !(SendMessageW(file_list, LVM_GETITEMSTATE, row, LVIS_SELECTED) & LVIS_SELECTED))
        row = (int)SendMessageW(file_list, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    return row;
}

static BOOL collect_selected_paths(WCHAR (**paths)[MAX_PATH], UINT *count)
{
    if (!paths || !count || !file_list) return FALSE;
    *paths = NULL;
    *count = 0;
    UINT selected_count = 0;
    int row = -1;
    while ((row = (int)SendMessageW(file_list, LVM_GETNEXTITEM, (WPARAM)row,
                                    LVNI_SELECTED)) >= 0) {
        if (++selected_count > EXPLORER_SELECTION_LIMIT) {
            set_status("Select at most 512 items for this operation");
            return FALSE;
        }
    }
    if (!selected_count || selected_count > SIZE_MAX / sizeof(WCHAR[MAX_PATH])) return FALSE;
    WCHAR (*result)[MAX_PATH] = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                          (SIZE_T)selected_count * sizeof(*result));
    if (!result) return FALSE;
    UINT index = 0;
    row = -1;
    while ((row = (int)SendMessageW(file_list, LVM_GETNEXTITEM, (WPARAM)row,
                                    LVNI_SELECTED)) >= 0) {
        if (index >= selected_count || !selected_path_at(row, result[index])) {
            HeapFree(GetProcessHeap(), 0, result);
            return FALSE;
        }
        ++index;
    }
    if (index != selected_count) {
        HeapFree(GetProcessHeap(), 0, result);
        return FALSE;
    }
    *paths = result;
    *count = selected_count;
    return TRUE;
}

static void open_item(HWND w)
{
    int row = focused_or_selected_row();
    if (recycle_view) {
        restore_recycle_row(w, row);
        return;
    }
    WCHAR path[MAX_PATH];
    if (!selected_path_at(row, path)) return;
    DWORD attributes = search_view ? search_results.results[row].entry.attributes :
                       home_view ? recent_items.entries[row].attributes :
                                   directory.entries[row].attributes;
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
        navigate(w, path, true);
        return;
    }
    WCHAR working_directory[MAX_PATH];
    if (lstrcpynW(working_directory, path, MAX_PATH)) ExplorerParentPath(working_directory);
    SHELLEXECUTEINFOW open = {.cbSize = sizeof(open), .hwnd = w, .lpVerb = L"open", .lpFile = path,
                             .lpDirectory = working_directory, .nShow = SW_SHOWNORMAL};
    if (ShellExecuteExW(&open) || GetLastError() == ERROR_CANCELLED) return;
    if (GetLastError() == ERROR_NO_ASSOCIATION) {
        open.lpVerb = L"edit";
        if (ShellExecuteExW(&open)) return;
    }
    set_status("Could not open the file");
}

static void create_item(HWND w, bool folder)
{
    if (home_view || search_view || recycle_view || !directory.path[0]) return;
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
    if (recycle_view) return;
    WCHAR (*paths)[MAX_PATH] = NULL;
    UINT count = 0;
    if (!collect_selected_paths(&paths, &count)) return;
    if (!OpenClipboard(w)) {
        HeapFree(GetProcessHeap(), 0, paths);
        return;
    }
    SIZE_T chars = 1; /* final NUL after the per-path terminators */
    for (UINT i = 0; i < count; ++i) {
        SIZE_T length = wcslen(paths[i]);
        if (length >= MAX_PATH || chars > SIZE_MAX - length - 1) {
            HeapFree(GetProcessHeap(), 0, paths);
            CloseClipboard();
            set_status("Selected paths are too large for the clipboard");
            return;
        }
        chars += length + 1;
    }
    if (chars > (SIZE_MAX - sizeof(DROPFILES)) / sizeof(WCHAR)) {
        HeapFree(GetProcessHeap(), 0, paths);
        CloseClipboard();
        set_status("Selected paths are too large for the clipboard");
        return;
    }
    SIZE_T bytes = sizeof(DROPFILES) + chars * sizeof(WCHAR);
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    DROPFILES *drop = data ? GlobalLock(data) : NULL;
    HGLOBAL effect_data = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    DWORD format = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    if (drop) {
        *drop = (DROPFILES){ .pFiles = sizeof(*drop), .fWide = TRUE };
        WCHAR *file_names = (WCHAR *)(drop + 1);
        for (UINT i = 0; i < count; ++i) {
            SIZE_T length = wcslen(paths[i]);
            memcpy(file_names, paths[i], (length + 1) * sizeof(WCHAR));
            file_names += length + 1;
        }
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
    HeapFree(GetProcessHeap(), 0, paths);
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
    if (recycle_view || home_view || search_view || !directory.path[0]) return;
    if (home_view || search_view || !directory.path[0] || !OpenClipboard(w)) return;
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
    if (recycle_view || home_view || search_view || !directory.path[0]) return;
    if (home_view || search_view || !directory.path[0]) return;
    /* SHFileOperation needs a double-NUL source list. Keep two spare WCHARs
     * even when the file picker accepts the longest MAX_PATH-sized string. */
    WCHAR source[MAX_PATH + 2] = L"";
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

static BOOL create_navigation_bar(HWND w)
{
    navigation_bar = CreateWindowExW(0, TOOLBARCLASSNAMEW, NULL,
                                     WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT | TBSTYLE_LIST,
                                     0, 0, 0, 0, w, NULL, GetModuleHandleW(NULL), NULL);
    if (!navigation_bar) return FALSE;
    SendMessageW(navigation_bar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    SetWindowTheme(navigation_bar, NULL, L"Explorer::Toolbar;Toolbar");
    static const WCHAR labels[] = L"‹\0›\0↑\0↻\0";
    int first_string = (int)SendMessageW(navigation_bar, TB_ADDSTRINGW, 0, (LPARAM)labels);
    if (first_string < 0) {
        DestroyWindow(navigation_bar);
        navigation_bar = NULL;
        return FALSE;
    }
    static const int ids[] = {CMD_EXPLORER_BACK, CMD_EXPLORER_FORWARD,
                              CMD_EXPLORER_UP, CMD_EXPLORER_REFRESH};
    TBBUTTON buttons[ARRAYSIZE(ids)];
    memset(buttons, 0, sizeof(buttons));
    for (int i = 0; i < ARRAYSIZE(ids); ++i) {
        buttons[i].iBitmap = I_IMAGENONE;
        buttons[i].idCommand = ids[i];
        buttons[i].fsState = TBSTATE_ENABLED;
        buttons[i].fsStyle = BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT;
        buttons[i].iString = first_string + i;
    }
    if (!SendMessageW(navigation_bar, TB_ADDBUTTONSW, ARRAYSIZE(buttons), (LPARAM)buttons)) {
        DestroyWindow(navigation_bar);
        navigation_bar = NULL;
        return FALSE;
    }
    /* Fixed cells keep later glyphs from drifting right as the toolbar
     * measures the different Unicode advances of these symbols. */
    static const int button_widths[] = {43, 39, 42, 43};
    for (int i = 0; i < ARRAYSIZE(ids); ++i) {
        TBBUTTONINFOW info = {.cbSize = sizeof(info), .dwMask = TBIF_SIZE,
                              .cx = (WORD)px(button_widths[i])};
        SendMessageW(navigation_bar, TB_SETBUTTONINFOW, ids[i], (LPARAM)&info);
    }
    SendMessageW(navigation_bar, TB_SETINDENT, px(35), 0);
    return TRUE;
}

static BOOL create_command_bar(HWND w)
{
    command_bar = CreateWindowExW(0, TOOLBARCLASSNAMEW, NULL,
                                  WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT | TBSTYLE_LIST | TBSTYLE_TOOLTIPS,
                                  0, 0, 0, 0, w, (HMENU)(INT_PTR)99,
                                  GetModuleHandleW(NULL), NULL);
    if (!command_bar) return FALSE;
    SendMessageW(command_bar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    SetWindowTheme(command_bar, NULL, L"Explorer::Toolbar;Toolbar");
    static const WCHAR labels[] =
        L"New\0Cut\0Copy\0Paste\0Rename\0Delete\0Sort\0View\0";
    int first_string = (int)SendMessageW(command_bar, TB_ADDSTRINGW, 0, (LPARAM)labels);
    if (first_string < 0) {
        DestroyWindow(command_bar);
        command_bar = NULL;
        return FALSE;
    }
    int stock_image_indexes[] = {I_IMAGENONE, I_IMAGENONE, I_IMAGENONE,
                                 I_IMAGENONE, I_IMAGENONE, I_IMAGENONE};
    command_images = ImageList_Create(px(16), px(16), ILC_COLOR32 | ILC_MASK, 6, 0);
    if (command_images) {
        static const struct { int command; SHSTOCKICONID icon; } stock_icons[] = {
            {CMD_EXPLORER_RENAME, SIID_RENAME},
            {CMD_EXPLORER_DELETE, SIID_DELETE},
            {CMD_EXPLORER_NEW_MENU, SIID_NOVA_PLUS},
            {CMD_EXPLORER_CUT, SIID_NOVA_CUT},
            {CMD_EXPLORER_COPY, SIID_NOVA_COPY},
            {CMD_EXPLORER_PASTE, SIID_NOVA_PASTE},
        };
        for (unsigned i = 0; i < ARRAYSIZE(stock_icons); ++i) {
            SHSTOCKICONINFO info = {.cbSize = sizeof(info)};
            if (SUCCEEDED(SHGetStockIconInfo(stock_icons[i].icon,
                                              SHGSI_ICON | SHGSI_SMALLICON, &info)) && info.hIcon) {
                stock_image_indexes[i] = ImageList_AddIcon(command_images, info.hIcon);
                DestroyIcon(info.hIcon);
            }
        }
        SendMessageW(command_bar, TB_SETIMAGELIST, 0, (LPARAM)command_images);
    }
    const struct { int command, image, string; BYTE style; } entries[] = {
        {CMD_EXPLORER_NEW_MENU, stock_image_indexes[2], 0, BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT | BTNS_DROPDOWN},
        {0, 0, 0, BTNS_SEP},
        {CMD_EXPLORER_CUT, stock_image_indexes[3], 1, BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT},
        {CMD_EXPLORER_COPY, stock_image_indexes[4], 2, BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT},
        {CMD_EXPLORER_PASTE, stock_image_indexes[5], 3, BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT},
        {CMD_EXPLORER_RENAME, stock_image_indexes[0], 4, BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT},
        {CMD_EXPLORER_DELETE, stock_image_indexes[1], 5, BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT},
        {0, 0, 0, BTNS_SEP},
        {CMD_EXPLORER_SORT, I_IMAGENONE, 6, BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT | BTNS_DROPDOWN},
        {CMD_EXPLORER_VIEW, I_IMAGENONE, 7, BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT | BTNS_DROPDOWN},
    };
    TBBUTTON buttons[ARRAYSIZE(entries)];
    memset(buttons, 0, sizeof(buttons));
    for (int i = 0; i < ARRAYSIZE(entries); ++i) {
        buttons[i].iBitmap = command_images && entries[i].image >= 0 ? entries[i].image : I_IMAGENONE;
        buttons[i].idCommand = entries[i].command;
        buttons[i].fsState = TBSTATE_ENABLED;
        buttons[i].fsStyle = entries[i].style;
        buttons[i].iString = entries[i].style == BTNS_SEP ? 0 : first_string + entries[i].string;
    }
    SendMessageW(command_bar, TB_SETEXTENDEDSTYLE, TBSTYLE_EX_DRAWDDARROWS,
                 TBSTYLE_EX_DRAWDDARROWS);
    if (!SendMessageW(command_bar, TB_ADDBUTTONSW, ARRAYSIZE(buttons), (LPARAM)buttons)) {
        DestroyWindow(command_bar);
        command_bar = NULL;
        if (command_images) ImageList_Destroy(command_images);
        command_images = NULL;
        return FALSE;
    }
    update_command_bar();
    return TRUE;
}

static BOOL create_command_end_bar(HWND w)
{
    command_end_bar = CreateWindowExW(0, TOOLBARCLASSNAMEW, NULL,
        WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT | TBSTYLE_LIST | TBSTYLE_TOOLTIPS,
        0, 0, 0, 0, w, NULL, GetModuleHandleW(NULL), NULL);
    if (!command_end_bar) return FALSE;
    SendMessageW(command_end_bar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    SetWindowTheme(command_end_bar, NULL, L"Explorer::Toolbar;Toolbar");
    TBMETRICS metrics = {.cbSize = sizeof(metrics), .dwMask = TBMF_BUTTONSPACING,
                         .cxButtonSpacing = px(12), .cyButtonSpacing = 0};
    SendMessageW(command_end_bar, TB_SETMETRICS, 0, (LPARAM)&metrics);
    command_end_images = ImageList_Create(px(16), px(16), ILC_COLOR32 | ILC_MASK, 2, 0);
    if (command_end_images) {
        static const SHSTOCKICONID icons[] = {SIID_NOVA_MENU, SIID_NOVA_MORE};
        for (unsigned i = 0; i < ARRAYSIZE(icons); ++i) {
            SHSTOCKICONINFO icon = {.cbSize = sizeof(icon)};
            if (SUCCEEDED(SHGetStockIconInfo(icons[i],
                                             SHGSI_ICON | SHGSI_SMALLICON, &icon)) && icon.hIcon) {
                ImageList_AddIcon(command_end_images, icon.hIcon);
                DestroyIcon(icon.hIcon);
            }
        }
        if (ImageList_GetImageCount(command_end_images) == ARRAYSIZE(icons))
            SendMessageW(command_end_bar, TB_SETIMAGELIST, 0, (LPARAM)command_end_images);
        else {
            ImageList_Destroy(command_end_images);
            command_end_images = NULL;
        }
    }
    static const WCHAR labels[] = L"Details\0";
    int first = (int)SendMessageW(command_end_bar, TB_ADDSTRINGW, 0, (LPARAM)labels);
    if (first < 0) return FALSE;
    TBBUTTON buttons[2] = {
        {.iBitmap = command_end_images ? 0 : I_IMAGENONE,
         .idCommand = CMD_EXPLORER_VIEW_DETAILS,
         .fsState = TBSTATE_ENABLED, .fsStyle = BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT,
         .iString = first},
        {.iBitmap = command_end_images ? 1 : I_IMAGENONE, .idCommand = CMD_EXPLORER_MORE,
         .fsState = TBSTATE_ENABLED, .fsStyle = BTNS_BUTTON | BTNS_AUTOSIZE,
         .iString = -1},
    };
    if (!SendMessageW(command_end_bar, TB_ADDBUTTONSW, ARRAYSIZE(buttons),
                      (LPARAM)buttons)) return FALSE;
    return TRUE;
}

static BOOL create_view_switch_bar(HWND w)
{
    view_switch_bar = CreateWindowExW(0, TOOLBARCLASSNAMEW, NULL,
        WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT,
        0, 0, 0, 0, w, NULL, GetModuleHandleW(NULL), NULL);
    if (!view_switch_bar) return FALSE;
    SetWindowTheme(view_switch_bar, NULL, L"Explorer::Toolbar;Toolbar");
    SendMessageW(view_switch_bar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    view_switch_images = ImageList_Create(px(16), px(16), ILC_COLOR32 | ILC_MASK, 2, 0);
    if (!view_switch_images) return FALSE;
    static const SHSTOCKICONID view_icons[] = {
        SIID_NOVA_VIEW_LIST, SIID_NOVA_VIEW_DETAILS,
    };
    for (unsigned i = 0; i < ARRAYSIZE(view_icons); ++i) {
        SHSTOCKICONINFO icon = {.cbSize = sizeof(icon)};
        if (SUCCEEDED(SHGetStockIconInfo(view_icons[i], SHGSI_ICON | SHGSI_SMALLICON, &icon)) &&
            icon.hIcon) {
            ImageList_AddIcon(view_switch_images, icon.hIcon);
            DestroyIcon(icon.hIcon);
        }
    }
    if (ImageList_GetImageCount(view_switch_images) != ARRAYSIZE(view_icons)) {
        ImageList_Destroy(view_switch_images);
        view_switch_images = NULL;
        return FALSE;
    }
    SendMessageW(view_switch_bar, TB_SETIMAGELIST, 0, (LPARAM)view_switch_images);
    TBBUTTON buttons[2] = {
        {.iBitmap = 0, .idCommand = CMD_EXPLORER_VIEW_LIST,
         .fsState = TBSTATE_ENABLED, .fsStyle = BTNS_BUTTON | BTNS_CHECKGROUP,
         .iString = -1},
        {.iBitmap = 1, .idCommand = CMD_EXPLORER_VIEW_DETAILS,
         .fsState = TBSTATE_ENABLED, .fsStyle = BTNS_BUTTON | BTNS_CHECKGROUP,
         .iString = -1},
    };
    if (!SendMessageW(view_switch_bar, TB_ADDBUTTONSW, ARRAYSIZE(buttons), (LPARAM)buttons))
        return FALSE;
    SendMessageW(view_switch_bar, TB_SETBUTTONSIZE, 0,
                 MAKELONG(px(29), px(24)));
    SendMessageW(view_switch_bar, TB_GETMAXSIZE, 0, (LPARAM)&view_switch_size);
    view_switch_size.cx += px(8);
    SendMessageW(view_switch_bar, TB_CHECKBUTTON, CMD_EXPLORER_VIEW_DETAILS, TRUE);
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
    if (CompareStringOrdinal(path, -1, L"Recycle Bin", -1, TRUE) == CSTR_EQUAL)
        lstrcpynW(path, EXPLORER_RECYCLE_PATH, ARRAYSIZE(path));
    if (CompareStringOrdinal(path, -1, L"This PC", -1, TRUE) == CSTR_EQUAL) path[0] = 0;
    if (!home_view && !recycle_view &&
        CompareStringOrdinal(path, -1, directory.path, -1, TRUE) == CSTR_EQUAL) {
        SetWindowTextW(address_bar, directory.path[0] ? directory.path : L"This PC");
        address_edit_mode = FALSE;
        ShowWindow(address_bar, SW_HIDE);
        if (breadcrumb) ShowWindow(ExplorerBreadcrumbWindow(breadcrumb), SW_SHOW);
        return;
    }
    BOOL filesystem_path = CompareStringOrdinal(path, -1, EXPLORER_HOME_PATH, -1, TRUE) != CSTR_EQUAL &&
                           CompareStringOrdinal(path, -1, EXPLORER_RECYCLE_PATH, -1, TRUE) != CSTR_EQUAL;
    if (!navigate(w, path, true))
        SetWindowTextW(address_bar, directory.path[0] ? directory.path : L"This PC");
    else if (filesystem_path) {
        /* Keep the requested text visible until the background enumeration
         * succeeds; failure leaves the user able to correct the path. */
        address_edit_mode = TRUE;
        ShowWindow(address_bar, SW_SHOW);
        if (breadcrumb) ShowWindow(ExplorerBreadcrumbWindow(breadcrumb), SW_HIDE);
    }
    else {
        address_edit_mode = FALSE;
        ShowWindow(address_bar, SW_HIDE);
        if (breadcrumb) ShowWindow(ExplorerBreadcrumbWindow(breadcrumb), SW_SHOW);
    }
}

static LRESULT CALLBACK address_bar_keys(HWND h, UINT msg, WPARAM wp, LPARAM lp,
                                         UINT_PTR subclass, DWORD_PTR parent)
{
    (void)lp;
    (void)subclass;
    if (is_alt_up(msg, wp)) return SendMessageW((HWND)parent, msg, wp, lp);
    if (msg == WM_KEYDOWN && wp == VK_RETURN) {
        SendMessageW((HWND)parent, WM_EXPLORER_GOTO_ADDRESS, 0, 0);
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == VK_TAB && GetKeyState(VK_CONTROL) < 0)
        return SendMessageW((HWND)parent, msg, wp, lp);
    if (msg == WM_KEYDOWN && wp == 'N' && GetKeyState(VK_CONTROL) < 0)
        return SendMessageW((HWND)parent, msg, wp, lp);
    if (msg == WM_KEYDOWN && wp == VK_F11)
        return SendMessageW((HWND)parent, msg, wp, lp);
    return DefSubclassProc(h, msg, wp, lp);
}

static void begin_address_edit(HWND w)
{
    if (!address_bar) return;
    LPCWSTR location = recycle_view ? L"Recycle Bin" : home_view ? L"Home" :
                       directory.path[0] ? directory.path : L"This PC";
    SetWindowTextW(address_bar, location);
    address_edit_mode = TRUE;
    if (breadcrumb) ShowWindow(ExplorerBreadcrumbWindow(breadcrumb), SW_HIDE);
    ShowWindow(address_bar, SW_SHOW);
    SetFocus(address_bar);
    SendMessageW(address_bar, EM_SETSEL, 0, -1);
}

static LRESULT CALLBACK breadcrumb_input(HWND h, UINT msg, WPARAM wp, LPARAM lp,
                                         UINT_PTR subclass, DWORD_PTR parent)
{
    (void)wp;
    (void)subclass;
    if (msg == WM_LBUTTONDOWN) {
        POINT point = {(short)LOWORD(lp), (short)HIWORD(lp)};
        /* Toolbar items can be narrower than the allocated breadcrumb surface.
         * Treat every blank hit area as an address-edit affordance; comparing
         * against the final item's rectangle is brittle after DPI/layout changes. */
        if (SendMessageW(h, TB_HITTEST, 0, (LPARAM)&point) < 0) {
            SendMessageW((HWND)parent, WM_EXPLORER_EDIT_ADDRESS, 0, 0);
            return 0;
        }
    }
    return DefSubclassProc(h, msg, wp, lp);
}

static LRESULT CALLBACK search_bar_keys(HWND h, UINT msg, WPARAM wp, LPARAM lp,
                                        UINT_PTR subclass, DWORD_PTR parent)
{
    (void)lp;
    (void)subclass;
    if (is_alt_up(msg, wp)) return SendMessageW((HWND)parent, msg, wp, lp);
    if (msg == WM_KEYDOWN && wp == VK_RETURN) {
        SendMessageW((HWND)parent, WM_EXPLORER_SEARCH_START, 0, 0);
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
        SetWindowTextW(h, L"");
        SendMessageW((HWND)parent, WM_EXPLORER_SEARCH_START, 0, 0);
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == VK_TAB && GetKeyState(VK_CONTROL) < 0)
        return SendMessageW((HWND)parent, msg, wp, lp);
    if (msg == WM_KEYDOWN && wp == 'N' && GetKeyState(VK_CONTROL) < 0)
        return SendMessageW((HWND)parent, msg, wp, lp);
    if (msg == WM_KEYDOWN && wp == VK_F11)
        return SendMessageW((HWND)parent, msg, wp, lp);
    return DefSubclassProc(h, msg, wp, lp);
}

static BOOL create_address_bar(HWND w)
{
    address_bar = CreateWindowExW(0, L"EDIT",
                                  directory.path[0] ? directory.path : L"This PC",
                                  WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
                                  0, 0, 0, 0, w, (HMENU)(INT_PTR)CMD_EXPLORER_ADDRESS,
                                  GetModuleHandleW(NULL), NULL);
    if (!address_bar) return FALSE;
    SetWindowTheme(address_bar, NULL, L"Explorer::Edit;Edit");
    SetWindowSubclass(address_bar, address_bar_keys, 2, (DWORD_PTR)w);
    return TRUE;
}

static BOOL create_breadcrumb(HWND w)
{
    breadcrumb = ExplorerBreadcrumbCreate(w, GetModuleHandleW(NULL), startup_tab_path,
                                           breadcrumb_navigate, w);
    if (!breadcrumb) return FALSE;
    HWND toolbar = ExplorerBreadcrumbWindow(breadcrumb);
    if (!SetWindowSubclass(toolbar, breadcrumb_input, 10, (DWORD_PTR)w)) {
        ExplorerBreadcrumbDestroy(breadcrumb);
        breadcrumb = NULL;
        return FALSE;
    }
    return TRUE;
}

static BOOL create_search_bar(HWND w)
{
    search_bar = CreateWindowExW(0, L"EDIT", L"",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                 0, 0, 0, 0, w, (HMENU)(INT_PTR)CMD_EXPLORER_SEARCH,
                                 GetModuleHandleW(NULL), NULL);
    if (!search_bar) return FALSE;
    SetWindowTheme(search_bar, NULL, L"Explorer::Edit;Edit");
    SetWindowSubclass(search_bar, search_bar_keys, 3, (DWORD_PTR)w);
    SendMessageW(search_bar, EM_SETCUEBANNER, TRUE, (LPARAM)L"Search");
    SHSTOCKICONINFO icon_info = {.cbSize = sizeof(icon_info)};
    if (SUCCEEDED(SHGetStockIconInfo(SIID_NOVA_SEARCH,
                                     SHGSI_ICON | SHGSI_SMALLICON, &icon_info)))
        search_icon = icon_info.hIcon;
    if (search_icon) {
        search_icon_window = CreateWindowExW(WS_EX_TRANSPARENT, L"STATIC", NULL,
            WS_CHILD | WS_VISIBLE | SS_ICON | SS_CENTERIMAGE,
            0, 0, 0, 0, w, NULL, GetModuleHandleW(NULL), NULL);
        if (!search_icon_window) { DestroyIcon(search_icon); search_icon = NULL; }
        else SendMessageW(search_icon_window, STM_SETICON, (WPARAM)search_icon, 0);
    }
    return TRUE;
}

static BOOL fonts(HWND w)
{
    UINT current = GetDpiForWindow(w);
    dpi = current ? current : 96;
    if (font) DeleteObject(font);
    if (navigation_font) DeleteObject(navigation_font);
    navigation_font = NULL;
    font = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                       ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Inter");
    HWND file_lists[] = {owner_data_file_list, materialized_file_list};
    for (unsigned i = 0; i < ARRAYSIZE(file_lists); ++i)
        if (file_lists[i]) SendMessageW(file_lists[i], WM_SETFONT, (WPARAM)font, TRUE);
    if (navigation_tree) {
        SendMessageW(navigation_tree, WM_SETFONT, (WPARAM)font, TRUE);
        /* WM_SETFONT recalculates the TreeView default row height. Restore
         * the roomy Explorer navigation spacing after every font/DPI update. */
        SendMessageW(navigation_tree, TVM_SETITEMHEIGHT, px(34), 0);
    }
    if (navigation_system_tree) {
        SendMessageW(navigation_system_tree, WM_SETFONT, (WPARAM)font, TRUE);
        SendMessageW(navigation_system_tree, TVM_SETITEMHEIGHT, px(34), 0);
    }
    HWND controls[] = {preview_heading, preview_bitmap, preview_icon, preview_name, preview_type,
                       preview_size, preview_dimensions, preview_prompt, preview_open_button,
                       preview_copy_button, preview_path, preview_modified, preview_attributes};
    for (unsigned i = 0; i < ARRAYSIZE(controls); ++i)
        if (controls[i]) SendMessageW(controls[i], WM_SETFONT, (WPARAM)font, TRUE);
    if (command_bar) SendMessageW(command_bar, WM_SETFONT, (WPARAM)font, TRUE);
    if (command_end_bar) SendMessageW(command_end_bar, WM_SETFONT, (WPARAM)font, TRUE);
    if (address_bar) SendMessageW(address_bar, WM_SETFONT, (WPARAM)font, TRUE);
    if (search_bar) {
        SendMessageW(search_bar, WM_SETFONT, (WPARAM)font, TRUE);
        /* EDIT resets its margins while installing a new font. Reapply the
         * inset after every theme/DPI font refresh so the magnifier and cue
         * text stay separated. */
        SendMessageW(search_bar, EM_SETMARGINS, EC_LEFTMARGIN,
                     MAKELONG(px(34), 0));
    }
    if (navigation_heading_font) DeleteObject(navigation_heading_font);
    navigation_heading_font = CreateFontW(-px(13), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                           DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY,
                                           DEFAULT_PITCH, L"Inter");
    if (navigation_quick_heading)
        SendMessageW(navigation_quick_heading, WM_SETFONT,
                     (WPARAM)(navigation_heading_font ? navigation_heading_font : font), TRUE);
    if (navigation_network_heading)
        SendMessageW(navigation_network_heading, WM_SETFONT,
                     (WPARAM)(navigation_heading_font ? navigation_heading_font : font), TRUE);
    navigation_font = CreateFontW(-px(20), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY,
                                  DEFAULT_PITCH, L"Segoe UI Symbol");
    if (navigation_bar)
        SendMessageW(navigation_bar, WM_SETFONT,
                     (WPARAM)(navigation_font ? navigation_font : font), TRUE);
    if (breadcrumb) ExplorerBreadcrumbSetFont(breadcrumb, font);
    if (view_switch_bar) {
        SendMessageW(view_switch_bar, TB_SETBUTTONSIZE, 0,
                     MAKELONG(px(27), px(24)));
        SIZE ideal = {0};
        SendMessageW(view_switch_bar, TB_GETMAXSIZE, 0, (LPARAM)&ideal);
        view_switch_size = ideal;
    }
    if (tabs) ExplorerTabsSetFont(tabs, font);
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
            (control && (wp == 'A' || wp == 'F' || wp == 'L' || wp == 'N' || wp == 'T' || wp == 'W')) ||
            (control && wp == VK_TAB) ||
            (alt && (wp == VK_LEFT || wp == VK_RIGHT || wp == VK_UP)) || wp == VK_BACK ||
            wp == VK_RETURN || wp == VK_F5 || wp == VK_F2 || wp == VK_DELETE ||
            wp == VK_F11)
            return SendMessageW((HWND)parent, msg, wp, lp);
    }
    return DefSubclassProc(h, msg, wp, lp);
}

static BOOL select_next_tab(HWND owner)
{
    HWND control = ExplorerTabsWindow(tabs);
    if (!control) return FALSE;
    int count = (int)SendMessageW(control, TCM_GETITEMCOUNT, 0, 0);
    int current = (int)SendMessageW(control, TCM_GETCURSEL, 0, 0);
    if (count < 2 || current < 0 || current >= count) return TRUE;
    int next = (current + 1) % count;
    SendMessageW(control, TCM_SETCURSEL, (WPARAM)next, 0);
    NMHDR notification = {.hwndFrom = control,
                          .idFrom = (UINT_PTR)GetDlgCtrlID(control),
                          .code = TCN_SELCHANGE};
    SendMessageW(owner, WM_NOTIFY, notification.idFrom, (LPARAM)&notification);
    return TRUE;
}

static void toggle_fullscreen_maximize(HWND window)
{
    if (!fullscreen_maximized) {
        WINDOWPLACEMENT placement = {.length = sizeof(placement)};
        if (!GetWindowPlacement(window, &placement)) return;
        saved_fullscreen_placement = placement;
        placement.showCmd = SW_SHOWMAXIMIZED;
        if (SetWindowPlacement(window, &placement)) fullscreen_maximized = TRUE;
        return;
    }
    if (SetWindowPlacement(window, &saved_fullscreen_placement))
        fullscreen_maximized = FALSE;
}

static void open_new_explorer_window(void)
{
    WCHAR image[MAX_PATH];
    DWORD length = GetModuleFileNameW(NULL, image, ARRAYSIZE(image));
    if (!length || length >= ARRAYSIZE(image)) {
        set_status("Could not locate File Explorer executable");
        return;
    }
    STARTUPINFOW startup = {.cb = sizeof(startup)};
    PROCESS_INFORMATION process = {0};
    if (!CreateProcessW(image, NULL, NULL, NULL, FALSE, 0, NULL, NULL,
                        &startup, &process)) {
        set_status("Could not open a new Explorer window");
        return;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}

static BOOL create_file_list(HWND w)
{
    owner_data_file_list = CreateWindowExW(0, WC_LISTVIEWW, NULL,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_NOCOLUMNHEADER |
            LVS_SHOWSELALWAYS | LVS_OWNERDATA,
        0, 0, 0, 0, w, (HMENU)(INT_PTR)100, GetModuleHandleW(NULL), NULL);
    materialized_file_list = CreateWindowExW(0, WC_LISTVIEWW, NULL,
        WS_CHILD | WS_TABSTOP | LVS_ICON | LVS_NOCOLUMNHEADER | LVS_SHOWSELALWAYS,
        0, 0, 0, 0, w, (HMENU)(INT_PTR)103, GetModuleHandleW(NULL), NULL);
    if (!owner_data_file_list || !materialized_file_list) return FALSE;
    file_list = owner_data_file_list;
    HWND controls[] = {owner_data_file_list, materialized_file_list};
    for (unsigned c = 0; c < ARRAYSIZE(controls); ++c) {
        SetWindowSubclass(controls[c], file_list_keys, 1, (DWORD_PTR)w);
        if (font) SendMessageW(controls[c], WM_SETFONT, (WPARAM)font, TRUE);
        /* Use the richer shell-view class when the current theme defines it. */
        SetWindowTheme(controls[c], NULL,
                       L"ItemsView::ListView;Explorer::ListView;LISTVIEW");
        SendMessageW(controls[c], LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                     LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    }
    const WCHAR *labels[] = {L"Name", L"Type", L"Date modified", L"Size"};
    const int widths[] = {300, 150, 150, 110};
    for (unsigned c = 0; c < ARRAYSIZE(controls); ++c) {
        for (int i = 0; i < ARRAYSIZE(labels); ++i) {
            LVCOLUMNW column = {.mask = LVCF_TEXT | LVCF_WIDTH,
                                .cx = px(widths[i]), .pszText = (LPWSTR)labels[i]};
            if (SendMessageW(controls[c], LVM_INSERTCOLUMNW, i, (LPARAM)&column) < 0)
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
    case WM_ERASEBKGND: {
        RECT area;
        if (!GetClientRect(w, &area)) return 0;
        HBRUSH brush = content_surface_brush ? content_surface_brush :
                       GetSysColorBrush(COLOR_WINDOW);
        FillRect((HDC)wp, &area, brush);
        return 1;
    }
    case WM_CREATE:
        dpi = GetDpiForWindow(w);
        if (!dpi) dpi = 96;
        SHSTOCKICONINFO window_icon = {.cbSize = sizeof(window_icon)};
        if (SUCCEEDED(SHGetStockIconInfo(SIID_FOLDER, SHGSI_ICON | SHGSI_LARGEICON,
                                         &window_icon))) {
            explorer_icon_big = window_icon.hIcon;
            SendMessageW(w, WM_SETICON, ICON_BIG, (LPARAM)explorer_icon_big);
        }
        window_icon = (SHSTOCKICONINFO){.cbSize = sizeof(window_icon)};
        if (SUCCEEDED(SHGetStockIconInfo(SIID_FOLDER, SHGSI_ICON | SHGSI_SMALLICON,
                                         &window_icon))) {
            explorer_icon_small = window_icon.hIcon;
            SendMessageW(w, WM_SETICON, ICON_SMALL, (LPARAM)explorer_icon_small);
        }
        if (!ExplorerStatusCreate(&status_bar, w, 98, font)) return -1;
    command_band_brush = CreateSolidBrush(GetSysColor(COLOR_3DFACE));
        command_band = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                                       0, 0, 0, 0, w, NULL, GetModuleHandleW(NULL), NULL);
        if (!command_band_brush || !command_band) return -1;
        if (!create_navigation_bar(w)) return -1;
        if (!create_command_bar(w)) {
            DestroyWindow(navigation_bar);
            navigation_bar = NULL;
            return -1;
        }
        if (!create_command_end_bar(w)) return -1;
        if (!create_address_bar(w)) {
            DestroyWindow(command_bar);
            command_bar = NULL;
            DestroyWindow(navigation_bar);
            navigation_bar = NULL;
            return -1;
        }
        if (!create_search_bar(w)) return -1;
        resolve_quick_paths();
        if (!create_navigation_tree(w)) {
            DestroyWindow(address_bar);
            address_bar = NULL;
            DestroyWindow(command_bar);
            command_bar = NULL;
            DestroyWindow(navigation_bar);
            navigation_bar = NULL;
            return -1;
        }
        if (!create_file_list(w)) {
            DestroyWindow(navigation_system_tree);
            navigation_system_tree = NULL;
            DestroyWindow(navigation_tree);
            navigation_tree = NULL;
            DestroyWindow(address_bar);
            address_bar = NULL;
            DestroyWindow(command_bar);
            command_bar = NULL;
            DestroyWindow(navigation_bar);
            navigation_bar = NULL;
            return -1;
        }
        if (!create_breadcrumb(w) || !create_preview_panel(w) || !create_view_switch_bar(w)) return -1;
        tabs_initializing = TRUE;
        tabs = ExplorerTabsCreate(w, GetModuleHandleW(NULL), startup_tab_path, tab_navigate, w);
        tabs_initializing = FALSE;
        if (!tabs) return -1;
        fonts(w);
        if (status_bar.window) SendMessageW(status_bar.window, WM_SETFONT, (WPARAM)font, FALSE);
        ExplorerStatusSetItemCount(&status_bar, active_item_count());
        layout_file_list(w);
        refresh_system_surface_colors(w);
        file_drop_target = ExplorerDropCreate(file_list, drop_destination, drop_completed, w);
        SetTimer(w, EXPLORER_DIRECTORY_POLL_TIMER,
                 EXPLORER_DIRECTORY_POLL_INTERVAL_MS, NULL);
        return 0;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == search_icon_window) {
            COLORREF field = explorer_theme_color(w, L"Explorer::Edit;Edit", EP_BACKGROUND,
                                                  EPBS_NORMAL, TMT_FILLCOLOR,
                                                  GetSysColor(COLOR_WINDOW));
            if (!field_brush) field_brush = CreateSolidBrush(field);
            SetBkColor((HDC)wp, field);
            SetTextColor((HDC)wp, explorer_theme_color(w, L"Explorer::Edit;Edit",
                EP_EDITTEXT, ETS_NORMAL, TMT_TEXTCOLOR, GetSysColor(COLOR_WINDOWTEXT)));
            if (field_brush) return (LRESULT)field_brush;
        }
        if ((HWND)lp == command_band) {
            SetBkColor((HDC)wp, GetSysColor(COLOR_3DFACE));
            return (LRESULT)command_band_brush;
        }
        if ((HWND)lp == navigation_background ||
            (HWND)lp == navigation_quick_heading ||
            (HWND)lp == navigation_network_heading) {
            SetBkColor((HDC)wp, GetSysColor(COLOR_3DFACE));
            if ((HWND)lp != navigation_background)
                SetTextColor((HDC)wp, explorer_theme_color(w, L"Explorer::TreeView",
                    TVP_TREEITEM, ITEM_NORMAL, TMT_TEXTCOLOR,
                    GetSysColor(COLOR_WINDOWTEXT)));
            return (LRESULT)GetSysColorBrush(COLOR_3DFACE);
        }
        break;
    case WM_CTLCOLOREDIT:
        break;
    case WM_COMMAND:
        if (LOWORD(wp) == CMD_EXPLORER_ADDRESS) {
            if (HIWORD(wp) == EN_KILLFOCUS) navigate_address(w);
            return 0;
        }
        if (ExplorerBreadcrumbHandleCommand(breadcrumb, LOWORD(wp))) {
            return 0;
        }
        if (LOWORD(wp) == CMD_EXPLORER_NEW_MENU || LOWORD(wp) == CMD_EXPLORER_SORT ||
            LOWORD(wp) == CMD_EXPLORER_VIEW || LOWORD(wp) == CMD_EXPLORER_MORE) {
            UINT command = show_popup(w, command_bar, LOWORD(wp));
            if (command) handle_popup_command(w, command);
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
        case CMD_EXPLORER_REFRESH: refresh_directory(w); break;
        case CMD_EXPLORER_COPY: copy_item(w, false); break;
        case CMD_EXPLORER_CUT: copy_item(w, true); break;
        case CMD_EXPLORER_PASTE: paste_files(w); break;
        case CMD_EXPLORER_RENAME:
            if (!invoke_shell_verb(w, L"rename")) set_status("Could not rename selection");
            else if (home_view) populate_home_list();
            else if (search_view) start_search(w);
            else refresh_directory(w);
            break;
        case CMD_EXPLORER_DELETE:
            if (!invoke_shell_verb(w, L"delete")) set_status("Could not delete selection");
            else if (shell_operation_cancelled) break;
            else if (home_view) populate_home_list();
            else if (search_view) start_search(w);
            else refresh_directory(w);
            break;
        case CMD_EXPLORER_NEW_FOLDER: create_item(w, true); break;
        case CMD_EXPLORER_NEW_FILE: create_item(w, false); break;
        case CMD_EXPLORER_IMPORT: import_file(w); break;
        case CMD_EXPLORER_PREVIEW_OPEN: open_item(w); break;
        case CMD_EXPLORER_PREVIEW_COPY: copy_path(w); break;
        case CMD_EXPLORER_VIEW_PANE:
            show_details = !show_details;
            layout_file_list(w);
            layout_preview_panel(w);
            update_preview_panel(w);
            update_command_bar();
            break;
        case CMD_EXPLORER_VIEW_LIST: set_list_style(w, LVS_LIST, 16); break;
        case CMD_EXPLORER_VIEW_DETAILS: set_list_style(w, LVS_REPORT, 16); break;
        default: break;
        }
        return 0;
    case WM_DRAWITEM:
        if (ExplorerTabsDrawItem(tabs, (const DRAWITEMSTRUCT *)lp)) return TRUE;
        break;
    case WM_EXPLORER_GOTO_ADDRESS:
        navigate_address(w);
        return 0;
    case WM_EXPLORER_EDIT_ADDRESS:
        begin_address_edit(w);
        return 0;
    case WM_EXPLORER_SEARCH_START:
        start_search(w);
        return 0;
    case WM_EXPLORER_SEARCH_RESULT: {
        ExplorerSearchJob *job = active_search;
        ExplorerSearchResult *result = (ExplorerSearchResult *)lp;
        if (job && (UINT_PTR)wp == job->generation && !job->cancel && result) {
            if (!append_live_search_result(result)) {
                job->cancel = TRUE;
                set_status("Search results could not be displayed");
            }
        }
        if (result) HeapFree(GetProcessHeap(), 0, result);
        return 0;
    }
    case WM_EXPLORER_SEARCH_DONE:
        finish_search(w, (ExplorerSearchJob *)lp);
        return 0;
    case WM_EXPLORER_DIRECTORY_DONE:
        finish_directory_refresh(w, (ExplorerDirectoryJob *)lp);
        return 0;
    case WM_NOTIFY: {
        NMHDR *header = (NMHDR *)lp;
        if (!header) break;
        if (header->hwndFrom == command_bar && header->code == TBN_DROPDOWN) {
            NMTOOLBARW *drop = (NMTOOLBARW *)lp;
            UINT command = show_popup(w, command_bar, drop->iItem);
            if (command) handle_popup_command(w, command);
            return TBDDRET_NODEFAULT;
        }
        if (header->hwndFrom == command_end_bar && header->code == TBN_DROPDOWN) {
            NMTOOLBARW *drop = (NMTOOLBARW *)lp;
            UINT command = show_popup(w, command_end_bar, drop->iItem);
            if (command) handle_popup_command(w, command);
            return TBDDRET_NODEFAULT;
        }
        if (ExplorerBreadcrumbHandleNotify(breadcrumb, header)) return TBDDRET_NODEFAULT;
        if (header->hwndFrom == ExplorerTabsWindow(tabs) &&
            header->code == TCN_SELCHANGE) {
            int target_index = (int)SendMessageW(header->hwndFrom, TCM_GETCURSEL, 0, 0);
            if (!begin_tab_selection(w, target_index)) update_command_bar();
            return 0;
        }
        if (ExplorerTabsHandleNotify(tabs, header)) {
            update_command_bar();
            update_preview_panel(w);
            return 0;
        }
        if (header->hwndFrom == navigation_tree || header->hwndFrom == navigation_system_tree) {
            if (header->code == TVN_SELCHANGINGW) {
                NMTREEVIEWW *change = (NMTREEVIEWW *)lp;
                return change->itemNew.lParam == NAV_HEADER;
            }
            if (header->code == TVN_SELCHANGEDW && !updating_navigation_selection) {
                NMTREEVIEWW *change = (NMTREEVIEWW *)lp;
                LPARAM encoded = change->itemNew.lParam;
                if (encoded == NAV_HOME) navigate(w, EXPLORER_HOME_PATH, true);
                else if (encoded == NAV_ONEDRIVE) {
                    set_status("OneDrive is not configured");
                    sync_navigation_selection();
                }
                else if (encoded == NAV_THIS_PC) navigate(w, L"", true);
                else if (encoded == NAV_LOCAL_DISK) navigate(w, L"C:\\", true);
                else if (encoded == NAV_RECYCLE_BIN) navigate(w, EXPLORER_RECYCLE_PATH, true);
                else if (encoded == NAV_NETWORK) {
                    set_status("No network locations are available");
                    sync_navigation_selection();
                }
                else if (encoded >= NAV_FOLDER_BASE &&
                         encoded < NAV_FOLDER_BASE + ARRAYSIZE(quick_places))
                    navigate(w, quick_paths[encoded - NAV_FOLDER_BASE], true);
                return 0;
            }
            break;
        }
        if (header->hwndFrom != file_list) break;
        if (header->code == LVN_GETDISPINFOW) {
            file_list_get_display_info((NMLVDISPINFOW *)lp);
            return 0;
        }
        if (header->code == LVN_BEGINDRAG) {
            NMLISTVIEW *drag = (NMLISTVIEW *)lp;
            if (drag->iItem >= 0 &&
                !(SendMessageW(file_list, LVM_GETITEMSTATE, drag->iItem, LVIS_SELECTED) &
                  LVIS_SELECTED)) {
                LVITEMW item = {.state = LVIS_SELECTED | LVIS_FOCUSED,
                                .stateMask = LVIS_SELECTED | LVIS_FOCUSED};
                SendMessageW(file_list, LVM_SETITEMSTATE, drag->iItem, (LPARAM)&item);
            }
            WCHAR (*paths)[MAX_PATH] = NULL;
            UINT count = 0;
            if (!collect_selected_paths(&paths, &count)) return 0;
            DWORD effect = ExplorerDropBeginDrag((const WCHAR (*)[MAX_PATH])paths, count);
            HeapFree(GetProcessHeap(), 0, paths);
            if (effect == DROPEFFECT_MOVE) {
                if (home_view) populate_home_list();
                else if (search_view) start_search(w);
                else refresh_directory(w);
                char message[96];
                snprintf(message, sizeof(message), "Moved %u item%s", count,
                         count == 1 ? "" : "s");
                set_status(message);
            }
            return 0;
        }
        if (header->code == LVN_COLUMNCLICK) {
            NMLISTVIEW *column = (NMLISTVIEW *)lp;
            ExplorerSortMode mode;
            if (recycle_view) {
                if (column->iSubItem == 0) mode = EXPLORER_SORT_NAME;
                else if (column->iSubItem == 2) mode = EXPLORER_SORT_SIZE;
                else if (column->iSubItem == 3) mode = EXPLORER_SORT_TYPE;
                else return 0;
            } else if (home_view) {
                if (column->iSubItem == 0) mode = EXPLORER_SORT_NAME;
                else if (column->iSubItem == 2) mode = EXPLORER_SORT_DATE_MODIFIED;
                else if (column->iSubItem == 3) mode = EXPLORER_SORT_TYPE;
                else return 0; /* Recent has no filesystem-backed location sort key. */
            } else if (search_view) {
                if (column->iSubItem == 0) mode = EXPLORER_SORT_NAME;
                else if (column->iSubItem == 2) mode = EXPLORER_SORT_DATE_MODIFIED;
                else if (column->iSubItem == 3) mode = EXPLORER_SORT_SIZE;
                else return 0; /* Search Location is descriptive, not a sort key. */
            } else {
                if (column->iSubItem == 0) mode = EXPLORER_SORT_NAME;
                else if (column->iSubItem == 1) mode = EXPLORER_SORT_TYPE;
                else if (column->iSubItem == 2) mode = EXPLORER_SORT_DATE_MODIFIED;
                else if (column->iSubItem == 3) mode = EXPLORER_SORT_SIZE;
                else return 0;
            }
            BOOL descending = sort_mode == mode ? !sort_descending : FALSE;
            apply_sort(w, mode, descending);
            return 0;
        }
        if (header->code == NM_RCLICK) {
            POINT point;
            GetCursorPos(&point);
            POINT local = point;
            ScreenToClient(file_list, &local);
            LVHITTESTINFO hit = {0};
            hit.pt = local;
            int row = (int)SendMessageW(file_list, LVM_HITTEST, 0, (LPARAM)&hit);
            if (row < 0) {
                show_shell_background_menu(w);
                return 1; /* The menu was handled; suppress ListView's WM_CONTEXTMENU fallback. */
            }
            BOOL was_selected = (SendMessageW(file_list, LVM_GETITEMSTATE, row,
                                               LVIS_SELECTED) & LVIS_SELECTED) != 0;
            if (!was_selected) {
                /* iItem == -1 applies a state to every row. Clear every
                   selection first, then select only the row under the pointer. */
                LVITEMW clear_state = {.stateMask = LVIS_SELECTED | LVIS_FOCUSED,
                                       .state = 0};
                SendMessageW(file_list, LVM_SETITEMSTATE, (WPARAM)-1,
                             (LPARAM)&clear_state);
                LVITEMW item_state = {.stateMask = LVIS_SELECTED | LVIS_FOCUSED,
                                      .state = LVIS_SELECTED | LVIS_FOCUSED};
                SendMessageW(file_list, LVM_SETITEMSTATE, (WPARAM)row,
                             (LPARAM)&item_state);
            } else {
                LVITEMW item_state = {.stateMask = LVIS_SELECTED | LVIS_FOCUSED,
                                      .state = LVIS_SELECTED | LVIS_FOCUSED};
                SendMessageW(file_list, LVM_SETITEMSTATE, (WPARAM)row,
                             (LPARAM)&item_state);
            }
            selection = focused_or_selected_row();
            update_command_bar();
            show_shell_context_menu(w);
            return 1;
        }
        if (header->code == LVN_ITEMCHANGED) {
            NMLISTVIEW *change = (NMLISTVIEW *)lp;
            if (change->iItem >= 0 && (change->uChanged & LVIF_STATE)) {
                selection = focused_or_selected_row();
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
    case WM_SYSCOLORCHANGE: {
        LRESULT result = DefWindowProcW(w, msg, wp, lp);
        if (msg == WM_THEMECHANGED) {
            ExplorerFileIconCacheReset();
            if (home_view) populate_home_list();
            else if (search_view) populate_search_list();
            else if (recycle_view) populate_recycle_list();
            else populate_file_list();
        }
        refresh_system_surface_colors(w);
        InvalidateRect(w, NULL, TRUE);
        return result;
    }
    case WM_SYSKEYDOWN:
    case WM_KEYDOWN:
        if (wp == VK_F11) {
            toggle_fullscreen_maximize(w);
            return 0;
        }
        if (GetKeyState(VK_CONTROL) < 0 && wp == VK_TAB) {
            select_next_tab(w);
            return 0;
        }
        if (GetKeyState(VK_CONTROL) < 0 && wp == 'T') {
            ExplorerTabsHandleCommand(tabs, EXPLORER_TABS_ID_ADD);
            return 0;
        }
        if (GetKeyState(VK_CONTROL) < 0 && wp == 'W') {
            ExplorerTabsHandleCommand(tabs, EXPLORER_TABS_ID_CLOSE);
            return 0;
        }
        if (GetKeyState(VK_CONTROL) < 0 && wp == 'N') {
            open_new_explorer_window();
            return 0;
        }
        if (GetKeyState(VK_CONTROL) < 0 && wp == 'L') {
            begin_address_edit(w);
            return 0;
        }
        if (GetKeyState(VK_CONTROL) < 0 && wp == 'F') {
            SetFocus(search_bar);
            return 0;
        }
        if (GetKeyState(VK_CONTROL) < 0 && wp == 'A') {
            LVITEMW item_state = {.stateMask = LVIS_SELECTED, .state = LVIS_SELECTED};
            SendMessageW(file_list, LVM_SETITEMSTATE, (WPARAM)-1, (LPARAM)&item_state);
            selection = focused_or_selected_row();
            update_command_bar();
            preview_selection = -1;
            update_preview_panel(w);
            return 0;
        }
        if (wp == VK_F2) {
            if (!invoke_shell_verb(w, L"rename")) set_status("Could not rename selection");
            else if (home_view) populate_home_list();
            else if (search_view) start_search(w);
            else refresh_directory(w);
            return 0;
        }
        if (wp == VK_DELETE) {
            if (!invoke_shell_verb(w, L"delete")) set_status("Could not delete selection");
            else if (shell_operation_cancelled) return 0;
            else if (home_view) populate_home_list();
            else if (search_view) start_search(w);
            else refresh_directory(w);
            return 0;
        }
        if (GetKeyState(VK_MENU) < 0 && wp == VK_RETURN) {
            show_properties_dialog(w);
            return 0;
        }
        if (GetKeyState(VK_MENU) < 0 && wp == VK_LEFT) { back(w); return 0; }
        if (GetKeyState(VK_MENU) < 0 && wp == VK_RIGHT) { forward(w); return 0; }
        if (GetKeyState(VK_MENU) < 0 && wp == VK_UP) { up(w); return 0; }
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
        if (search_view) populate_search_list();
        else if (home_view) populate_home_list();
        else populate_file_list();
        ExplorerStatusSetItemCount(&status_bar, active_item_count());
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
    case WM_TIMER:
        if (wp == EXPLORER_DIRECTORY_POLL_TIMER) {
            if (active_search && InterlockedCompareExchange(
                    &active_search->completion_post_failed, 0, 0))
                finish_search(w, active_search);
            for (;;) {
                ExplorerDirectoryJob *failed_post = NULL;
                for (ExplorerDirectoryJob *job = directory_jobs; job; job = job->next) {
                    if (InterlockedCompareExchange(&job->completion_post_failed, 0, 0)) {
                        failed_post = job;
                        break;
                    }
                }
                if (!failed_post) break;
                finish_directory_refresh(w, failed_post);
            }
            if (directory_change_notification == INVALID_HANDLE_VALUE) {
                update_directory_change_notification();
            } else {
                DWORD wait = WaitForSingleObject(directory_change_notification, 0);
                if (wait == WAIT_FAILED) {
                    FindCloseChangeNotification(directory_change_notification);
                    directory_change_notification = INVALID_HANDLE_VALUE;
                    directory_watch_path[0] = 0;
                    update_directory_change_notification();
                    return 0;
                }
                if (wait != WAIT_OBJECT_0) return 0;
                /* Re-arm before enumeration so changes made during refresh
                 * remain observable on the next timer tick. */
                if (!FindNextChangeNotification(directory_change_notification)) {
                    FindCloseChangeNotification(directory_change_notification);
                    directory_change_notification = INVALID_HANDLE_VALUE;
                    directory_watch_path[0] = 0;
                }
                refresh_directory(w);
            }
            return 0;
        }
        break;
    case WM_ACTIVATE:
        update_command_bar();
        break;
    case WM_DESTROY:
        KillTimer(w, EXPLORER_DIRECTORY_POLL_TIMER);
        cancel_directory_refresh();
        for (ExplorerDirectoryJob *job = directory_jobs; job; job = job->next)
            InterlockedExchange(&job->cancel, TRUE);
        for (ExplorerDirectoryJob *job = directory_jobs; job; job = job->next)
            WaitForSingleObject(job->thread, INFINITE);
        MSG queued;
        while (PeekMessageW(&queued, w, WM_EXPLORER_DIRECTORY_DONE,
                            WM_EXPLORER_DIRECTORY_DONE, PM_REMOVE)) { }
        while (directory_jobs) {
            ExplorerDirectoryJob *job = directory_jobs;
            directory_jobs = job->next;
            if (job->thread) CloseHandle(job->thread);
            ExplorerFreeDirectory(&job->result);
            HeapFree(GetProcessHeap(), 0, job);
        }
        active_directory_job = NULL;
        if (directory_change_notification != INVALID_HANDLE_VALUE) {
            FindCloseChangeNotification(directory_change_notification);
            directory_change_notification = INVALID_HANDLE_VALUE;
        }
        directory_watch_path[0] = 0;
        ExplorerDropDestroy(file_drop_target);
        file_drop_target = NULL;
        cancel_search(w);
        if (active_search) {
            ExplorerSearchJob *job = active_search;
            job->cancel = TRUE;
            WaitForSingleObject(job->thread, INFINITE);
            MSG queued;
            while (PeekMessageW(&queued, w, WM_EXPLORER_SEARCH_RESULT,
                                WM_EXPLORER_SEARCH_RESULT, PM_REMOVE)) {
                if (queued.lParam)
                    HeapFree(GetProcessHeap(), 0, (void *)queued.lParam);
            }
            while (PeekMessageW(&queued, w, WM_EXPLORER_SEARCH_DONE,
                                WM_EXPLORER_SEARCH_DONE, PM_REMOVE)) { }
            if (job->thread) CloseHandle(job->thread);
            ExplorerFreeSearch(&job->result);
            HeapFree(GetProcessHeap(), 0, job);
            active_search = NULL;
        }
        ExplorerTabsDestroy(tabs);
        tabs = NULL;
        ExplorerBreadcrumbDestroy(breadcrumb);
        breadcrumb = NULL;
        ExplorerStatusDestroy(&status_bar);
        if (navigation_tree) TreeView_SetImageList(navigation_tree, NULL, TVSIL_NORMAL);
        if (navigation_system_tree) TreeView_SetImageList(navigation_system_tree, NULL, TVSIL_NORMAL);
        if (command_band && IsWindow(command_band)) DestroyWindow(command_band);
        command_band = NULL;
        if (command_band_brush) DeleteObject(command_band_brush);
        command_band_brush = NULL;
        if (content_surface_brush) DeleteObject(content_surface_brush);
        content_surface_brush = NULL;
        if (field_brush) DeleteObject(field_brush);
        field_brush = NULL;
        if (navigation_images) ImageList_Destroy(navigation_images);
        navigation_images = NULL;
        HWND lists[] = {owner_data_file_list, materialized_file_list};
        for (unsigned i = 0; i < ARRAYSIZE(lists); ++i) if (lists[i]) {
            SendMessageW(lists[i], LVM_SETIMAGELIST, LVSIL_SMALL, 0);
            SendMessageW(lists[i], LVM_SETIMAGELIST, LVSIL_NORMAL, 0);
        }
        if (file_images) { ImageList_Destroy(file_images); file_images = NULL; }
        if (file_large_images) { ImageList_Destroy(file_large_images); file_large_images = NULL; }
        ExplorerFileIconCacheReset();
        if (command_images) { ImageList_Destroy(command_images); command_images = NULL; }
        if (search_icon_window) {
            SendMessageW(search_icon_window, STM_SETICON, 0, 0);
            DestroyWindow(search_icon_window);
            search_icon_window = NULL;
        }
        if (search_icon) { DestroyIcon(search_icon); search_icon = NULL; }
        if (command_end_bar) SendMessageW(command_end_bar, TB_SETIMAGELIST, 0, 0);
        if (command_end_images) { ImageList_Destroy(command_end_images); command_end_images = NULL; }
        if (view_switch_bar) SendMessageW(view_switch_bar, TB_SETIMAGELIST, 0, 0);
        if (view_switch_images) { ImageList_Destroy(view_switch_images); view_switch_images = NULL; }
        SendMessageW(w, WM_SETICON, ICON_BIG, 0);
        SendMessageW(w, WM_SETICON, ICON_SMALL, 0);
        if (explorer_icon_big) DestroyIcon(explorer_icon_big);
        if (explorer_icon_small) DestroyIcon(explorer_icon_small);
        explorer_icon_big = explorer_icon_small = NULL;
        ExplorerFreeSearch(&search_results);
        if (recycle_entries) {
            HeapFree(GetProcessHeap(), 0, recycle_entries);
            recycle_entries = NULL;
            recycle_count = 0;
        }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

int main(void)
{
    int argc;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool has_argument = argv && argc > 1;
    bool loaded;
    if (has_argument) {
        if (CompareStringOrdinal(argv[1], -1, EXPLORER_RECYCLE_PATH, -1, TRUE) == CSTR_EQUAL) {
            lstrcpynW(startup_tab_path, EXPLORER_RECYCLE_PATH, MAX_PATH);
            loaded = TRUE;
        } else if (CompareStringOrdinal(argv[1], -1, EXPLORER_HOME_PATH, -1, TRUE) == CSTR_EQUAL) {
            lstrcpynW(startup_tab_path, EXPLORER_HOME_PATH, MAX_PATH);
            loaded = TRUE;
        } else {
            WCHAR resolved[MAX_PATH];
            DWORD length = GetFullPathNameW(argv[1], ARRAYSIZE(resolved), resolved, NULL);
            DWORD attributes = length && length < ARRAYSIZE(resolved)
                ? GetFileAttributesW(resolved) : INVALID_FILE_ATTRIBUTES;
            loaded = attributes != INVALID_FILE_ATTRIBUTES &&
                     (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (loaded) {
                lstrcpynW(startup_tab_path, resolved, MAX_PATH);
                lstrcpynW(directory.path, resolved, MAX_PATH);
            }
        }
    } else {
        HRESULT desktop_result = SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0,
                                                   startup_tab_path);
        DWORD desktop_attributes = SUCCEEDED(desktop_result)
            ? GetFileAttributesW(startup_tab_path) : INVALID_FILE_ATTRIBUTES;
        loaded = desktop_attributes != INVALID_FILE_ATTRIBUTES &&
                 (desktop_attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (!loaded) {
            lstrcpynW(startup_tab_path, L"C:\\Desktop", MAX_PATH);
            DWORD attributes = GetFileAttributesW(startup_tab_path);
            loaded = attributes != INVALID_FILE_ATTRIBUTES &&
                     (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        }
        if (!loaded) {
            startup_tab_path[0] = 0;
            loaded = TRUE;
        } else {
            lstrcpynW(directory.path, startup_tab_path, MAX_PATH);
        }
    }
    if (argv) LocalFree(argv);
    if (!loaded) return 1;
    if (directory.path[0]) SHAddToRecentDocs(SHARD_PATHW, directory.path);
    selection = -1;
    HRESULT com_status = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    BOOL com_initialized = SUCCEEDED(com_status);

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    InitCommonControls();
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW cls = {
        .style = CS_DBLCLKS, .lpfnWndProc = window_proc, .hInstance = instance,
        .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)),
        .hbrBackground = GetSysColorBrush(COLOR_WINDOW),
        .lpszClassName = L"NovaFileExplorer",
    };
    if (!RegisterClassW(&cls)) {
        if (com_initialized) CoUninitialize();
        return 1;
    }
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
    if (!w) {
        if (com_initialized) CoUninitialize();
        return 1;
    }
    select_file_row(selection);
    ShowWindow(w, SW_SHOWMAXIMIZED);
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
    if (com_initialized) CoUninitialize();
    return result < 0;
}
