#include "tabs.h"

#include <limits.h>
#include <shellapi.h>
#include <string.h>
#include <wchar.h>
#include <nova_control_theme.h>

#define EXPLORER_TAB_LIMIT 128
#define EXPLORER_TAB_HISTORY 32
#define EXPLORER_TAB_LABEL 80
#define EXPLORER_TAB_MIN_WIDTH 168
#define EXPLORER_TAB_BUTTON_WIDTH 24
#define EXPLORER_TAB_STRIP_INSET 11

typedef struct ExplorerTabState {
    ULONGLONG identity;
    WCHAR path[MAX_PATH];
    WCHAR back[EXPLORER_TAB_HISTORY][MAX_PATH];
    WCHAR forward[EXPLORER_TAB_HISTORY][MAX_PATH];
    unsigned back_count;
    unsigned forward_count;
} ExplorerTabState;

typedef enum ExplorerHistoryDirection {
    EXPLORER_HISTORY_BACK,
    EXPLORER_HISTORY_FORWARD
} ExplorerHistoryDirection;

typedef struct ExplorerHistoryTransaction {
    ULONGLONG token;
    ULONGLONG tab_identity;
    ULONGLONG activation_generation;
    ExplorerHistoryDirection direction;
    WCHAR source[MAX_PATH];
    WCHAR target[MAX_PATH];
    BOOL valid;
} ExplorerHistoryTransaction;

typedef struct ExplorerSelectionTransaction {
    ULONGLONG token;
    ULONGLONG source_tab_identity;
    ULONGLONG target_tab_identity;
    ULONGLONG activation_generation;
    WCHAR target[MAX_PATH];
    BOOL valid;
} ExplorerSelectionTransaction;

struct ExplorerTabs {
    HWND parent;
    HWND control;
    HWND add_button;
    HWND close_button;
    HIMAGELIST images;
    HFONT button_font;
    HINSTANCE instance;
    ExplorerTabState *items;
    unsigned count;
    unsigned capacity;
    int current;
    ULONGLONG next_tab_identity;
    ULONGLONG next_navigation_token;
    ULONGLONG activation_generation;
    ExplorerHistoryTransaction history_transaction;
    ExplorerSelectionTransaction selection_transaction;
    int layout_x, layout_y, layout_width, layout_height;
    ExplorerTabNavigateFn navigate;
    void *context;
};

static BOOL path_copy(WCHAR destination[MAX_PATH], LPCWSTR source)
{
    if (!source) return FALSE;
    size_t length = wcslen(source);
    if (length >= MAX_PATH) return FALSE;
    memcpy(destination, source, (length + 1) * sizeof(*destination));
    return TRUE;
}

static BOOL same_path(LPCWSTR a, LPCWSTR b)
{
    return CompareStringOrdinal(a, -1, b, -1, TRUE) == CSTR_EQUAL;
}

static BOOL label_for_path(LPCWSTR path, WCHAR label[EXPLORER_TAB_LABEL])
{
    LPCWSTR name = path;
    if (CompareStringOrdinal(path, -1, L"::{HOME}", -1, TRUE) == CSTR_EQUAL) name = L"Home";
    else if (CompareStringOrdinal(path, -1,
             L"::{645FF040-5081-101B-9F08-00AA002F954E}", -1, TRUE) == CSTR_EQUAL)
        name = L"Recycle Bin";
    else if (!*path) name = L"This PC";
    else {
        LPCWSTR slash = wcsrchr(path, L'\\');
        LPCWSTR colon = wcsrchr(path, L':');
        if (slash && slash[1]) name = slash + 1;
        else if (slash) name = path;
        else if (colon && colon[1]) name = colon + 1;
    }
    size_t length = wcslen(name);
    if (length >= EXPLORER_TAB_LABEL) length = EXPLORER_TAB_LABEL - 1;
    memcpy(label, name, length * sizeof(*label));
    label[length] = 0;
    return TRUE;
}

static BOOL set_label(ExplorerTabs *tabs, unsigned index)
{
    if (index >= tabs->count) return FALSE;
    WCHAR label[EXPLORER_TAB_LABEL];
    if (!label_for_path(tabs->items[index].path, label)) return FALSE;
    TCITEMW item = {.mask = TCIF_TEXT | (tabs->images ? TCIF_IMAGE : 0),
                    .pszText = label, .iImage = 0};
    return (BOOL)SendMessageW(tabs->control, TCM_SETITEMW, index, (LPARAM)&item);
}

