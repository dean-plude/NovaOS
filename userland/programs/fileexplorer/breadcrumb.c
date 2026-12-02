#include "breadcrumb.h"

#include <stdint.h>
#include <shellapi.h>
#include <string.h>
#include <wchar.h>

#define EXPLORER_BREADCRUMB_SEGMENT_LIMIT (MAX_PATH / 2 + 2)
#define EXPLORER_BREADCRUMB_MENU_LIMIT 12000u
#define EXPLORER_BREADCRUMB_MENU_COMMAND_BASE 1u

typedef struct ExplorerBreadcrumbSegment {
    WCHAR path[MAX_PATH];
    WCHAR label[MAX_PATH];
    int image;
} ExplorerBreadcrumbSegment;

typedef struct ExplorerBreadcrumbChild {
    WCHAR path[MAX_PATH];
} ExplorerBreadcrumbChild;

struct ExplorerBreadcrumb {
    HWND parent;
    HWND toolbar;
    HINSTANCE instance;
    ExplorerBreadcrumbNavigateFn navigate;
    void *context;
    WCHAR path[MAX_PATH];
    HIMAGELIST images;
    ExplorerBreadcrumbSegment *segments;
    unsigned segment_count;
    HFONT font;
};

#define EXPLORER_BREADCRUMB_SEPARATOR_BASE 6000
static BOOL show_children(ExplorerBreadcrumb *breadcrumb, unsigned index,
                          const RECT *button_rect);

static BOOL copy_path(WCHAR destination[MAX_PATH], LPCWSTR source)
{
    if (!source) return FALSE;
    size_t length = wcslen(source);
    if (length >= MAX_PATH) return FALSE;
    memcpy(destination, source, (length + 1) * sizeof(*destination));
    return TRUE;
}

static BOOL append_path(WCHAR path[MAX_PATH], LPCWSTR component)
{
    size_t length = wcslen(path), component_length = wcslen(component);
    BOOL separator = length && path[length - 1] != L'\\';
    if (length + (size_t)separator + component_length >= MAX_PATH) return FALSE;
    if (separator) path[length++] = L'\\';
    memcpy(path + length, component, (component_length + 1) * sizeof(*path));
    return TRUE;
}

static BOOL add_segment(ExplorerBreadcrumbSegment *segments, unsigned *count,
                        LPCWSTR path, LPCWSTR label)
{
    if (*count >= EXPLORER_BREADCRUMB_SEGMENT_LIMIT) return FALSE;
    ExplorerBreadcrumbSegment *segment = &segments[*count];
    if (!copy_path(segment->path, path) || !copy_path(segment->label, label)) return FALSE;
    segment->image = CompareStringOrdinal(label, -1, L"This PC", -1, TRUE) == CSTR_EQUAL
                         ? 0 : I_IMAGENONE;
    ++*count;
    return TRUE;
}

