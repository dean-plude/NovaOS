/* File Explorer is a Win32 application with a process-owned directory model. */
#include <windows.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <shellapi.h>

#include "fileexplorer/directory.h"
#include "fileexplorer/icons.h"
#include "fileexplorer/preview.h"
#include "explorer/icon_set.h"
#include "../../include/nova_wm_explorer.h"

LPWSTR *WINAPI CommandLineToArgvW(LPCWSTR, int *);

#define NOVA_NATIVE_SYSTEM_PALETTE
#include "native_window_paint.h"
#define EXPLORER_RECT NATIVE_RECT
#include "../../kernel/apps/explorer_layout.h"

static ExplorerDirectory directory;
static NovaWmExplorerPaint view;
static WCHAR history[32][MAX_PATH];
static unsigned history_count;
static WCHAR forward_history[32][MAX_PATH];
static unsigned forward_history_count;
static int selection = -1, first;
static char status[80];
static ExplorerPreview preview;
static int preview_selection = -1;
static HFONT bold;
static bool aurora;
static WCHAR file_icon_pack[MAX_PATH];
static struct {
    SIZE_T entry;
    HICON icon;
    bool resolved;
} row_icons[NOVA_WM_EXPLORER_MAX_ROWS];

static bool selected_path(WCHAR path[MAX_PATH]);
#define NOVA_GLYPH_WIN32
#include "../../kernel/apps/glyph_view.h"
#include "../../kernel/apps/file_browser_glyph_points.h"

static void AppDrawGlyph(Glyph g, int x, int y, int s, GdiColor c)
{
    switch (g) {
#include "../../kernel/apps/file_browser_glyphs.inc"
    default: break;
    }
}

static void clear_row_icons(void)
{
    for (unsigned i = 0; i < ARRAYSIZE(row_icons); ++i)
        if (row_icons[i].icon) DestroyIcon(row_icons[i].icon);
    memset(row_icons, 0, sizeof(row_icons));
}

static bool refresh_file_icons(void)
{
    if (!ShellIconSetTrack(file_icon_pack)) return false;
    clear_row_icons();
    preview_selection = -1;
    return true;
}

static void paint_row_icon(unsigned index, const NovaWmIconPaint *fallback, const UINT32 *argb,
                           int x, int y, int side)
{
    (void)argb;
    SIZE_T entry = (SIZE_T)first + index;
    unsigned slot = (unsigned)(entry % ARRAYSIZE(row_icons));
    if (!row_icons[slot].resolved || row_icons[slot].entry != entry) {
        if (row_icons[slot].icon) DestroyIcon(row_icons[slot].icon);
        row_icons[slot].icon = NULL;
        row_icons[slot].entry = entry;
        row_icons[slot].resolved = true;
        WCHAR path[MAX_PATH];
        if (entry < directory.count && ExplorerJoinPath(path, directory.path, directory.entries[entry].name))
            row_icons[slot].icon = ExplorerFileIcon(path, directory.entries[entry].attributes, file_icon_pack, px(side));
    }
    if (row_icons[slot].icon)
        DrawIconEx(dc, px(x), px(y), row_icons[slot].icon, px(side), px(side), 0, NULL, DI_NORMAL);
    else
        AppDrawGlyph(fallback->kind == NOVA_WM_ICON_FOLDER ? GL_FOLDER : GL_FILE, x, y, side, UI_TEXT2);
}

static void UiPaintScrollbar(const NovaWmScrollPaint *bar, GdiRect c)
{
    if (bar->max <= bar->page || bar->height <= 0) return;
    GdiRect rect = EXPLORER_RECT(c.x + bar->x, c.y + bar->y, bar->width, bar->height);
    GdiFillRect(rect, UI_PANEL);
    int track = rect.h - 4;
    if (track <= 0) return;
    int thumb = MulDiv(track, bar->page, bar->max);
    if (thumb < 8) thumb = track < 8 ? track : 8;
    int y = rect.y + 2 + MulDiv(track - thumb, bar->pos, bar->max - bar->page);
    GdiRoundRect(EXPLORER_RECT(rect.x + 3, y, rect.w - 6, thumb), 3, UI_HOVER, GDI_TRANSPARENT);
}