static BOOL reserve_tabs(ExplorerTabs *tabs, unsigned needed)
{
    if (needed <= tabs->capacity) return TRUE;
    if (needed > EXPLORER_TAB_LIMIT || needed > SIZE_MAX / sizeof(*tabs->items)) return FALSE;
    unsigned capacity = tabs->capacity ? tabs->capacity : 4;
    while (capacity < needed) {
        if (capacity > EXPLORER_TAB_LIMIT / 2) { capacity = EXPLORER_TAB_LIMIT; break; }
        capacity *= 2;
    }
    ExplorerTabState *items = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                        (SIZE_T)capacity * sizeof(*items));
    if (!items) return FALSE;
    if (tabs->items) {
        memcpy(items, tabs->items, (SIZE_T)tabs->count * sizeof(*items));
        HeapFree(GetProcessHeap(), 0, tabs->items);
    }
    tabs->items = items;
    tabs->capacity = capacity;
    return TRUE;
}

static void push_history(WCHAR history[EXPLORER_TAB_HISTORY][MAX_PATH], unsigned *count,
                         LPCWSTR path)
{
    if (*count && same_path(history[*count - 1], path)) return;
    if (*count == EXPLORER_TAB_HISTORY) {
        memmove(history, history + 1, (EXPLORER_TAB_HISTORY - 1) * sizeof(history[0]));
        --*count;
    }
    path_copy(history[(*count)++], path);
}

static BOOL request_navigation(ExplorerTabs *tabs)
{
    if (tabs->current < 0 || (unsigned)tabs->current >= tabs->count) return FALSE;
    return !tabs->navigate || tabs->navigate(tabs->context, tabs->items[tabs->current].path);
}

static void invalidate_history_transaction(ExplorerTabs *tabs)
{
    if (tabs) tabs->history_transaction.valid = FALSE;
}

static void invalidate_selection_transaction(ExplorerTabs *tabs)
{
    if (tabs) tabs->selection_transaction.valid = FALSE;
}

static BOOL add_tab(ExplorerTabs *tabs, LPCWSTR path, BOOL activate)
{
    if (tabs->count >= EXPLORER_TAB_LIMIT || !reserve_tabs(tabs, tabs->count + 1)) return FALSE;
    ExplorerTabState item;
    memset(&item, 0, sizeof(item));
    item.identity = ++tabs->next_tab_identity;
    if (!item.identity) item.identity = ++tabs->next_tab_identity;
    if (!path_copy(item.path, path)) return FALSE;
    unsigned index = tabs->count;
    WCHAR label[EXPLORER_TAB_LABEL];
    if (!label_for_path(path, label)) return FALSE;
    TCITEMW control_item = {.mask = TCIF_TEXT | (tabs->images ? TCIF_IMAGE : 0),
                            .pszText = label, .iImage = 0};
    LRESULT inserted = SendMessageW(tabs->control, TCM_INSERTITEMW, index, (LPARAM)&control_item);
    if (inserted < 0) return FALSE;
    tabs->items[index] = item;
    ++tabs->count;
    if (activate) {
        int previous = tabs->current;
        invalidate_history_transaction(tabs);
        invalidate_selection_transaction(tabs);
        if (previous != (int)index) ++tabs->activation_generation;
        tabs->current = (int)index;
        SendMessageW(tabs->control, TCM_SETCURSEL, index, 0);
        if (!request_navigation(tabs)) {
            SendMessageW(tabs->control, TCM_DELETEITEM, index, 0);
            --tabs->count;
            tabs->current = previous;
            if (previous >= 0) SendMessageW(tabs->control, TCM_SETCURSEL, previous, 0);
            return FALSE;
        }
    }
    ExplorerTabsLayout(tabs, tabs->layout_x, tabs->layout_y,
                       tabs->layout_width, tabs->layout_height);
    return TRUE;
}