static BOOL parse_path(LPCWSTR path, ExplorerBreadcrumbSegment **out_segments, unsigned *out_count)
{
    *out_segments = NULL;
    *out_count = 0;
    if (!path || wcslen(path) >= MAX_PATH) return FALSE;
    ExplorerBreadcrumbSegment *segments = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
        (SIZE_T)EXPLORER_BREADCRUMB_SEGMENT_LIMIT * sizeof(*segments));
    if (!segments) return FALSE;
    unsigned count = 0;
    size_t length = wcslen(path);

    /* Home and This PC are namespace locations rather than filesystem paths;
     * keep them as a single native button and let the caller navigate them. */
    if (!path[0] || CompareStringOrdinal(path, -1, L"::{HOME}", -1, TRUE) == CSTR_EQUAL) {
        BOOL ok = add_segment(segments, &count, path, path[0] ? L"Home" : L"This PC");
        if (!ok) { HeapFree(GetProcessHeap(), 0, segments); return FALSE; }
        *out_segments = segments;
        *out_count = count;
        return TRUE;
    }
    if (CompareStringOrdinal(path, -1,
            L"::{645FF040-5081-101B-9F08-00AA002F954E}", -1, TRUE) == CSTR_EQUAL) {
        if (!add_segment(segments, &count, path, L"Recycle Bin")) goto invalid;
        *out_segments = segments;
        *out_count = count;
        return TRUE;
    }

    if (((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) &&
        path[1] == L':' && (path[2] == L'\\' || path[2] == L'/')) {
        WCHAR prefix[4] = {path[0], L':', L'\\', 0};
        if (!add_segment(segments, &count, prefix, L"This PC")) goto invalid;
        size_t position = 3;
        while (position < length) {
            while (position < length && (path[position] == L'\\' || path[position] == L'/')) ++position;
            if (position == length) break;
            size_t start = position;
            while (position < length && path[position] != L'\\' && path[position] != L'/') ++position;
            size_t chars = position - start;
            WCHAR component[MAX_PATH], next[MAX_PATH];
            if (!chars || chars >= MAX_PATH) goto invalid;
            memcpy(component, path + start, chars * sizeof(*component));
            component[chars] = 0;
            if (!copy_path(next, segments[count - 1].path) || !append_path(next, component) ||
                !add_segment(segments, &count, next, component)) goto invalid;
        }
    } else if (length >= 2 && path[0] == L'\\' && path[1] == L'\\') {
        WCHAR prefix[MAX_PATH] = L"\\\\";
        size_t position = 2;
        while (position < length) {
            while (position < length && (path[position] == L'\\' || path[position] == L'/')) ++position;
            if (position == length) break;
            size_t start = position;
            while (position < length && path[position] != L'\\' && path[position] != L'/') ++position;
            size_t chars = position - start;
            WCHAR component[MAX_PATH];
            if (!chars || chars >= MAX_PATH) goto invalid;
            memcpy(component, path + start, chars * sizeof(*component));
            component[chars] = 0;
            if (!append_path(prefix, component) || !add_segment(segments, &count, prefix, component))
                goto invalid;
        }
        if (!count && !add_segment(segments, &count, L"\\\\", L"\\\\")) goto invalid;
    } else {
        /* Preserve unknown absolute namespace names as opaque native segments. */
        if (!add_segment(segments, &count, path, path)) goto invalid;
    }

    if (!count) goto invalid;
    *out_segments = segments;
    *out_count = count;
    return TRUE;

invalid:
    HeapFree(GetProcessHeap(), 0, segments);
    return FALSE;
}

static void delete_buttons(ExplorerBreadcrumb *breadcrumb)
{
    LRESULT count = SendMessageW(breadcrumb->toolbar, TB_BUTTONCOUNT, 0, 0);
    while (count-- > 0) SendMessageW(breadcrumb->toolbar, TB_DELETEBUTTON, 0, 0);
}

static BOOL rebuild_buttons(ExplorerBreadcrumb *breadcrumb,
                            const ExplorerBreadcrumbSegment *segments, unsigned count)
{
    if (!breadcrumb || !breadcrumb->toolbar || !IsWindow(breadcrumb->toolbar) || !count ||
        count > EXPLORER_BREADCRUMB_SEGMENT_LIMIT) return FALSE;
    SIZE_T chars = 1;
    for (unsigned i = 0; i < count; ++i) {
        SIZE_T label_length = wcslen(segments[i].label);
        SIZE_T separator_length = i + 1 < count ? 2 : 0;
        if (chars > SIZE_MAX - label_length - 1 - separator_length) return FALSE;
        chars += label_length + 1 + separator_length;
    }
    unsigned button_count = count * 2 - 1;
    if (chars > SIZE_MAX / sizeof(WCHAR) ||
        button_count > SIZE_MAX / sizeof(TBBUTTON)) return FALSE;
    WCHAR *labels = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, chars * sizeof(WCHAR));
    TBBUTTON *buttons = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                  (SIZE_T)button_count * sizeof(*buttons));
    if (!labels || !buttons) {
        if (labels) HeapFree(GetProcessHeap(), 0, labels);
        if (buttons) HeapFree(GetProcessHeap(), 0, buttons);
        return FALSE;
    }
    SIZE_T offset = 0;
    for (unsigned i = 0; i < count; ++i) {
        SIZE_T length = wcslen(segments[i].label);
        memcpy(labels + offset, segments[i].label, (length + 1) * sizeof(WCHAR));
        offset += length + 1;
        if (i + 1 < count) {
            labels[offset++] = L'›';
            labels[offset++] = 0;
        }
    }

    delete_buttons(breadcrumb);
    int first_string = (int)SendMessageW(breadcrumb->toolbar, TB_ADDSTRINGW, 0, (LPARAM)labels);
    BOOL ok = first_string >= 0;
    for (unsigned i = 0; ok && i < count; ++i) {
        unsigned segment_button = i * 2;
        buttons[segment_button].iBitmap = breadcrumb->images ? segments[i].image : I_IMAGENONE;
        buttons[segment_button].idCommand = EXPLORER_BREADCRUMB_COMMAND_BASE + (int)i;
        buttons[segment_button].fsState = TBSTATE_ENABLED;
        buttons[segment_button].fsStyle = BTNS_AUTOSIZE | BTNS_SHOWTEXT;
        buttons[segment_button].iString = first_string + (int)segment_button;
        if (i + 1 < count) {
            unsigned separator_button = segment_button + 1;
            buttons[separator_button].iBitmap = I_IMAGENONE;
            buttons[separator_button].idCommand = EXPLORER_BREADCRUMB_SEPARATOR_BASE + (int)i;
            buttons[separator_button].fsState = TBSTATE_ENABLED;
            buttons[separator_button].fsStyle = BTNS_AUTOSIZE | BTNS_SHOWTEXT | BTNS_NOPREFIX;
            buttons[separator_button].iString = first_string + (int)separator_button;
        }
    }
    if (ok) ok = SendMessageW(breadcrumb->toolbar, TB_ADDBUTTONSW, button_count,
                               (LPARAM)buttons) != 0;
    if (!ok) delete_buttons(breadcrumb);
    else {
        SendMessageW(breadcrumb->toolbar, TB_AUTOSIZE, 0, 0);
        InvalidateRect(breadcrumb->toolbar, NULL, TRUE);
    }
    HeapFree(GetProcessHeap(), 0, labels);
    HeapFree(GetProcessHeap(), 0, buttons);
    return ok;
}

