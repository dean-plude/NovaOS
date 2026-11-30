/* Desktop icons are painted into Explorer's desktop HWND after the wallpaper. */
#include "desktop_icons.h"
#include <shellapi.h>
#include <string.h>
#include "../../../include/nova_desktop_icon_layout.h"
#include "../../../include/nova_wm_workspace.h"

typedef struct GpGraphics GpGraphics;
typedef struct GpPath GpPath;
typedef struct GpBrush GpBrush;

#define GDIP __declspec(dllimport)
GDIP INT WINAPI GdipCreateFromHDC(HDC dc, GpGraphics **graphics);
GDIP INT WINAPI GdipDeleteGraphics(GpGraphics *graphics);
GDIP INT WINAPI GdipCreatePath(INT fill_mode, GpPath **path);
GDIP INT WINAPI GdipAddPathArcI(GpPath *path, INT x, INT y, INT w, INT h, float start, float sweep);
GDIP INT WINAPI GdipClosePathFigure(GpPath *path);
GDIP INT WINAPI GdipDeletePath(GpPath *path);
GDIP INT WINAPI GdipCreateSolidFill(DWORD color, GpBrush **brush);
GDIP INT WINAPI GdipFillPath(GpGraphics *graphics, GpBrush *brush, GpPath *path);
GDIP INT WINAPI GdipDeleteBrush(GpBrush *brush);

#define ICON_PATH L"C:\\Windows\\Web\\Icons\\Beam\\"
#define SYSTEM_PATH L"C:\\Windows\\System32\\"
static const WCHAR desktop_directory[] = L"C:\\Desktop\\";
static const WCHAR file_explorer[] = SYSTEM_PATH L"fileexplorer.exe";

typedef struct {
    LPCWSTR label, icon, target;
    BOOL program;
} StockIcon;

static const StockIcon stock[] = {
    {L"This PC", ICON_PATH L"this-pc.ico", L"C:\\", FALSE},
    {L"Documents", ICON_PATH L"folder-documents.ico", L"C:\\Documents", FALSE},
    {L"Downloads", ICON_PATH L"folder-downloads.ico", L"C:\\Downloads", FALSE},
    {L"Pictures", ICON_PATH L"folder-pictures.ico", L"C:\\Pictures", FALSE},
    {L"Projects", ICON_PATH L"folder-projects.ico", L"C:\\Projects", FALSE},
    {L"Firefox", ICON_PATH L"web.ico", L"C:\\Programs\\Mozilla Firefox\\core\\firefox.exe", TRUE},
};

enum { STOCK_ICONS = sizeof(stock) / sizeof(stock[0]), FILE_ICONS = NOVA_WM_WORKSPACE_MAX_FILES };
typedef struct {
    WCHAR name[MAX_PATH];
    DWORD attributes;
    FILETIME write_time;
} DesktopFile;

static DesktopFile files[FILE_ICONS];
static HICON file_icons[FILE_ICONS], stock_icons[STOCK_ICONS];
static unsigned file_count;
static BOOL running;
static int selected = -1;

static BOOL enabled(void)
{
    DWORD value, size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\NovaOS\\Personalization",
                        L"ExplorerDesktopIconsPreview", RRF_RT_REG_DWORD, NULL, &value, &size)
           == ERROR_SUCCESS && value == 1;
}

static BOOL ends_with(LPCWSTR value, LPCWSTR suffix)
{
    int length = lstrlenW(value), tail = lstrlenW(suffix);
    return length >= tail && !lstrcmpiW(value + length - tail, suffix);
}

static void drop_file_icons(void)
{
    for (unsigned i = 0; i < file_count; ++i) {
        if (file_icons[i]) DestroyIcon(file_icons[i]);
        file_icons[i] = NULL;
    }
}

static void file_path(WCHAR path[MAX_PATH], LPCWSTR name)
{
    lstrcpyW(path, desktop_directory);
    lstrcatW(path, name);
}