ExplorerTabs *ExplorerTabsCreate(HWND parent, HINSTANCE instance, LPCWSTR initial_path,
                                 ExplorerTabNavigateFn navigate, void *context)
{
    if (!parent || !IsWindow(parent) || !instance || !initial_path) return NULL;
    ExplorerTabs *tabs = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*tabs));
    if (!tabs) return NULL;
    tabs->parent = parent;
    tabs->instance = instance;
    tabs->navigate = navigate;
    tabs->context = context;
    tabs->current = -1;

    tabs->control = CreateWindowExW(0, WC_TABCONTROLW, NULL,
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS |
                                        TCS_FOCUSNEVER | TCS_OWNERDRAWFIXED,
                                    0, 0, 0, 0, parent, NULL, instance, NULL);
    UINT dpi = GetDpiForWindow(parent);
    if (!dpi) dpi = 96;
    SendMessageW(tabs->control, TCM_SETMINTABWIDTH, 0,
                 MulDiv(EXPLORER_TAB_MIN_WIDTH, dpi, 96));
    SendMessageW(tabs->control, TCM_SETPADDING, 0,
                 MAKELONG(MulDiv(12, dpi, 96), MulDiv(6, dpi, 96)));
    tabs->images = ImageList_Create(MulDiv(16, dpi, 96), MulDiv(16, dpi, 96),
                                   ILC_COLOR32 | ILC_MASK, 1, 0);
    if (tabs->images) {
        SHSTOCKICONINFO icon = {.cbSize = sizeof(icon)};
        if (SUCCEEDED(SHGetStockIconInfo(SIID_FOLDER, SHGSI_ICON | SHGSI_SMALLICON, &icon)) &&
            icon.hIcon) {
            ImageList_AddIcon(tabs->images, icon.hIcon);
            DestroyIcon(icon.hIcon);
            SendMessageW(tabs->control, TCM_SETIMAGELIST, 0, (LPARAM)tabs->images);
        } else {
            ImageList_Destroy(tabs->images);
            tabs->images = NULL;
        }
    }
    tabs->add_button = CreateWindowExW(0, L"BUTTON", L"+",
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                       0, 0, 0, 0, parent,
                                       (HMENU)(INT_PTR)EXPLORER_TABS_ID_ADD, instance, NULL);
    tabs->close_button = CreateWindowExW(0, L"BUTTON", L"×",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                         0, 0, 0, 0, parent,
                                         (HMENU)(INT_PTR)EXPLORER_TABS_ID_CLOSE, instance, NULL);
    if (!tabs->control || !tabs->add_button || !tabs->close_button || !add_tab(tabs, initial_path, TRUE)) {
        ExplorerTabsDestroy(tabs);
        return NULL;
    }
    return tabs;
}

void ExplorerTabsDestroy(ExplorerTabs *tabs)
{
    if (!tabs) return;
    if (tabs->control && IsWindow(tabs->control)) DestroyWindow(tabs->control);
    if (tabs->add_button && IsWindow(tabs->add_button)) DestroyWindow(tabs->add_button);
    if (tabs->close_button && IsWindow(tabs->close_button)) DestroyWindow(tabs->close_button);
    if (tabs->images) ImageList_Destroy(tabs->images);
    if (tabs->button_font) DeleteObject(tabs->button_font);
    if (tabs->items) HeapFree(GetProcessHeap(), 0, tabs->items);
    HeapFree(GetProcessHeap(), 0, tabs);
}