#define EXPLORER_DRAW_ROW_ICON paint_row_icon
#include "../../kernel/apps/explorer_chrome.inc"
#undef EXPLORER_DRAW_ROW_ICON

static const struct { const char *name; const WCHAR *path; Glyph glyph; } places[] = {
    {"This PC", L"", GL_PC}, {"Documents", L"C:\\Documents", GL_DOCUMENTS},
    {"Downloads", L"C:\\Downloads", GL_DOWNLOADS}, {"Pictures", L"C:\\Pictures", GL_PICTURES},
    {"Personal", L"C:\\Personal", GL_PERSON}, {"Projects", L"C:\\Projects", GL_CODE},
    {"Windows", L"C:\\Windows", GL_WINDOWS},
};

static void name_utf8(char *text, size_t capacity, const WCHAR *wide)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, (int)capacity, NULL, NULL))
        snprintf(text, capacity, "?");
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

static int visible_rows(GdiRect c)
{
    int visible = (c.h - TB_H - HDR_H - STATUS_H) / ROW_H;
    return visible > 0 ? visible : 1;
}

static void scroll_to(HWND w, int row)
{
    int last = (int)directory.count - visible_rows(client(w));
    first = row < 0 || last < 0 ? 0 : row > last ? last : row;
    InvalidateRect(w, NULL, FALSE);
}