void ExplorerDesktopIconsTick(HWND desktop)
{
    if (!running) return;
    DesktopFile snapshot[FILE_ICONS] = {0};
    unsigned count = 0;
    WIN32_FIND_DATAW entry;
    HANDLE search = FindFirstFileW(L"C:\\Desktop\\*", &entry);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if (entry.cFileName[0] == L'.' || !lstrcmpiW(entry.cFileName, L"desktop.ini") ||
                lstrlenW(entry.cFileName) > MAX_PATH - (int)(sizeof(desktop_directory) / sizeof(WCHAR)))
                continue;
            lstrcpyW(snapshot[count].name, entry.cFileName);
            snapshot[count].attributes = entry.dwFileAttributes;
            snapshot[count++].write_time = entry.ftLastWriteTime;
        } while (count < FILE_ICONS && FindNextFileW(search, &entry));
        FindClose(search);
    }
    if (count == file_count && !memcmp(files, snapshot, count * sizeof(*files))) return;

    if (selected >= STOCK_ICONS) {
        int old = selected - STOCK_ICONS;
        selected = -1;
        for (unsigned i = 0; i < count; ++i)
            if (!lstrcmpW(files[old].name, snapshot[i].name)) { selected = STOCK_ICONS + (int)i; break; }
    }
    drop_file_icons();
    memcpy(files, snapshot, count * sizeof(*files));
    file_count = count;
    for (unsigned i = 0; i < count; ++i) {
        WCHAR path[MAX_PATH];
        file_path(path, files[i].name);
        SHFILEINFOW info;
        if (SHGetFileInfoW(path, 0, &info, sizeof(info), SHGFI_ICON)) file_icons[i] = info.hIcon;
    }
    InvalidateRect(desktop, NULL, FALSE);
}

void ExplorerDesktopIconsRefresh(HWND desktop)
{
    if (!IsWindowVisible(desktop) || !enabled()) {
        ExplorerDesktopIconsRelease(desktop);
        return;
    }
    if (!running) {
        for (unsigned i = 0; i < STOCK_ICONS; ++i)
            stock_icons[i] = LoadImageW(NULL, stock[i].icon, IMAGE_ICON, 48, 48, LR_LOADFROMFILE);
        running = TRUE;
        SetTimer(desktop, EXPLORER_DESKTOP_ICONS_TIMER, 500, NULL);
    }
    ExplorerDesktopIconsTick(desktop);
    InvalidateRect(desktop, NULL, FALSE);
}

void ExplorerDesktopIconsRelease(HWND desktop)
{
    if (!running) return;
    KillTimer(desktop, EXPLORER_DESKTOP_ICONS_TIMER);
    for (unsigned i = 0; i < STOCK_ICONS; ++i) {
        if (stock_icons[i]) DestroyIcon(stock_icons[i]);
        stock_icons[i] = NULL;
    }
    drop_file_icons();
    file_count = 0;
    selected = -1;
    running = FALSE;
}

static BOOL primary_rect(HWND desktop, RECT *r)
{
    MONITORINFO info = {.cbSize = sizeof(info)};
    HMONITOR primary = MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (!GetMonitorInfoW(primary, &info)) return FALSE;
    POINT left = {info.rcMonitor.left, info.rcMonitor.top};
    if (!ScreenToClient(desktop, &left)) return FALSE;
    *r = (RECT){left.x, left.y, left.x + info.rcMonitor.right - info.rcMonitor.left,
                left.y + info.rcMonitor.bottom - info.rcMonitor.top};
    return TRUE;
}

static BOOL compact_layout(const RECT *r)
{
    /* The wallpaper preview displays only Aurora; its larger layout keeps the
     * built-ins in workspace navigation and draws just the desktop files grid. */
    return r->right - r->left >= 900 && r->bottom - r->top >= 640;
}

static NovaDesktopIconCell cell_at(const RECT *r, unsigned index)
{
    NovaDesktopIconCell cell = NovaDesktopIconLayout(compact_layout(r), r->bottom - r->top,
                              STOCK_ICONS, index, index < STOCK_ICONS && stock[index].program);
    cell.x += r->left;
    cell.icon_x += r->left;
    cell.y += r->top;
    cell.icon_y += r->top;
    cell.label_y += r->top;
    return cell;
}

static void draw_selection(HDC dc, const RECT *r)
{
    enum { DIAMETER = 12 };
    GpGraphics *graphics = NULL;
    GpPath *path = NULL;
    GpBrush *brush = NULL;
    if (GdipCreateFromHDC(dc, &graphics) == 0 && GdipCreatePath(0, &path) == 0 &&
        GdipAddPathArcI(path, r->right - DIAMETER, r->top, DIAMETER, DIAMETER, 270, 90) == 0 &&
        GdipAddPathArcI(path, r->right - DIAMETER, r->bottom - DIAMETER, DIAMETER, DIAMETER, 0, 90) == 0 &&
        GdipAddPathArcI(path, r->left, r->bottom - DIAMETER, DIAMETER, DIAMETER, 90, 90) == 0 &&
        GdipAddPathArcI(path, r->left, r->top, DIAMETER, DIAMETER, 180, 90) == 0 &&
        GdipClosePathFigure(path) == 0 && GdipCreateSolidFill(0x26ffffff, &brush) == 0)
        GdipFillPath(graphics, brush, path);
    if (brush) GdipDeleteBrush(brush);
    if (path) GdipDeletePath(path);
    if (graphics) GdipDeleteGraphics(graphics);
}