ExplorerBreadcrumb *ExplorerBreadcrumbCreate(HWND parent, HINSTANCE instance,
                                               LPCWSTR initial_path,
                                               ExplorerBreadcrumbNavigateFn navigate,
                                               void *context)
{
    if (!parent || !IsWindow(parent) || !instance || !initial_path || !navigate) return NULL;
    ExplorerBreadcrumb *breadcrumb = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*breadcrumb));
    if (!breadcrumb) return NULL;
    breadcrumb->parent = parent;
    breadcrumb->instance = instance;
    breadcrumb->navigate = navigate;
    breadcrumb->context = context;
    InitCommonControls();
    breadcrumb->toolbar = CreateWindowExW(WS_EX_CLIENTEDGE, TOOLBARCLASSNAMEW, NULL,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CCS_NORESIZE | CCS_NOPARENTALIGN |
            CCS_NODIVIDER | TBSTYLE_FLAT | TBSTYLE_LIST | TBSTYLE_TOOLTIPS,
        0, 0, 0, 0, parent, NULL, instance, NULL);
    if (!breadcrumb->toolbar) {
        ExplorerBreadcrumbDestroy(breadcrumb);
        return NULL;
    }
    SendMessageW(breadcrumb->toolbar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    /* The Oracle uses a white address field over the neutral system bands. */
    SendMessageW(breadcrumb->toolbar, CCM_SETBKCOLOR, 0, RGB(255, 255, 255));
    SendMessageW(breadcrumb->toolbar, TB_SETEXTENDEDSTYLE, 0, TBSTYLE_EX_DRAWDDARROWS);
    UINT dpi = GetDpiForWindow(parent);
    if (!dpi) dpi = 96;
    int icon_size = MulDiv(16, dpi, 96);
    breadcrumb->images = ImageList_Create(icon_size, icon_size, ILC_COLOR32 | ILC_MASK, 1, 0);
    if (breadcrumb->images) {
        SHSTOCKICONINFO stock = {.cbSize = sizeof(stock)};
        if (SUCCEEDED(SHGetStockIconInfo(SIID_DRIVEFIXED,
                                         SHGSI_ICON | SHGSI_SMALLICON, &stock)) && stock.hIcon) {
            if (ImageList_AddIcon(breadcrumb->images, stock.hIcon) >= 0)
                SendMessageW(breadcrumb->toolbar, TB_SETIMAGELIST, 0,
                             (LPARAM)breadcrumb->images);
            DestroyIcon(stock.hIcon);
        }
        if (ImageList_GetImageCount(breadcrumb->images) == 0) {
            ImageList_Destroy(breadcrumb->images);
            breadcrumb->images = NULL;
        }
    }
    if (!ExplorerBreadcrumbSetPath(breadcrumb, initial_path)) {
        ExplorerBreadcrumbDestroy(breadcrumb);
        return NULL;
    }
    return breadcrumb;
}