static void prepare_view(HWND w, GdiRect c)
{
    memset(&view, 0, sizeof(view));
    view.flags = directory.path[0] ? 0 : NOVA_WM_EXPLORER_THIS_PC;
    if (GetActiveWindow() == w) view.flags |= NOVA_WM_EXPLORER_ACTIVE;
    if (history_count) view.flags |= NOVA_WM_EXPLORER_BACK;
    if (selection >= 0 && directory.path[0]) view.flags |= NOVA_WM_EXPLORER_COPY;
    if (directory.path[0] && IsClipboardFormatAvailable(CF_HDROP)) view.flags |= NOVA_WM_EXPLORER_PASTE;

    strcpy(view.crumbs[view.crumb_count++], "This PC");
    if (directory.path[0])
        name_utf8(view.crumbs[view.crumb_count++], sizeof(view.crumbs[0]), directory.path);

    for (unsigned i = 0; i < sizeof(places)/sizeof(*places); ++i) {
        NovaWmExplorerPlace *place = &view.places[view.place_count++];
        strcpy(place->label, places[i].name);
        place->glyph = places[i].glyph;
        place->current = CompareStringOrdinal(directory.path, -1, places[i].path, -1, TRUE) == CSTR_EQUAL;
    }

    int preview_width = ExplorerPreviewWidth(c, aurora);
    int rows = visible_rows(c), width = c.w - SIDE_W - preview_width;
    bool vertical = directory.count > (SIZE_T)rows;
    view.list_width = width - (vertical ? UI_SB_W : 0);
    view.list_height = c.h - TB_H - HDR_H - STATUS_H;
    view.column_width = view.list_width > LIST_MIN_W ? view.list_width : LIST_MIN_W;
    view.selected_row = selection >= first ? selection - first : -1;
    if (vertical) {
        view.bars[NOVA_WM_EXPLORER_VERTICAL] = (NovaWmScrollPaint){
            .x = c.w - preview_width - UI_SB_W, .y = TB_H + HDR_H, .width = UI_SB_W, .height = view.list_height,
            .max = (int)directory.count, .page = rows, .pos = first,
        };
    }
    for (SIZE_T i = first; i < directory.count && i - first <= (SIZE_T)rows &&
         view.row_count < NOVA_WM_EXPLORER_MAX_ROWS; ++i) {
        const ExplorerEntry *entry = &directory.entries[i];
        NovaWmExplorerRow *row = &view.rows[view.row_count++];
        bool folder = (entry->attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        name_utf8(row->name, sizeof(row->name), entry->name);
        row->icon.kind = folder ? NOVA_WM_ICON_FOLDER : NOVA_WM_ICON_FILE;
        if (!directory.path[0]) {
            if (!entry->capacity_known) continue;
            file_size(row->size, sizeof(row->size), entry->free_bytes);
            file_size(row->type, sizeof(row->type), entry->bytes);
        } else {
            if (!folder) file_size(row->size, sizeof(row->size), entry->bytes);
            strcpy(row->type, folder ? "Folder" : "File");
        }
    }
    snprintf(view.item_count, sizeof(view.item_count), "%llu items", (ULONGLONG)directory.count);
}

static void preview_text(GdiRect rect, LPCWSTR label, bool heading)
{
    HGDIOBJ old = heading && bold ? SelectObject(dc, bold) : NULL;
    RECT text = bounds(rect);
    SetTextColor(dc, heading ? UI_TEXT : UI_TEXT2);
    DrawTextW(dc, label, -1, &text, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    if (old) SelectObject(dc, old);
}

static void preview_button(GdiRect r, const char *label, bool primary)
{
    GdiRoundRect(r, 6, primary ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
    if (!primary) GdiRoundBorderAlpha(r, 6, GDI_WHITE, 18);
    GdiTextCenter(r.x, r.y + (r.h - GDI_FONT_H) / 2, r.w, label,
                  primary ? GetSysColor(COLOR_HIGHLIGHTTEXT) : UI_TEXT);
}

static void paint_preview(GdiRect c)
{
    GdiRect pane = ExplorerPreviewRect(c);
    GdiSetClip(pane);
    GdiFillRect(pane, UI_PANEL);
    GdiFillRect(EXPLORER_RECT(pane.x, pane.y, 1, pane.h), UI_LINE);

    int x = pane.x + 16, y = pane.y + 18, width = pane.w - 32;
    preview_text(EXPLORER_RECT(x, y, width, 20), L"Preview", true);
    if (selection < 0 || (SIZE_T)selection >= directory.count) {
        AppDrawGlyph(GL_FILE, x + (width - 48) / 2, y + 56, 48, UI_TEXT3);
        GdiTextCenter(x, y + 134, width, "Select an item", UI_TEXT2);
        GdiTextCenter(x, y + 154, width, "to see its details.", UI_TEXT3);
    } else {
        const ExplorerEntry *entry = &directory.entries[selection];
        bool folder = (entry->attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (preview_selection != selection) {
            WCHAR path[MAX_PATH];
            if (selected_path(path)) ExplorerPreviewLoad(&preview, entry, path, file_icon_pack);
            else ExplorerPreviewClear(&preview);
            preview_selection = selection;
        }
        GdiRect card = EXPLORER_RECT(x, pane.y + 52, NOVA_WM_EXPLORER_ITEM_IMAGE_WIDTH,
                                    NOVA_WM_EXPLORER_ITEM_IMAGE_HEIGHT);
        GdiRoundRect(card, 10, UI_CARD, GDI_TRANSPARENT);
        GdiRect mark = ExplorerPreviewIconRect(card, folder);
        if (!ExplorerPreviewDraw(&preview, dc, bounds(card), bounds(mark)))
            AppDrawGlyph(folder ? GL_FOLDER : GL_FILE, mark.x, mark.y, mark.w, UI_TEXT2);
        preview_text(EXPLORER_RECT(x, y + 174, width, 22), entry->name, true);
        GdiTextT(x, y + 198, preview.type ? preview.type : folder ? "Folder" : "File", UI_TEXT2);
        GdiTextT(x, y + 220, preview.size, UI_TEXT2);
        if (preview.width && preview.height) {
            char dimensions[40];
            snprintf(dimensions, sizeof(dimensions), "%u x %u pixels", preview.width, preview.height);
            GdiTextT(x, y + 242, dimensions, UI_TEXT2);
        }
        preview_button(r_preview_open(c), "Open", true);
        preview_button(r_preview_copy(c), "Copy path", false);
    }
    GdiSetClip(c);
}

static void paint(HWND w)
{
    PAINTSTRUCT ps;
    dc = BeginPaint(w, &ps);
    update = ps.rcPaint;
    GdiRect c = client(w);
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ old = SelectObject(dc, font);
    GdiFillRect(c, UI_BG);
    if (ExplorerDirectoryDimensionsFit(c)) {
        prepare_view(w, c);
        const UINT32 *icons[NOVA_WM_EXPLORER_MAX_ROWS] = {0};
        paint_toolbar(&view, c, c);
        paint_sidebar(&view, c, c);
        paint_rows(&view, c, c, icons);
        if (ExplorerPreviewWidth(c, aurora)) paint_preview(c);
        int y = c.h - STATUS_H;
        GdiFillRect(EXPLORER_RECT(SIDE_W, y, c.w - SIDE_W, STATUS_H), UI_PANEL);
        GdiFillRect(EXPLORER_RECT(SIDE_W, y, c.w - SIDE_W, 1), UI_LINE);
        GdiTextT(SIDE_W + 12, y + 5, view.item_count, UI_TEXT2);
        GdiTextT(SIDE_W + 110, y + 5, status, UI_TEXT3);
    }
    SelectObject(dc, old);
    EndPaint(w, &ps);
}

static bool navigate(HWND w, const WCHAR *path, bool remember)
{
    WCHAR previous[MAX_PATH];
    wcscpy(previous, directory.path);
    if (!ExplorerReadDirectory(&directory, path)) {
        strcpy(status, "Could not open the folder");
        InvalidateRect(w, NULL, FALSE);
        return false;
    }
    if (remember && wcscmp(previous, directory.path)) {
        if (history_count == sizeof(history)/sizeof(*history)) {
            memmove(history, history + 1, sizeof(history) - sizeof(*history));
            --history_count;
        }
        wcscpy(history[history_count++], previous);
        forward_history_count = 0;
    }
    if (directory.path[0] && wcscmp(previous, directory.path))
        SHAddToRecentDocs(SHARD_PATHW, directory.path);
    first = 0;
    selection = directory.count ? 0 : -1;
    clear_row_icons();
    preview_selection = -1;
    ExplorerPreviewClear(&preview);
    status[0] = 0;
    InvalidateRect(w, NULL, FALSE);
    return true;
}

static void back(HWND w)
{
    if (!history_count) return;
    WCHAR current[MAX_PATH];
    wcscpy(current, directory.path);
    if (navigate(w, history[history_count - 1], false)) {
        --history_count;
        if (forward_history_count == ARRAYSIZE(forward_history)) {
            memmove(forward_history, forward_history + 1,
                    sizeof(forward_history) - sizeof(*forward_history));
            --forward_history_count;
        }
        wcscpy(forward_history[forward_history_count++], current);
    }
}

static void forward(HWND w)
{
    if (!forward_history_count) return;
    WCHAR current[MAX_PATH];
    wcscpy(current, directory.path);
    if (navigate(w, forward_history[forward_history_count - 1], false)) {
        --forward_history_count;
        if (history_count == ARRAYSIZE(history)) {
            memmove(history, history + 1, sizeof(history) - sizeof(*history));
            --history_count;
        }
        wcscpy(history[history_count++], current);
    }
}

static void up(HWND w)
{
    WCHAR parent[MAX_PATH];
    wcscpy(parent, directory.path);
    ExplorerParentPath(parent);
    navigate(w, parent, true);
}

static bool selected_path(WCHAR path[MAX_PATH])
{
    return selection >= 0 && (SIZE_T)selection < directory.count &&
           ExplorerJoinPath(path, directory.path, directory.entries[selection].name);
}

static void open_item(HWND w)
{
    WCHAR path[MAX_PATH];
    if (!selected_path(path)) return;
    if (directory.entries[selection].attributes & FILE_ATTRIBUTE_DIRECTORY) {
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
    strcpy(status, "Could not open the file");
    InvalidateRect(w, NULL, FALSE);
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
                    scroll_to(w, selection);
                    break;
                }
            }
            return;
        }
        DWORD error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) break;
    }
    strcpy(status, "Could not create the item");
    InvalidateRect(w, NULL, FALSE);
}