void ExplorerTabsLayout(ExplorerTabs *tabs, int x, int y, int width, int height)
{
    if (!tabs) return;
    if (width < 0) width = 0;
    if (height < 0) height = 0;
    tabs->layout_x = x;
    tabs->layout_y = y;
    tabs->layout_width = width;
    tabs->layout_height = height;
    UINT dpi = GetDpiForWindow(tabs->parent);
    if (!dpi) dpi = 96;
    SendMessageW(tabs->control, TCM_SETMINTABWIDTH, 0,
                 MulDiv(EXPLORER_TAB_MIN_WIDTH, dpi, 96));
    SendMessageW(tabs->control, TCM_SETITEMSIZE, 0,
                 MAKELONG(0, MulDiv(36, dpi, 96)));
    SendMessageW(tabs->control, TCM_SETPADDING, 0,
                 MAKELONG(MulDiv(12, dpi, 96), MulDiv(6, dpi, 96)));
    int button_width = MulDiv(EXPLORER_TAB_BUTTON_WIDTH, dpi, 96);
    int button_height = MulDiv(24, dpi, 96);
    /* Leave the same generous breathing room as Explorer's new-tab button. */
    int strip_inset = MulDiv(EXPLORER_TAB_STRIP_INSET, dpi, 96);
    int tab_x = x + strip_inset;
    int tab_width = width > strip_inset ? width - strip_inset : 0;
    int gap = MulDiv(9, dpi, 96);
    SetWindowPos(tabs->control, NULL, tab_x, y, tab_width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);

    RECT last_tab = {0};
    if (tabs->count)
        SendMessageW(tabs->control, TCM_GETITEMRECT, tabs->count - 1, (LPARAM)&last_tab);
    int selected = tabs->current >= 0 ? tabs->current : 0;
    RECT selected_tab = {0};
    if (tabs->count)
        SendMessageW(tabs->control, TCM_GETITEMRECT, selected, (LPARAM)&selected_tab);
    int close_width = MulDiv(20, dpi, 96);
    int close_height = MulDiv(20, dpi, 96);
    int close_x = tab_x + selected_tab.right - close_width - MulDiv(3, dpi, 96);
    int close_y = y + (height - close_height) / 2;
    SetWindowPos(tabs->close_button, HWND_TOP, close_x, close_y, close_width, close_height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);

    int add_x = tab_x + last_tab.right + gap;
    int add_y = y + (height - button_height) / 2;
    if (add_x + button_width <= tab_x + tab_width) {
        SetWindowPos(tabs->add_button, HWND_TOP, add_x, add_y, button_width, button_height,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else {
        ShowWindow(tabs->add_button, SW_HIDE);
    }
    EnableWindow(tabs->close_button, tabs->count != 0);
}

void ExplorerTabsSetFont(ExplorerTabs *tabs, HFONT font)
{
    if (!tabs || !font) return;
    SendMessageW(tabs->control, WM_SETFONT, (WPARAM)font, TRUE);
    UINT dpi = GetDpiForWindow(tabs->parent);
    if (!dpi) dpi = 96;
    HFONT button_font = CreateFontW(-MulDiv(20, dpi, 96), 0, 0, 0, FW_NORMAL,
                                    FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, 0,
                                    DEFAULT_PITCH, L"Segoe UI");
    HFONT previous_font = tabs->button_font;
    if (button_font) {
        tabs->button_font = button_font;
    }
    HFONT display_font = tabs->button_font ? tabs->button_font : font;
    SendMessageW(tabs->add_button, WM_SETFONT, (WPARAM)display_font, TRUE);
    SendMessageW(tabs->close_button, WM_SETFONT, (WPARAM)display_font, TRUE);
    if (button_font && previous_font) DeleteObject(previous_font);
}

HWND ExplorerTabsWindow(const ExplorerTabs *tabs) { return tabs ? tabs->control : NULL; }
int ExplorerTabsCurrentIndex(const ExplorerTabs *tabs) { return tabs ? tabs->current : -1; }

void ExplorerTabsRefreshSystemColors(ExplorerTabs *tabs)
{
    if (!tabs) return;
    if (tabs->control && IsWindow(tabs->control)) InvalidateRect(tabs->control, NULL, TRUE);
    if (tabs->add_button && IsWindow(tabs->add_button))
        InvalidateRect(tabs->add_button, NULL, TRUE);
    if (tabs->close_button && IsWindow(tabs->close_button))
        InvalidateRect(tabs->close_button, NULL, TRUE);
}

BOOL ExplorerTabsGetCurrentPath(const ExplorerTabs *tabs, WCHAR path[MAX_PATH])
{
    return tabs && path && tabs->current >= 0 && (unsigned)tabs->current < tabs->count &&
           path_copy(path, tabs->items[tabs->current].path);
}

BOOL ExplorerTabsSetCurrentPath(ExplorerTabs *tabs, LPCWSTR path, BOOL remember)
{
    if (!tabs || !path || tabs->current < 0 || (unsigned)tabs->current >= tabs->count ||
        wcslen(path) >= MAX_PATH) return FALSE;
    ExplorerTabState *item = &tabs->items[tabs->current];
    if (same_path(item->path, path)) return TRUE;
    invalidate_history_transaction(tabs);
    invalidate_selection_transaction(tabs);
    if (remember) push_history(item->back, &item->back_count, item->path);
    item->forward_count = 0;
    if (!path_copy(item->path, path) || !set_label(tabs, tabs->current)) return FALSE;
    return TRUE;
}

BOOL ExplorerTabsNavigate(ExplorerTabs *tabs, LPCWSTR path)
{
    if (!tabs || tabs->current < 0 || (unsigned)tabs->current >= tabs->count) return FALSE;
    invalidate_history_transaction(tabs);
    invalidate_selection_transaction(tabs);
    ExplorerTabState previous = tabs->items[tabs->current];
    if (!ExplorerTabsSetCurrentPath(tabs, path, TRUE)) return FALSE;
    if (!request_navigation(tabs)) {
        tabs->items[tabs->current] = previous;
        set_label(tabs, tabs->current);
        return FALSE;
    }
    ExplorerTabsLayout(tabs, tabs->layout_x, tabs->layout_y,
                       tabs->layout_width, tabs->layout_height);
    return TRUE;
}

BOOL ExplorerTabsBack(ExplorerTabs *tabs)
{
    if (!tabs || tabs->current < 0 || (unsigned)tabs->current >= tabs->count) return FALSE;
    invalidate_history_transaction(tabs);
    invalidate_selection_transaction(tabs);
    ExplorerTabState *item = &tabs->items[tabs->current];
    if (!item->back_count) return FALSE;
    ExplorerTabState previous = *item;
    push_history(item->forward, &item->forward_count, item->path);
    path_copy(item->path, item->back[--item->back_count]);
    set_label(tabs, tabs->current);
    if (!request_navigation(tabs)) {
        *item = previous;
        set_label(tabs, tabs->current);
        return FALSE;
    }
    return TRUE;
}

BOOL ExplorerTabsForward(ExplorerTabs *tabs)
{
    if (!tabs || tabs->current < 0 || (unsigned)tabs->current >= tabs->count) return FALSE;
    invalidate_history_transaction(tabs);
    invalidate_selection_transaction(tabs);
    ExplorerTabState *item = &tabs->items[tabs->current];
    if (!item->forward_count) return FALSE;
    ExplorerTabState previous = *item;
    push_history(item->back, &item->back_count, item->path);
    path_copy(item->path, item->forward[--item->forward_count]);
    set_label(tabs, tabs->current);
    if (!request_navigation(tabs)) {
        *item = previous;
        set_label(tabs, tabs->current);
        return FALSE;
    }
    return TRUE;
}

static BOOL begin_history_navigation(ExplorerTabs *tabs, ExplorerHistoryDirection direction,
                                     ULONGLONG *token, WCHAR target[MAX_PATH])
{
    if (!tabs || !token || !target || tabs->current < 0 ||
        (unsigned)tabs->current >= tabs->count) return FALSE;
    invalidate_selection_transaction(tabs);
    invalidate_history_transaction(tabs);
    ExplorerTabState *item = &tabs->items[tabs->current];
    unsigned count = direction == EXPLORER_HISTORY_BACK ? item->back_count : item->forward_count;
    if (!count) return FALSE;
    LPCWSTR destination = direction == EXPLORER_HISTORY_BACK
        ? item->back[count - 1] : item->forward[count - 1];
    ExplorerHistoryTransaction transaction;
    memset(&transaction, 0, sizeof(transaction));
    transaction.token = ++tabs->next_navigation_token;
    if (!transaction.token) transaction.token = ++tabs->next_navigation_token;
    transaction.tab_identity = item->identity;
    transaction.activation_generation = tabs->activation_generation;
    transaction.direction = direction;
    transaction.valid = path_copy(transaction.source, item->path) &&
                        path_copy(transaction.target, destination);
    if (!transaction.valid) return FALSE;
    tabs->history_transaction = transaction;
    *token = transaction.token;
    return path_copy(target, destination);
}

BOOL ExplorerTabsBeginBack(ExplorerTabs *tabs, ULONGLONG *token, WCHAR target[MAX_PATH])
{
    return begin_history_navigation(tabs, EXPLORER_HISTORY_BACK, token, target);
}

BOOL ExplorerTabsBeginForward(ExplorerTabs *tabs, ULONGLONG *token, WCHAR target[MAX_PATH])
{
    return begin_history_navigation(tabs, EXPLORER_HISTORY_FORWARD, token, target);
}

BOOL ExplorerTabsIsNavigationTokenCurrent(const ExplorerTabs *tabs, ULONGLONG token)
{
    if (!tabs || !token || !tabs->history_transaction.valid ||
        tabs->history_transaction.token != token || tabs->current < 0 ||
        (unsigned)tabs->current >= tabs->count) return FALSE;
    const ExplorerHistoryTransaction *transaction = &tabs->history_transaction;
    const ExplorerTabState *item = &tabs->items[tabs->current];
    if (item->identity != transaction->tab_identity ||
        tabs->activation_generation != transaction->activation_generation ||
        !same_path(item->path, transaction->source)) return FALSE;
    unsigned count = transaction->direction == EXPLORER_HISTORY_BACK
        ? item->back_count : item->forward_count;
    if (!count) return FALSE;
    LPCWSTR destination = transaction->direction == EXPLORER_HISTORY_BACK
        ? item->back[count - 1] : item->forward[count - 1];
    return same_path(destination, transaction->target);
}

BOOL ExplorerTabsCommitHistoryNavigation(ExplorerTabs *tabs, ULONGLONG token)
{
    if (!ExplorerTabsIsNavigationTokenCurrent(tabs, token)) return FALSE;
    ExplorerHistoryTransaction transaction = tabs->history_transaction;
    ExplorerTabState *item = &tabs->items[tabs->current];
    ExplorerTabState previous = *item;
    if (transaction.direction == EXPLORER_HISTORY_BACK) {
        push_history(item->forward, &item->forward_count, item->path);
        --item->back_count;
    } else {
        push_history(item->back, &item->back_count, item->path);
        --item->forward_count;
    }
    if (!path_copy(item->path, transaction.target) || !set_label(tabs, tabs->current)) {
        *item = previous;
        set_label(tabs, tabs->current);
        return FALSE;
    }
    invalidate_history_transaction(tabs);
    return TRUE;
}

void ExplorerTabsCancelHistoryNavigation(ExplorerTabs *tabs, ULONGLONG token)
{
    if (tabs && token && tabs->history_transaction.valid &&
        tabs->history_transaction.token == token)
        invalidate_history_transaction(tabs);
}

BOOL ExplorerTabsBeginSelect(ExplorerTabs *tabs, int target_index,
                             ULONGLONG *token, WCHAR target[MAX_PATH])
{
    if (!tabs || !token || !target || tabs->current < 0 ||
        (unsigned)tabs->current >= tabs->count || target_index < 0 ||
        (unsigned)target_index >= tabs->count) return FALSE;
    invalidate_selection_transaction(tabs);
    invalidate_history_transaction(tabs);
    ExplorerTabState *source = &tabs->items[tabs->current];
    ExplorerTabState *destination = &tabs->items[target_index];
    ExplorerSelectionTransaction transaction;
    memset(&transaction, 0, sizeof(transaction));
    transaction.token = ++tabs->next_navigation_token;
    if (!transaction.token) transaction.token = ++tabs->next_navigation_token;
    transaction.source_tab_identity = source->identity;
    transaction.target_tab_identity = destination->identity;
    transaction.activation_generation = tabs->activation_generation;
    transaction.valid = path_copy(transaction.target, destination->path);
    if (!transaction.valid || !path_copy(target, destination->path)) return FALSE;
    tabs->selection_transaction = transaction;
    /* TCN_SELCHANGE arrives after the control has already changed selection.
     * Keep the displayed selection aligned with the still-active tab until the
     * destination has been enumerated and committed by the caller. */
    SendMessageW(tabs->control, TCM_SETCURSEL, tabs->current, 0);
    *token = transaction.token;
    return TRUE;
}

BOOL ExplorerTabsIsSelectionTokenCurrent(const ExplorerTabs *tabs, ULONGLONG token)
{
    if (!tabs || !token || !tabs->selection_transaction.valid ||
        tabs->selection_transaction.token != token || tabs->current < 0 ||
        (unsigned)tabs->current >= tabs->count) return FALSE;
    const ExplorerSelectionTransaction *transaction = &tabs->selection_transaction;
    const ExplorerTabState *source = &tabs->items[tabs->current];
    if (source->identity != transaction->source_tab_identity ||
        tabs->activation_generation != transaction->activation_generation) return FALSE;
    for (unsigned index = 0; index < tabs->count; ++index) {
        const ExplorerTabState *target = &tabs->items[index];
        if (target->identity == transaction->target_tab_identity)
            return same_path(target->path, transaction->target);
    }
    return FALSE;
}

BOOL ExplorerTabsCommitSelect(ExplorerTabs *tabs, ULONGLONG token)
{
    if (!ExplorerTabsIsSelectionTokenCurrent(tabs, token)) return FALSE;
    ExplorerSelectionTransaction transaction = tabs->selection_transaction;
    unsigned target_index = tabs->count;
    for (unsigned index = 0; index < tabs->count; ++index) {
        if (tabs->items[index].identity == transaction.target_tab_identity) {
            target_index = index;
            break;
        }
    }
    if (target_index >= tabs->count) return FALSE;
    invalidate_history_transaction(tabs);
    invalidate_selection_transaction(tabs);
    if (tabs->current != (int)target_index) ++tabs->activation_generation;
    tabs->current = (int)target_index;
    SendMessageW(tabs->control, TCM_SETCURSEL, target_index, 0);
    ExplorerTabsLayout(tabs, tabs->layout_x, tabs->layout_y,
                       tabs->layout_width, tabs->layout_height);
    return TRUE;
}

void ExplorerTabsCancelSelect(ExplorerTabs *tabs, ULONGLONG token)
{
    if (tabs && token && tabs->selection_transaction.valid &&
        tabs->selection_transaction.token == token)
        invalidate_selection_transaction(tabs);
}

BOOL ExplorerTabsCanBack(const ExplorerTabs *tabs)
{
    return tabs && tabs->current >= 0 && (unsigned)tabs->current < tabs->count &&
           tabs->items[tabs->current].back_count != 0;
}

BOOL ExplorerTabsCanForward(const ExplorerTabs *tabs)
{
    return tabs && tabs->current >= 0 && (unsigned)tabs->current < tabs->count &&
           tabs->items[tabs->current].forward_count != 0;
}

BOOL ExplorerTabsHandleNotify(ExplorerTabs *tabs, const NMHDR *header)
{
    if (!tabs || !header || header->hwndFrom != tabs->control || header->code != TCN_SELCHANGE)
        return FALSE;
    int selected = (int)SendMessageW(tabs->control, TCM_GETCURSEL, 0, 0);
    if (selected < 0 || (unsigned)selected >= tabs->count) return TRUE;
    int previous = tabs->current;
    if (previous != selected) {
        invalidate_history_transaction(tabs);
        invalidate_selection_transaction(tabs);
        ++tabs->activation_generation;
    }
    tabs->current = selected;
    if (!request_navigation(tabs)) {
        tabs->current = previous;
        if (previous >= 0 && (unsigned)previous < tabs->count)
            SendMessageW(tabs->control, TCM_SETCURSEL, previous, 0);
    }
    ExplorerTabsLayout(tabs, tabs->layout_x, tabs->layout_y,
                       tabs->layout_width, tabs->layout_height);
    return TRUE;
}

BOOL ExplorerTabsHandleCommand(ExplorerTabs *tabs, int command_id)
{
    if (!tabs) return FALSE;
    if (command_id == EXPLORER_TABS_ID_ADD) return add_tab(tabs, L"", TRUE);
    if (command_id != EXPLORER_TABS_ID_CLOSE) return FALSE;
    if (tabs->current < 0 || (unsigned)tabs->current >= tabs->count) return TRUE;
    unsigned index = (unsigned)tabs->current;
    invalidate_history_transaction(tabs);
    invalidate_selection_transaction(tabs);
    if (tabs->count == 1) {
        ExplorerTabState *item = &tabs->items[index];
        ExplorerTabState previous = *item;
        item->back_count = item->forward_count = 0;
        item->path[0] = 0;
        set_label(tabs, index);
        if (!request_navigation(tabs)) {
            *item = previous;
            set_label(tabs, index);
        }
        return TRUE;
    }
    int next = index + 1 < tabs->count ? (int)index + 1 : (int)index - 1;
    ++tabs->activation_generation;
    tabs->current = next;
    SendMessageW(tabs->control, TCM_SETCURSEL, next, 0);
    if (!request_navigation(tabs)) {
        /* Keep the closing tab and its independent history intact when the
           replacement location no longer exists or cannot be opened. */
        tabs->current = (int)index;
        SendMessageW(tabs->control, TCM_SETCURSEL, index, 0);
        return TRUE;
    }
    if (!SendMessageW(tabs->control, TCM_DELETEITEM, index, 0)) {
        tabs->current = (int)index;
        SendMessageW(tabs->control, TCM_SETCURSEL, index, 0);
        request_navigation(tabs);
        return TRUE;
    }
    memmove(tabs->items + index, tabs->items + index + 1,
            (tabs->count - index - 1) * sizeof(*tabs->items));
    --tabs->count;
    tabs->current = next > (int)index ? next - 1 : next;
    SendMessageW(tabs->control, TCM_SETCURSEL, tabs->current, 0);
    ExplorerTabsLayout(tabs, tabs->layout_x, tabs->layout_y,
                       tabs->layout_width, tabs->layout_height);
    return TRUE;
}

static COLORREF tab_text_color(UINT state)
{
    return GetSysColor((state & (ODS_DISABLED | ODS_GRAYED)) ? COLOR_GRAYTEXT : COLOR_BTNTEXT);
}

BOOL ExplorerTabsDrawItem(ExplorerTabs *tabs, const DRAWITEMSTRUCT *item)
{
    if (!tabs || !item || !item->hDC) return FALSE;
    HDC dc = item->hDC;
    if (item->CtlType == ODT_TAB && item->hwndItem == tabs->control) {
        WCHAR caption[EXPLORER_TAB_LABEL] = {0};
        TCITEMW tab = {.mask = TCIF_TEXT | TCIF_IMAGE,
                       .pszText = caption, .cchTextMax = ARRAYSIZE(caption)};
        SendMessageW(tabs->control, TCM_GETITEMW, item->itemID, (LPARAM)&tab);
        BOOL selected = (item->itemState & ODS_SELECTED) != 0;
        int theme_state = selected ? TIS_SELECTED :
                          (item->itemState & ODS_HOTLIGHT) ? TIS_HOT : TIS_NORMAL;
        HANDLE theme = control_theme_open(tabs->control, L"TAB");
        COLORREF strip = control_theme_color(theme, TABP_TABITEM, TIS_NORMAL,
                                              TMT_FILLCOLOR, GetSysColor(COLOR_3DFACE));
        /* Owner-drawn tab items must repaint their whole surface every time;
           otherwise switching tabs can leave stale rounded-card pixels. */
        HBRUSH strip_brush = CreateSolidBrush(strip);
        if (strip_brush) {
            FillRect(dc, &item->rcItem, strip_brush);
            DeleteObject(strip_brush);
        }
        if (selected) {
            RECT r = item->rcItem;
            InflateRect(&r, -1, -1);
            int dpi = (int)GetDpiForWindow(tabs->parent);
            if (dpi <= 0) dpi = 96;
            if (!control_theme_background(theme, dc, TABP_TABITEM, TIS_SELECTED, &r)) {
                COLORREF color = control_theme_color(theme, TABP_TABITEM, TIS_SELECTED,
                                                      TMT_FILLCOLOR, strip);
                COLORREF border = control_theme_color(theme, TABP_TABITEM, TIS_SELECTED,
                                                       3801, color);
                HBRUSH brush = CreateSolidBrush(color);
                HPEN pen = CreatePen(PS_SOLID, 1, border);
                HGDIOBJ old_brush = brush ? SelectObject(dc, brush) : NULL;
                HGDIOBJ old_pen = pen ? SelectObject(dc, pen) : NULL;
                RoundRect(dc, r.left, r.top, r.right, r.bottom,
                          MulDiv(10, dpi, 96), MulDiv(10, dpi, 96));
                if (old_brush) SelectObject(dc, old_brush);
                if (old_pen) SelectObject(dc, old_pen);
                if (brush) DeleteObject(brush);
                if (pen) DeleteObject(pen);
            }
        }
        int dpi = (int)GetDpiForWindow(tabs->parent);
        if (dpi <= 0) dpi = 96;
        int x = item->rcItem.left + MulDiv(14, dpi, 96);
        int icon_size = MulDiv(16, dpi, 96);
        if (tabs->images && tab.iImage >= 0) {
            ImageList_Draw(tabs->images, tab.iImage, dc, x,
                           (item->rcItem.top + item->rcItem.bottom - icon_size) / 2,
                           ILD_TRANSPARENT);
            x += icon_size + MulDiv(12, dpi, 96);
        }
        RECT text = item->rcItem;
        text.left = x;
        text.right -= MulDiv(34, dpi, 96);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, control_theme_color(theme, TABP_TABITEM, theme_state,
            TMT_TEXTCOLOR, tab_text_color(item->itemState)));
        DrawTextW(dc, caption, -1, &text,
                  DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);
        control_theme_close(theme);
        return TRUE;
    }
    if (item->CtlType != ODT_BUTTON ||
        (item->CtlID != EXPLORER_TABS_ID_ADD && item->CtlID != EXPLORER_TABS_ID_CLOSE))
        return FALSE;
    RECT r = item->rcItem;
    HANDLE theme = control_theme_open(tabs->control, L"TAB");
    COLORREF background_color = control_theme_color(theme, TABP_PANE, 0, TMT_FILLCOLOR,
                                                     GetSysColor(COLOR_BTNFACE));
    HBRUSH background = CreateSolidBrush(background_color);
    if (background) FillRect(dc, &r, background);
    if (background) DeleteObject(background);
    if ((item->itemState & ODS_HOTLIGHT) && !(item->itemState & ODS_SELECTED)) {
        COLORREF hover_color = control_theme_color(theme, TABP_TABITEM, TIS_HOT,
                                                    TMT_FILLCOLOR, background_color);
        HBRUSH hover = CreateSolidBrush(hover_color);
        if (hover) FillRect(dc, &r, hover);
        if (hover) DeleteObject(hover);
    }
    WCHAR symbol[2] = {item->CtlID == EXPLORER_TABS_ID_ADD ? L'+' : L'×', 0};
    HGDIOBJ old_font = tabs->button_font ? SelectObject(dc, tabs->button_font) : NULL;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, control_theme_color(theme, TABP_TABITEM,
        (item->itemState & ODS_DISABLED) ? TIS_DISABLED :
        (item->itemState & ODS_HOTLIGHT) ? TIS_HOT : TIS_NORMAL,
        TMT_TEXTCOLOR, tab_text_color(item->itemState)));
    DrawTextW(dc, symbol, 1, &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    if (old_font) SelectObject(dc, old_font);
    control_theme_close(theme);
    return TRUE;
}