void ExplorerBreadcrumbDestroy(ExplorerBreadcrumb *breadcrumb)
{
    if (!breadcrumb) return;
    if (breadcrumb->toolbar && IsWindow(breadcrumb->toolbar)) DestroyWindow(breadcrumb->toolbar);
    if (breadcrumb->images) ImageList_Destroy(breadcrumb->images);
    if (breadcrumb->segments) HeapFree(GetProcessHeap(), 0, breadcrumb->segments);
    HeapFree(GetProcessHeap(), 0, breadcrumb);
}

void ExplorerBreadcrumbLayout(ExplorerBreadcrumb *breadcrumb, int x, int y, int width, int height)
{
    if (!breadcrumb || !breadcrumb->toolbar) return;
    if (width < 0) width = 0;
    if (height < 0) height = 0;
    SetWindowPos(breadcrumb->toolbar, NULL, x, y, width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    RECT client;
    if (GetClientRect(breadcrumb->toolbar, &client)) {
        int client_height = client.bottom - client.top;
        if (client_height > 0)
            SendMessageW(breadcrumb->toolbar, TB_SETBUTTONSIZE, 0,
                         MAKELONG(0, client_height));
    }
}

BOOL ExplorerBreadcrumbSetPath(ExplorerBreadcrumb *breadcrumb, LPCWSTR path)
{
    if (!breadcrumb || !path || wcslen(path) >= MAX_PATH) return FALSE;
    ExplorerBreadcrumbSegment *segments = NULL;
    unsigned count = 0;
    if (!parse_path(path, &segments, &count)) return FALSE;
    if (!rebuild_buttons(breadcrumb, segments, count)) {
        HeapFree(GetProcessHeap(), 0, segments);
        return FALSE;
    }
    if (breadcrumb->segments) HeapFree(GetProcessHeap(), 0, breadcrumb->segments);
    breadcrumb->segments = segments;
    breadcrumb->segment_count = count;
    copy_path(breadcrumb->path, path);
    return TRUE;
}

void ExplorerBreadcrumbSetFont(ExplorerBreadcrumb *breadcrumb, HFONT font)
{
    if (!breadcrumb || !breadcrumb->toolbar || !font) return;
    breadcrumb->font = font;
    SendMessageW(breadcrumb->toolbar, WM_SETFONT, (WPARAM)font, TRUE);
}

void ExplorerBreadcrumbRefreshSystemColors(ExplorerBreadcrumb *breadcrumb)
{
    if (!breadcrumb || !breadcrumb->toolbar || !IsWindow(breadcrumb->toolbar)) return;
    /* Preserve the address-field surface shown by the Explorer reference. */
    SendMessageW(breadcrumb->toolbar, CCM_SETBKCOLOR, 0, RGB(255, 255, 255));
    InvalidateRect(breadcrumb->toolbar, NULL, TRUE);
}

HWND ExplorerBreadcrumbWindow(const ExplorerBreadcrumb *breadcrumb)
{
    return breadcrumb ? breadcrumb->toolbar : NULL;
}

static BOOL join_child_path(LPCWSTR folder, LPCWSTR name, WCHAR path[MAX_PATH])
{
    return copy_path(path, folder) && append_path(path, name);
}

static ExplorerBreadcrumbChild *enumerate_children(LPCWSTR folder, unsigned *count)
{
    *count = 0;
    WCHAR pattern[MAX_PATH];
    if (!copy_path(pattern, folder)) return NULL;
    size_t length = wcslen(pattern);
    if (length && pattern[length - 1] != L'\\' && pattern[length - 1] != L'/') {
        if (length + 2 >= MAX_PATH) return NULL;
        pattern[length++] = L'\\';
    }
    if (length + 2 >= MAX_PATH) return NULL;
    pattern[length++] = L'*';
    pattern[length] = 0;

    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW(pattern, &data);
    if (find == INVALID_HANDLE_VALUE) return NULL;
    unsigned capacity = 0;
    ExplorerBreadcrumbChild *items = NULL;
    do {
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            !lstrcmpW(data.cFileName, L".") || !lstrcmpW(data.cFileName, L"..")) continue;
        if (*count == EXPLORER_BREADCRUMB_MENU_LIMIT) break;
        if (*count == capacity) {
            unsigned next = capacity ? capacity * 2 : 16;
            if (next > EXPLORER_BREADCRUMB_MENU_LIMIT) next = EXPLORER_BREADCRUMB_MENU_LIMIT;
            if (next > SIZE_MAX / sizeof(*items)) break;
            ExplorerBreadcrumbChild *grown = items
                ? HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, items, (SIZE_T)next * sizeof(*items))
                : HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)next * sizeof(*items));
            if (!grown) break;
            items = grown;
            capacity = next;
        }
        if (!join_child_path(folder, data.cFileName, items[*count].path)) continue;
        ++*count;
    } while (FindNextFileW(find, &data));
    FindClose(find);
    return items;
}