static void copy_item(HWND w)
{
    WCHAR path[MAX_PATH];
    if (!directory.path[0] || !selected_path(path) || !OpenClipboard(w)) return;
    SIZE_T bytes = (wcslen(path) + 2) * sizeof(WCHAR);
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + bytes);
    DROPFILES *drop = data ? GlobalLock(data) : NULL;
    if (drop) {
        *drop = (DROPFILES){ .pFiles = sizeof(*drop), .fWide = TRUE };
        wcscpy((WCHAR *)(drop + 1), path);
        GlobalUnlock(data);
        if (EmptyClipboard() && SetClipboardData(CF_HDROP, data)) {
            data = NULL;
            strcpy(status, "Copied");
        }
    }
    if (data) GlobalFree(data);
    CloseClipboard();
    InvalidateRect(w, NULL, FALSE);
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
            strcpy(status, "Path copied");
        }
    }
    if (data) GlobalFree(data);
    CloseClipboard();
    InvalidateRect(w, NULL, FALSE);
}

static void paste_files(HWND w)
{
    if (!directory.path[0] || !OpenClipboard(w)) return;
    HDROP files = (HDROP)GetClipboardData(CF_HDROP);
    unsigned count = files ? DragQueryFileW(files, (UINT)-1, NULL, 0) : 0;
    unsigned pasted = 0;
    for (unsigned i = 0; i < count; ++i) {
        WCHAR source[MAX_PATH], target[MAX_PATH];
        UINT needed = DragQueryFileW(files, i, NULL, 0);
        if (!needed || needed >= MAX_PATH || DragQueryFileW(files, i, source, MAX_PATH) != needed) continue;
        const WCHAR *name = wcsrchr(source, L'\\');
        if (name && ExplorerJoinPath(target, directory.path, name + 1) && CopyFileW(source, target, TRUE))
            ++pasted;
    }
    CloseClipboard();
    if (pasted) navigate(w, directory.path, false);
    snprintf(status, sizeof(status), "Pasted %u of %u files", pasted, count);
    InvalidateRect(w, NULL, FALSE);
}