void ExplorerDesktopIconsPaint(HWND desktop, HDC dc)
{
    RECT monitor;
    if (!running || !primary_rect(desktop, &monitor)) return;
    int old_mode = SetBkMode(dc, TRANSPARENT);
    COLORREF old_color = GetTextColor(dc);
    for (unsigned i = compact_layout(&monitor) ? STOCK_ICONS : 0; i < STOCK_ICONS + file_count; ++i) {
        NovaDesktopIconCell cell = cell_at(&monitor, i);
        RECT hit = {cell.x, cell.y, cell.x + NOVA_DESKTOP_ICON_CELL_WIDTH, cell.y + cell.height};
        if ((int)i == selected) draw_selection(dc, &hit);
        HICON icon = i < STOCK_ICONS ? stock_icons[i] : file_icons[i - STOCK_ICONS];
        if (icon)
            DrawIconEx(dc, cell.icon_x, cell.icon_y, icon, cell.icon_side, cell.icon_side, 0, NULL, DI_NORMAL);

        LPCWSTR label = i < STOCK_ICONS ? stock[i].label : files[i - STOCK_ICONS].name;
        int length = lstrlenW(label);
        if (ends_with(label, L".lnk")) length -= 4;
        UINT format = DT_SINGLELINE | DT_CENTER | DT_END_ELLIPSIS | DT_NOPREFIX;
        RECT text = {cell.x + 1, cell.label_y, cell.x + NOVA_DESKTOP_ICON_CELL_WIDTH - 1, hit.bottom};
        OffsetRect(&text, 1, 1);
        SetTextColor(dc, RGB(0, 0, 0));
        DrawTextW(dc, label, length, &text, format);
        OffsetRect(&text, -1, -1);
        SetTextColor(dc, RGB(255, 255, 255));
        DrawTextW(dc, label, length, &text, format);
    }
    SetTextColor(dc, old_color);
    SetBkMode(dc, old_mode);
}

static void start_program(LPCWSTR program, LPCWSTR target)
{
    WCHAR command[MAX_PATH * 3];
    LPWSTR args = NULL;
    if (target) {
        lstrcpyW(command, L"\"");
        lstrcatW(command, program);
        lstrcatW(command, L"\" \"");
        WCHAR *end = command + lstrlenW(command);
        for (const WCHAR *p = target; *p; ++p) {
            if (*p == L'\"') return;
            *end++ = *p;
        }
        /* A trailing backslash before the closing quote must be escaped. */
        for (const WCHAR *p = end; p > command && p[-1] == L'\\'; --p) *end++ = L'\\';
        *end++ = L'\"';
        *end = 0;
        args = command;
    }
    STARTUPINFOW startup = {.cb = sizeof(startup)};
    PROCESS_INFORMATION process;
    if (CreateProcessW(program, args, NULL, NULL, FALSE, 0, NULL, L"C:\\", &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
}

static void open_icon(unsigned index)
{
    if (index < STOCK_ICONS) {
        if (stock[index].program) start_program(stock[index].target, NULL);
        else start_program(file_explorer, stock[index].target);
        return;
    }

    const DesktopFile *file = &files[index - STOCK_ICONS];
    WCHAR path[MAX_PATH];
    file_path(path, file->name);
    DWORD attributes = GetFileAttributesW(path);
    if (attributes == INVALID_FILE_ATTRIBUTES) return;
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) start_program(file_explorer, path);
    else if (ends_with(path, L".exe")) start_program(path, NULL);
    else if (ends_with(path, L".png") || ends_with(path, L".ico") || ends_with(path, L".cur"))
        start_program(SYSTEM_PATH L"photos.exe", path);
    else if (!ends_with(path, L".lnk") && !ends_with(path, L".msi") && !ends_with(path, L".appx") &&
             !ends_with(path, L".msix"))
        start_program(SYSTEM_PATH L"notepad.exe", path);
}

BOOL ExplorerDesktopIconsClick(HWND desktop, UINT message, LPARAM position)
{
    if (!running) return FALSE;
    RECT monitor;
    if (!primary_rect(desktop, &monitor)) return FALSE;
    POINT point = {(short)LOWORD(position), (short)HIWORD(position)};
    int hit = -1;
    for (unsigned i = compact_layout(&monitor) ? STOCK_ICONS : 0; i < STOCK_ICONS + file_count; ++i) {
        NovaDesktopIconCell cell = cell_at(&monitor, i);
        RECT rect = {cell.x, cell.y, cell.x + NOVA_DESKTOP_ICON_CELL_WIDTH, cell.y + cell.height};
        if (PtInRect(&rect, point)) { hit = (int)i; break; }
    }
    if (selected != hit) {
        selected = hit;
        InvalidateRect(desktop, NULL, FALSE);
    }
    if (hit >= 0 && message == WM_LBUTTONDBLCLK) open_icon((unsigned)hit);
    return TRUE;
}
