/* File Explorer is a Win32 application with a process-owned directory model. */
#include <windows.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <shellapi.h>

#include "fileexplorer/directory.h"
#include "../../include/nova_wm_explorer.h"

HINSTANCE WINAPI ShellExecuteW(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);
LPWSTR *WINAPI CommandLineToArgvW(LPCWSTR, int *);

typedef struct { int x, y, w, h; } GdiRect;
typedef COLORREF GdiColor;
#define EXPLORER_RECT(x,y,w,h) ((GdiRect){(x),(y),(w),(h)})
#define GDI_C RGB
#define GDI_FONT_H 16
#define GDI_WHITE RGB(255,255,255)
#define GDI_TRANSPARENT 0
#define UI_BG RGB(39,39,39)
#define UI_PANEL RGB(32,32,32)
#define UI_CARD RGB(47,47,47)
#define UI_HOVER RGB(58,58,58)
#define UI_SELECT RGB(61,74,87)
#define UI_LINE UI_HOVER
#define UI_TEXT GDI_WHITE
#define UI_TEXT2 RGB(197,197,197)
#define UI_TEXT3 RGB(138,138,138)
#define UI_ACCENT RGB(76,194,255)

#include "../../kernel/apps/explorer_layout.h"

static ExplorerDirectory directory;
static NovaWmExplorerPaint view;
static WCHAR history[32][MAX_PATH];
static unsigned history_count;
static int selection = -1, first;
static char status[80];
static UINT dpi = 96;
static HDC dc;
static HFONT font;
static RECT update;

static int px(int v) { return MulDiv(v, dpi, 96); }
static int logical(int v) { return MulDiv(v, 96, dpi); }

static RECT bounds(GdiRect r)
{
    return (RECT){px(r.x), px(r.y), px(r.x + r.w), px(r.y + r.h)};
}

static GdiRect client(HWND w)
{
    RECT r;
    GetClientRect(w, &r);
    return EXPLORER_RECT(0, 0, logical(r.right), logical(r.bottom));
}

static void GdiFillRect(GdiRect r, GdiColor color)
{
    if (r.w <= 0 || r.h <= 0) return;
    RECT rect = bounds(r);
    HBRUSH brush = CreateSolidBrush(color);
    if (!brush) return;
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

static void GdiSetClip(GdiRect r)
{
    RECT rect = bounds(r);
    SelectClipRgn(dc, NULL);
    IntersectClipRect(dc, update.left, update.top, update.right, update.bottom);
    IntersectClipRect(dc, rect.left, rect.top, rect.right, rect.bottom);
}

static void GdiAlphaFill(GdiRect r, GdiColor c, int opacity)
{
    int base = GetRValue(UI_BG) * (255 - opacity);
    GdiFillRect(r, RGB((GetRValue(c) * opacity + base) / 255,
                       (GetGValue(c) * opacity + base) / 255,
                       (GetBValue(c) * opacity + base) / 255));
}

static void GdiRoundRect(GdiRect r, int radius, GdiColor color, GdiColor outside)
{
    (void)outside;
    if (r.w <= 0 || r.h <= 0) return;
    RECT rect = bounds(r);
    HBRUSH brush = CreateSolidBrush(color);
    if (!brush) return;
    HGDIOBJ old_brush = SelectObject(dc, brush), old_pen = SelectObject(dc, GetStockObject(NULL_PEN));
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, px(radius * 2), px(radius * 2));
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);
    DeleteObject(brush);
}

static void GdiRoundBorderAlpha(GdiRect r, int radius, GdiColor color, int opacity)
{
    if (r.w <= 0 || r.h <= 0) return;
    RECT rect = bounds(r);
    int base = GetRValue(UI_CARD) * (255 - opacity);
    HPEN pen = CreatePen(PS_SOLID, 1, RGB((GetRValue(color) * opacity + base) / 255,
                                         (GetGValue(color) * opacity + base) / 255,
                                         (GetBValue(color) * opacity + base) / 255));
    if (!pen) return;
    HGDIOBJ old_pen = SelectObject(dc, pen), old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, px(radius * 2), px(radius * 2));
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(pen);
}

static int utf16(const char *s, WCHAR *text)
{
    int count = MultiByteToWideChar(CP_UTF8, 0, s, -1, text, MAX_PATH);
    return count ? count - 1 : 0;
}

static void GdiTextT(int x, int y, const char *s, GdiColor color)
{
    WCHAR text[MAX_PATH];
    int count = utf16(s, text);
    SetTextColor(dc, color);
    TextOutW(dc, px(x), px(y), text, count);
}

static int GdiTextW(const char *s)
{
    WCHAR text[MAX_PATH];
    SIZE size = {0, 0};
    int count = utf16(s, text);
    GetTextExtentPoint32W(dc, text, count, &size);
    return logical(size.cx);
}