static BOOL navigate_to(ExplorerBreadcrumb *breadcrumb, LPCWSTR path)
{
    if (!breadcrumb || !breadcrumb->navigate || !path) return FALSE;
    if (!breadcrumb->navigate(breadcrumb->context, path)) return FALSE;
    ExplorerBreadcrumbSetPath(breadcrumb, path);
    return TRUE;
}

BOOL ExplorerBreadcrumbHandleCommand(ExplorerBreadcrumb *breadcrumb, int command_id)
{
    if (!breadcrumb) return FALSE;
    if (command_id >= EXPLORER_BREADCRUMB_SEPARATOR_BASE &&
        command_id < EXPLORER_BREADCRUMB_SEPARATOR_BASE + (int)breadcrumb->segment_count) {
        unsigned index = (unsigned)(command_id - EXPLORER_BREADCRUMB_SEPARATOR_BASE);
        if (index + 1 >= breadcrumb->segment_count) return FALSE;
        RECT button_rect;
        int button_index = (int)(index * 2 + 1);
        if (!SendMessageW(breadcrumb->toolbar, TB_GETITEMRECT, button_index,
                          (LPARAM)&button_rect)) return FALSE;
        return show_children(breadcrumb, index, &button_rect);
    }
    if (command_id < EXPLORER_BREADCRUMB_COMMAND_BASE) return FALSE;
    unsigned index = (unsigned)(command_id - EXPLORER_BREADCRUMB_COMMAND_BASE);
    if (index >= breadcrumb->segment_count) return FALSE;
    return navigate_to(breadcrumb, breadcrumb->segments[index].path);
}

static BOOL show_children(ExplorerBreadcrumb *breadcrumb, unsigned index,
                          const RECT *button_rect)
{
    if (index >= breadcrumb->segment_count || !button_rect) return FALSE;
    LPCWSTR folder = breadcrumb->segments[index].path;
    DWORD attributes = folder[0] ? GetFileAttributesW(folder) : INVALID_FILE_ATTRIBUTES;
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) return TRUE;

    unsigned count = 0;
    ExplorerBreadcrumbChild *items = enumerate_children(folder, &count);
    HMENU menu = CreatePopupMenu();
    if (!menu) {
        if (items) HeapFree(GetProcessHeap(), 0, items);
        return TRUE;
    }
    for (unsigned i = 0; i < count; ++i)
        if (!AppendMenuW(menu, MF_STRING, EXPLORER_BREADCRUMB_MENU_COMMAND_BASE + i,
                         items[i].path + wcslen(folder) + (items[i].path[wcslen(folder)] == L'\\' ? 1 : 0)))
            break;
    if (!count) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"No subfolders");

    POINT point = {button_rect->left, button_rect->bottom};
    ClientToScreen(breadcrumb->toolbar, &point);
    SetForegroundWindow(breadcrumb->parent);
    UINT command = (UINT)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                                        point.x, point.y, 0, breadcrumb->parent, NULL);
    PostMessageW(breadcrumb->parent, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (command >= EXPLORER_BREADCRUMB_MENU_COMMAND_BASE) {
        unsigned selected = command - EXPLORER_BREADCRUMB_MENU_COMMAND_BASE;
        if (selected < count) navigate_to(breadcrumb, items[selected].path);
    }
    if (items) HeapFree(GetProcessHeap(), 0, items);
    return TRUE;
}

BOOL ExplorerBreadcrumbHandleNotify(ExplorerBreadcrumb *breadcrumb, const NMHDR *header)
{
    if (!breadcrumb || !header || header->hwndFrom != breadcrumb->toolbar ||
        header->code != TBN_DROPDOWN) return FALSE;
    const NMTOOLBARW *drop = (const NMTOOLBARW *)header;
    if (drop->iItem < EXPLORER_BREADCRUMB_COMMAND_BASE) return TRUE;
    unsigned index = (unsigned)(drop->iItem - EXPLORER_BREADCRUMB_COMMAND_BASE);
    if (index >= breadcrumb->segment_count) return TRUE;
    show_children(breadcrumb, index, &drop->rcButton);
    return TRUE;
}