static bool hit(GdiRect r, int x, int y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static void mouse(HWND w, bool open, LPARAM point)
{
    int x = logical((short)LOWORD(point)), y = logical((short)HIWORD(point));
    GdiRect c = client(w);
    if (y < TB_H) {
        if (hit(r_back(), x, y)) back(w);
        else if (directory.path[0] && hit(r_up(), x, y)) up(w);
        else if (hit(r_copy(client(w)), x, y)) copy_item(w);
        else if (hit(r_paste(client(w)), x, y)) paste_files(w);
        else if (hit(r_newdir(client(w)), x, y)) create_item(w, true);
        else if (hit(r_newfile(client(w)), x, y)) create_item(w, false);
        return;
    }
    if (x < SIDE_W && y >= TB_H + 8) {
        unsigned index = (unsigned)(y - TB_H - 8) / SIDE_ROW;
        if (index < sizeof(places)/sizeof(*places)) navigate(w, places[index].path, true);
        return;
    }
    int list_right = c.w - ExplorerPreviewWidth(c, aurora);
    if (directory.count > (SIZE_T)visible_rows(c)) list_right -= UI_SB_W;
    if (x >= SIDE_W && x < list_right && y >= TB_H + HDR_H && y < c.h - STATUS_H) {
        int row = first + (y - TB_H - HDR_H) / ROW_H;
        selection = (SIZE_T)row < directory.count ? row : -1;
        if (selection < 0) {
            ExplorerPreviewClear(&preview);
            preview_selection = -1;
        }
        if (open) open_item(w);
        InvalidateRect(w, NULL, FALSE);
    }
}

static void fonts(HWND w)
{
    UINT current = GetDpiForWindow(w);
    dpi = current ? current : 96;
    if (font) DeleteObject(font);
    if (bold) DeleteObject(bold);
    font = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                       ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Inter");
    bold = CreateFontW(-px(13), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                       ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Inter");
}

static LRESULT CALLBACK window_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT:
        paint(w);
        return 0;
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
        InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        mouse(w, msg == WM_LBUTTONDBLCLK, lp);
        return 0;
    case WM_LBUTTONUP: {
        GdiRect c = client(w);
        if (!ExplorerPreviewWidth(c, aurora) || selection < 0) break;
        int x = logical((short)LOWORD(lp)), y = logical((short)HIWORD(lp));
        if (hit(r_preview_open(c), x, y)) open_item(w);
        else if (hit(r_preview_copy(c), x, y)) copy_path(w);
        return 0;
    }
    case WM_MOUSEWHEEL:
        scroll_to(w, first - 3 * (short)HIWORD(wp) / WHEEL_DELTA);
        return 0;
    case WM_KEYDOWN:
        if (GetKeyState(VK_MENU) < 0 && wp == VK_LEFT) { back(w); return 0; }
        if (GetKeyState(VK_MENU) < 0 && wp == VK_RIGHT) { forward(w); return 0; }
        if (GetKeyState(VK_CONTROL) < 0 && wp == 'C') { copy_item(w); return 0; }
        if (GetKeyState(VK_CONTROL) < 0 && wp == 'V') { paste_files(w); return 0; }
        if (wp == VK_BACK) { up(w); return 0; }
        if (wp == VK_RETURN) { open_item(w); return 0; }
        if (wp == VK_F5) { navigate(w, directory.path, false); return 0; }
        if (wp == VK_UP || wp == VK_DOWN) {
            int next = selection + (wp == VK_UP ? -1 : 1);
            if (next >= 0 && (SIZE_T)next < directory.count) {
                selection = next;
                if (next < first) scroll_to(w, next);
                else if (next >= first + visible_rows(client(w))) scroll_to(w, next - visible_rows(client(w)) + 1);
                else InvalidateRect(w, NULL, FALSE);
            }
            return 0;
        }
        break;
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        clear_row_icons();
        fonts(w);
        SetWindowPos(w, NULL, r->left, r->top, r->right-r->left, r->bottom-r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE:
        scroll_to(w, first);
        break;
    case WM_SETTINGCHANGE:
    case WM_ACTIVATE:
        aurora = ExplorerPreviewIsAurora();
        refresh_file_icons();
        InvalidateRect(w, NULL, FALSE);
        break;
    case WM_TIMER:
        if (wp == 1 && refresh_file_icons()) InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_DESTROY:
        KillTimer(w, 1);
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
    if (argv) LocalFree(argv);
    if (!loaded) return 1;
    if (directory.path[0]) SHAddToRecentDocs(SHARD_PATHW, directory.path);
    selection = directory.count ? 0 : -1;
    aurora = ExplorerPreviewIsAurora();
    refresh_file_icons();

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW cls = {
        .style = CS_DBLCLKS, .lpfnWndProc = window_proc, .hInstance = instance,
        .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)), .lpszClassName = L"NovaFileExplorer",
    };
    if (!RegisterClassW(&cls)) return 1;
    UINT system_dpi = GetDpiForSystem();
    if (system_dpi) dpi = system_dpi;
    RECT frame = {0, 0, px(aurora ? 1080 : 820), px(aurora ? 560 : 500)};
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
    fonts(w);
    SetTimer(w, 1, 1000, NULL);
    ShowWindow(w, SW_SHOW);
    UpdateWindow(w);
    MSG msg;
    BOOL result;
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (font) DeleteObject(font);
    if (bold) DeleteObject(bold);
    clear_row_icons();
    ExplorerPreviewShutdown(&preview);
    ExplorerFreeDirectory(&directory);
    return result < 0;
}