static void GdiTextCenter(int x, int y, int width, const char *s, GdiColor color)
{
    GdiTextT(x + (width - GdiTextW(s)) / 2, y, s, color);
}

typedef struct { int x, y; } GdiPoint;

static void GdiLine(GdiPoint start, GdiPoint end, int width, GdiColor color)
{
    int thickness = MulDiv(width, dpi, 96 * 16);
    HPEN pen = CreatePen(PS_SOLID, thickness > 0 ? thickness : 1, color);
    if (!pen) return;
    HGDIOBJ old = SelectObject(dc, pen);
    POINT line[] = {
        {MulDiv(start.x, dpi, 96 * 16), MulDiv(start.y, dpi, 96 * 16)},
        {MulDiv(end.x, dpi, 96 * 16), MulDiv(end.y, dpi, 96 * 16)},
    };
    Polyline(dc, line, 2);
    SelectObject(dc, old);
    DeleteObject(pen);
}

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

static void AppPaintIcon(const NovaWmIconPaint *icon, const UINT32 *argb, int x, int y, int side)
{
    (void)argb;
    AppDrawGlyph(icon->kind == NOVA_WM_ICON_FOLDER ? GL_FOLDER : GL_FILE, x, y, side, UI_TEXT2);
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

#include "../../kernel/apps/explorer_chrome.inc"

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

    int rows = visible_rows(c), width = c.w - SIDE_W;
    bool vertical = directory.count > (SIZE_T)rows;
    view.list_width = width - (vertical ? UI_SB_W : 0);
    view.list_height = c.h - TB_H - HDR_H - STATUS_H;
    view.column_width = view.list_width > LIST_MIN_W ? view.list_width : LIST_MIN_W;
    view.selected_row = selection >= first ? selection - first : -1;
    if (vertical) {
        view.bars[NOVA_WM_EXPLORER_VERTICAL] = (NovaWmScrollPaint){
            .x = c.w - UI_SB_W, .y = TB_H + HDR_H, .width = UI_SB_W, .height = view.list_height,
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
    }
    first = 0;
    selection = -1;
    status[0] = 0;
    InvalidateRect(w, NULL, FALSE);
    return true;
}

static void back(HWND w)
{
    if (history_count && navigate(w, history[history_count - 1], false)) --history_count;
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
    if (directory.entries[selection].attributes & FILE_ATTRIBUTE_DIRECTORY) navigate(w, path, true);
    else if ((INT_PTR)ShellExecuteW(w, L"open", path, NULL, directory.path, SW_SHOWNORMAL) <= 32) {
        strcpy(status, "Could not open the file");
        InvalidateRect(w, NULL, FALSE);
    }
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
    if (x >= SIDE_W && y >= TB_H + HDR_H && y < client(w).h - STATUS_H) {
        int row = first + (y - TB_H - HDR_H) / ROW_H;
        if ((SIZE_T)row < directory.count) {
            selection = row;
            if (open) open_item(w);
            InvalidateRect(w, NULL, FALSE);
        }
    }
}

static void fonts(HWND w)
{
    UINT current = GetDpiForWindow(w);
    dpi = current ? current : 96;
    if (font) DeleteObject(font);
    font = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                       ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Inter");
}

static LRESULT CALLBACK window_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT:
        paint(w);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        mouse(w, msg == WM_LBUTTONDBLCLK, lp);
        return 0;
    case WM_MOUSEWHEEL:
        scroll_to(w, first - 3 * (short)HIWORD(wp) / WHEEL_DELTA);
        return 0;
    case WM_KEYDOWN:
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
        fonts(w);
        SetWindowPos(w, NULL, r->left, r->top, r->right-r->left, r->bottom-r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE:
        scroll_to(w, first);
        break;
    case WM_ACTIVATE:
        InvalidateRect(w, NULL, FALSE);
        break;
    case WM_DESTROY:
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

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW cls = {
        .style = CS_DBLCLKS, .lpfnWndProc = window_proc, .hInstance = instance,
        .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)), .lpszClassName = L"NovaFileExplorer",
    };
    if (!RegisterClassW(&cls)) return 1;
    UINT system_dpi = GetDpiForSystem();
    if (system_dpi) dpi = system_dpi;
    RECT frame = {0, 0, px(820), px(500)};
    AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    HWND w = CreateWindowExW(0, cls.lpszClassName, L"File Explorer", WS_OVERLAPPEDWINDOW,
                            CW_USEDEFAULT, CW_USEDEFAULT, frame.right-frame.left, frame.bottom-frame.top,
                            NULL, NULL, instance, NULL);
    if (!w) return 1;
    fonts(w);
    ShowWindow(w, SW_SHOW);
    UpdateWindow(w);
    MSG msg;
    BOOL result;
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (font) DeleteObject(font);
    ExplorerFreeDirectory(&directory);
    return result < 0;
}
