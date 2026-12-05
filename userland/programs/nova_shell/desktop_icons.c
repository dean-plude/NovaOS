/* Nova desktop widgets and icons share the wallpaper's paint surface. */
#include "desktop_icons.h"
#include "../explorer/icon_set.h"
#include "preview.h"
#include "start.h"
#include "wallpaper.h"
#include <shellapi.h>
#include <string.h>
#include "../../../include/nova_desktop_icon_layout.h"
#include "../../../include/nova_desktop_workspace_layout.h"
#include "../../../include/nova_wallpaper_theme.h"
#include "glass_bitmap.h"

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
static const WCHAR firefox[] = L"C:\\Programs\\Mozilla Firefox\\core\\firefox.exe";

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
    {L"Firefox", ICON_PATH L"web.ico", firefox, TRUE},
};

enum { HOME_ROW, APPS_ROW, CREATE_ROW, EXPLORE_ROW, NOTES_ROW, CALENDAR_ROW,
       PHOTOS_ROW, TERMINAL_ROW, SETTINGS_ROW };
static const struct { LPCWSTR label, icon, program; } workspace_nav[] = {
    [HOME_ROW] = {L"Home", ICON_PATH L"folder.ico", file_explorer},
    [APPS_ROW] = {L"Apps", NULL, NULL},
    [CREATE_ROW] = {L"Create", NULL, SYSTEM_PATH L"notepad.exe"},
    [EXPLORE_ROW] = {L"Explore", ICON_PATH L"web.ico", firefox},
    [NOTES_ROW] = {L"Notes", ICON_PATH L"notepad.ico", SYSTEM_PATH L"notepad.exe"},
    [CALENDAR_ROW] = {L"Calendar", ICON_PATH L"calendar.ico", SYSTEM_PATH L"calendar.exe"},
    [PHOTOS_ROW] = {L"Photos", ICON_PATH L"photos.ico", SYSTEM_PATH L"photos.exe"},
    [TERMINAL_ROW] = {L"Terminal", ICON_PATH L"terminal.ico", SYSTEM_PATH L"terminal.exe"},
    [SETTINGS_ROW] = {L"Settings", ICON_PATH L"settings.ico", SYSTEM_PATH L"settings.exe"},
};
static const struct { LPCWSTR label; unsigned row; } workspace_shortcuts[] = {
    {L"Browse your files", HOME_ROW}, {L"Write a note", NOTES_ROW}, {L"Explore the web", EXPLORE_ROW},
};

enum { STOCK_ICONS = sizeof(stock) / sizeof(stock[0]), FILE_ICONS = NOVA_WM_WORKSPACE_MAX_FILES };
enum { WORKSPACE_ROWS = sizeof(workspace_nav) / sizeof(workspace_nav[0]) };
_Static_assert(sizeof(workspace_shortcuts) / sizeof(workspace_shortcuts[0]) == NOVA_WM_WORKSPACE_SHORTCUTS,
               "Workspace shortcut count");
typedef struct {
    WCHAR name[MAX_PATH];
    DWORD attributes;
    FILETIME write_time;
} DesktopFile;

static DesktopFile files[FILE_ICONS];
static HICON file_icons[FILE_ICONS], stock_icons[STOCK_ICONS];
static WCHAR desktop_icon_set[MAX_PATH];
static unsigned file_count;
static BOOL running;
static int selected = -1;
static HICON workspace_icons[WORKSPACE_ROWS], workspace_logo;
static HFONT workspace_clock_font, workspace_heading_font;
static unsigned workspace_selected;
static SYSTEMTIME workspace_time;
static WCHAR workspace_user[64], workspace_initials[3];
enum {
    WORKSPACE_SEARCH = 0x500, WORKSPACE_ACCOUNT, WORKSPACE_CALENDAR,
    WORKSPACE_NAV, WORKSPACE_SHORTCUT = WORKSPACE_NAV + WORKSPACE_ROWS,
    WORKSPACE_END = WORKSPACE_SHORTCUT + NOVA_WM_WORKSPACE_SHORTCUTS,
};
static HWND workspace_buttons[WORKSPACE_END - WORKSPACE_SEARCH];
static void refresh_workspace_buttons(HWND desktop);
static void release_workspace_buttons(void);

static void load_desktop_stock_icons(void)
{
    for (unsigned i = 0; i < STOCK_ICONS; ++i) {
        if (stock_icons[i]) DestroyIcon(stock_icons[i]);
        stock_icons[i] = ShellIconSetStock(desktop_icon_set, stock[i].icon, 48);
    }
    for (unsigned i = 0; i < WORKSPACE_ROWS; ++i) {
        if (workspace_icons[i]) DestroyIcon(workspace_icons[i]);
        workspace_icons[i] = workspace_nav[i].icon ?
            ShellIconSetStock(desktop_icon_set, workspace_nav[i].icon, 24) : NULL;
    }
}

static void load_workspace(void)
{
    workspace_logo = LoadImageW(NULL, L"C:\\Pictures\\Nova.ico", IMAGE_ICON, 24, 24, LR_LOADFROMFILE);
    workspace_clock_font = CreateFontW(-30, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                       DEFAULT_CHARSET, 0, 0, 0, 0, L"Segoe UI");
    workspace_heading_font = CreateFontW(-16, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                         DEFAULT_CHARSET, 0, 0, 0, 0, L"Segoe UI");
    DWORD length = sizeof(workspace_user) / sizeof(workspace_user[0]);
    if (!GetUserNameW(workspace_user, &length)) lstrcpyW(workspace_user, L"User");
    unsigned n = 0;
    for (const WCHAR *p = workspace_user; *p && n < 2; ++p)
        if (*p != L' ' && (p == workspace_user || p[-1] == L' ')) workspace_initials[n++] = *p;
    workspace_initials[n] = 0;
    CharUpperBuffW(workspace_initials, n);
}

static void free_workspace(void)
{
    for (unsigned i = 0; i < WORKSPACE_ROWS; ++i) {
        if (workspace_icons[i]) DestroyIcon(workspace_icons[i]);
        workspace_icons[i] = NULL;
    }
    if (workspace_logo) DestroyIcon(workspace_logo);
    if (workspace_clock_font) DeleteObject(workspace_clock_font);
    if (workspace_heading_font) DeleteObject(workspace_heading_font);
    workspace_logo = NULL;
    workspace_clock_font = workspace_heading_font = NULL;
    workspace_selected = HOME_ROW;
    memset(&workspace_time, 0, sizeof(workspace_time));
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

static void load_desktop_file_icons(void)
{
    BOOL themed = lstrcmpiW(desktop_icon_set, L"Beam") != 0;
    for (unsigned i = 0; i < file_count; ++i) {
        if (themed) {
            if (files[i].attributes & FILE_ATTRIBUTE_DIRECTORY)
                file_icons[i] = ShellIconSetStock(desktop_icon_set, ICON_PATH L"folder.ico", 48);
            else if (!ends_with(files[i].name, L".exe") && !ends_with(files[i].name, L".dll") &&
                     !ends_with(files[i].name, L".ico") && !ends_with(files[i].name, L".cur") &&
                     !ends_with(files[i].name, L".png") && !ends_with(files[i].name, L".lnk"))
                file_icons[i] = ShellIconSetStock(desktop_icon_set, ICON_PATH L"file.ico", 48);
        }
        if (!file_icons[i]) {
            WCHAR path[MAX_PATH];
            file_path(path, files[i].name);
            SHFILEINFOW info;
            if (SHGetFileInfoW(path, 0, &info, sizeof(info), SHGFI_ICON)) file_icons[i] = info.hIcon;
        }
    }
}

void ExplorerDesktopIconsTick(HWND desktop)
{
    if (!running) return;
    SYSTEMTIME now;
    GetLocalTime(&now);
    if (now.wMinute != workspace_time.wMinute || now.wHour != workspace_time.wHour ||
        now.wDay != workspace_time.wDay || now.wMonth != workspace_time.wMonth || now.wYear != workspace_time.wYear) {
        workspace_time = now;
        if (ExplorerWallpaperIsAurora()) InvalidateRect(desktop, NULL, FALSE);
    }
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
    load_desktop_file_icons();
    InvalidateRect(desktop, NULL, FALSE);
}

void ExplorerDesktopIconsRefresh(HWND desktop)
{
    if (!IsWindowVisible(desktop) || !ExplorerPreviewEnabled(L"ExplorerDesktopIconsPreview")) {
        ExplorerDesktopIconsRelease(desktop);
        return;
    }
    BOOL changed = ShellIconSetTrack(desktop_icon_set);
    if (!running || changed) load_desktop_stock_icons();
    if (!running) {
        load_workspace();
        running = TRUE;
        SetTimer(desktop, EXPLORER_DESKTOP_ICONS_TIMER, 500, NULL);
    } else if (changed) {
        drop_file_icons();
        load_desktop_file_icons();
    }
    ExplorerDesktopIconsTick(desktop);
    refresh_workspace_buttons(desktop);
    InvalidateRect(desktop, NULL, FALSE);
}

void ExplorerDesktopIconsRelease(HWND desktop)
{
    if (!running) return;
    KillTimer(desktop, EXPLORER_DESKTOP_ICONS_TIMER);
    release_workspace_buttons();
    for (unsigned i = 0; i < STOCK_ICONS; ++i) {
        if (stock_icons[i]) DestroyIcon(stock_icons[i]);
        stock_icons[i] = NULL;
    }
    drop_file_icons();
    free_workspace();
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
    return ExplorerWallpaperIsAurora() && r->right - r->left >= 900 && r->bottom - r->top >= 640;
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

static void fill_rounded(GpGraphics *graphics, RECT r, int diameter, DWORD argb)
{
    GpPath *path = NULL;
    GpBrush *brush = NULL;
    if (graphics && GdipCreatePath(0, &path) == 0 &&
        GdipAddPathArcI(path, r.right - diameter, r.top, diameter, diameter, 270, 90) == 0 &&
        GdipAddPathArcI(path, r.right - diameter, r.bottom - diameter, diameter, diameter, 0, 90) == 0 &&
        GdipAddPathArcI(path, r.left, r.bottom - diameter, diameter, diameter, 90, 90) == 0 &&
        GdipAddPathArcI(path, r.left, r.top, diameter, diameter, 180, 90) == 0 &&
        GdipClosePathFigure(path) == 0 && GdipCreateSolidFill(argb, &brush) == 0)
        GdipFillPath(graphics, brush, path);
    if (brush) GdipDeleteBrush(brush);
    if (path) GdipDeletePath(path);
}

static RECT workspace_rect(const RECT *monitor, NovaDesktopWorkspaceRect rect)
{
    int x = monitor->left + rect.x, y = monitor->top + rect.y;
    return (RECT){x, y, x + rect.w, y + rect.h};
}

static RECT box(int x, int y, int w, int h)
{
    return (RECT){x, y, x + w, y + h};
}

static void glass(HDC dc, RECT r, int radius)
{
    NOVA_DC *surface = (NOVA_DC *)dc;
    NovaShellGlassOnBitmap(surface->bits, surface->stride, surface->w, surface->h,
                         r.left + surface->org_x, r.top + surface->org_y,
                         r.right - r.left, r.bottom - r.top, radius);
}

static void workspace_label(HDC dc, RECT r, LPCWSTR text, BOOL muted, BOOL centered, HFONT font)
{
    HGDIOBJ old_font = font ? SelectObject(dc, font) : NULL;
    SetTextColor(dc, muted ? RGB(176, 176, 184) : RGB(243, 243, 245));
    DrawTextW(dc, text, -1, &r, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX |
              (centered ? DT_CENTER : DT_LEFT));
    if (old_font) SelectObject(dc, old_font);
}

static void workspace_icon(HDC dc, HICON icon, int x, int y, int side)
{
    if (icon) DrawIconEx(dc, x, y, icon, side, side, 0, NULL, DI_NORMAL);
}

static void paint_calendar(HDC dc, GpGraphics *graphics, RECT r)
{
    WCHAR month[48] = {0};
    GetDateFormatW(0x0409, 0, &workspace_time, L"MMMM yyyy", month, 48);
    workspace_label(dc, box(r.left + 16, r.top + 18, 200, 24), month, FALSE, FALSE, workspace_heading_font);
    static const WCHAR weekdays[] = L"SMTWTFS";
    for (int col = 0; col < 7; ++col) {
        WCHAR weekday[] = {weekdays[col], 0};
        workspace_label(dc, box(r.left + 12 + col * 30, r.top + 50, 30, 20), weekday, TRUE, TRUE, NULL);
    }
    static const unsigned month_days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    unsigned month_index = workspace_time.wMonth;
    if (!month_index || month_index > 12) return;
    unsigned days = month_days[month_index - 1], year = workspace_time.wYear;
    if (month_index == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)) ++days;
    unsigned first = (8 + workspace_time.wDayOfWeek - workspace_time.wDay % 7) % 7;
    for (unsigned day = 1; day <= days; ++day) {
        unsigned cell = first + day - 1;
        int x = r.left + 12 + (int)(cell % 7) * 30, y = r.top + 74 + (int)(cell / 7) * 23;
        if (day == workspace_time.wDay) fill_rounded(graphics, box(x + 3, y - 3, 24, 22), 22, 0xff4cc2ff);
        WCHAR date[] = {(WCHAR)(L'0' + day / 10), (WCHAR)(L'0' + day % 10), 0};
        workspace_label(dc, box(x, y, 30, 20), day >= 10 ? date : date + 1, FALSE, TRUE, NULL);
    }
}

static void paint_workspace(HDC dc, GpGraphics *graphics, const RECT *monitor)
{
    int x = monitor->left, y = monitor->top;
    NovaDesktopWorkspaceHits layout = NovaDesktopWorkspaceLayout(monitor->right - x, WORKSPACE_ROWS);
    RECT search = workspace_rect(monitor, layout.search);
    RECT account = workspace_rect(monitor, layout.account);
    RECT calendar = workspace_rect(monitor, layout.calendar);
    glass(dc, search, 20);
    glass(dc, box(x + 16, y + 164, 160, WORKSPACE_ROWS * 32 + 60), 16);
    glass(dc, calendar, 16);
    glass(dc, box(calendar.left, y + 324, 232, 228), 16);
    WCHAR time[20] = {0}, date[48] = {0}, greeting[96];
    GetTimeFormatW(0x0409, 0, &workspace_time, L"h:mm tt", time, 20);
    GetDateFormatW(0x0409, 0, &workspace_time, L"ddd, MMM d, yyyy", date, 48);
    lstrcpyW(greeting, workspace_time.wHour < 12 ? L"Good morning, " :
                       workspace_time.wHour < 18 ? L"Good afternoon, " : L"Good evening, ");
    lstrcatW(greeting, workspace_user);

    workspace_icon(dc, workspace_logo, x + 26, y + 22, 24);
    workspace_label(dc, box(x + 62, y + 27, 130, 24), L"N O V A O S", FALSE, FALSE, workspace_heading_font);
    workspace_label(dc, box(x + 28, y + 60, 170, 38), time, FALSE, FALSE, workspace_clock_font);
    workspace_label(dc, box(x + 28, y + 97, 175, 24), date, FALSE, FALSE, NULL);
    workspace_label(dc, box(x + 28, y + 122, 185, 20), L"A brighter tomorrow lives", TRUE, FALSE, NULL);
    workspace_label(dc, box(x + 28, y + 140, 185, 20), L"in your next idea.", TRUE, FALSE, NULL);

    HPEN pen = CreatePen(PS_SOLID, 1, RGB(243, 243, 245));
    if (pen) {
        HGDIOBJ old_pen = SelectObject(dc, pen), old_brush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
        Ellipse(dc, search.left + 15, search.top + 12, search.left + 26, search.top + 23);
        MoveToEx(dc, search.left + 24, search.top + 21, NULL);
        LineTo(dc, search.left + 30, search.top + 27);
        SelectObject(dc, old_brush);
        SelectObject(dc, old_pen);
        DeleteObject(pen);
    }
    workspace_label(dc, box(search.left + 40, search.top + 12, 235, 20),
                    L"Search apps, files and settings", FALSE, FALSE, NULL);
    fill_rounded(graphics, box(search.right - 74, search.top + 8, 62, 24), 12, 0x18ffffff);
    workspace_label(dc, box(search.right - 74, search.top + 12, 62, 20), L"Ctrl + K", TRUE, TRUE, NULL);

    for (unsigned i = 0; i < WORKSPACE_ROWS; ++i) {
        RECT row = workspace_rect(monitor, layout.nav[i]);
        if (i == NOTES_ROW || i == SETTINGS_ROW) {
            int offset = i == NOTES_ROW ? 24 : 10;
            RECT line = box(x + 28, row.top - offset, 136, 1);
            FillRect(dc, &line, GetStockObject(GRAY_BRUSH));
            if (i == NOTES_ROW)
                workspace_label(dc, box(x + 30, row.top - 19, 112, 20), L"Pinned", TRUE, FALSE, NULL);
        }
        if (i == workspace_selected) {
            fill_rounded(graphics, row, 16, 0x1effffff);
            fill_rounded(graphics, box(row.left, row.top + 7, 2, 16), 2, 0xff4cc2ff);
        }
        if (i == APPS_ROW || i == CREATE_ROW)
            workspace_label(dc, box(x + 32, row.top + 6, 20, 20), i == APPS_ROW ? L"\x229e" : L"+",
                            i != workspace_selected, TRUE, workspace_heading_font);
        else
            workspace_icon(dc, workspace_icons[i], x + 32, row.top + 5, 20);
        workspace_label(dc, box(x + 62, row.top + 7, 103, 22), workspace_nav[i].label, FALSE, FALSE, NULL);
    }

    workspace_label(dc, box(account.left + 10, account.top + 10, 126, 20), workspace_user, FALSE, FALSE, NULL);
    fill_rounded(graphics, box(account.right - 28, account.top + 4, 28, 28), 28, 0xff435288);
    workspace_label(dc, box(account.right - 28, account.top + 10, 28, 20), workspace_initials, FALSE, TRUE, NULL);
    paint_calendar(dc, graphics, calendar);

    x = calendar.left;
    workspace_icon(dc, workspace_logo, x + 16, y + 340, 20);
    workspace_label(dc, box(x + 46, y + 342, 170, 24), L"Your workspace", FALSE, FALSE, workspace_heading_font);
    workspace_label(dc, box(x + 16, y + 370, 200, 20), greeting, FALSE, FALSE, NULL);
    workspace_label(dc, box(x + 16, y + 388, 200, 20), L"What would you like to do?", TRUE, FALSE, NULL);
    for (unsigned i = 0; i < NOVA_WM_WORKSPACE_SHORTCUTS; ++i) {
        RECT button = workspace_rect(monitor, layout.shortcuts[i]);
        fill_rounded(graphics, button, 16, 0x22ffffff);
        workspace_icon(dc, workspace_icons[workspace_shortcuts[i].row], button.left + 8, button.top + 6, 24);
        workspace_label(dc, box(button.left + 42, button.top + 10, 160, 20),
                        workspace_shortcuts[i].label, FALSE, FALSE, NULL);
    }
}

BOOL NovaWorkspaceUsesGlass(HWND desktop)
{
    RECT monitor;
    return running && primary_rect(desktop, &monitor) && compact_layout(&monitor);
}

void ExplorerDesktopIconsPaint(HWND desktop, HDC dc)
{
    RECT monitor;
    if (!running || !primary_rect(desktop, &monitor)) return;
    int old_mode = SetBkMode(dc, TRANSPARENT);
    COLORREF old_color = GetTextColor(dc);
    GpGraphics *graphics = NULL;
    GdipCreateFromHDC(dc, &graphics);
    BOOL compact = compact_layout(&monitor);
    if (compact) paint_workspace(dc, graphics, &monitor);
    for (unsigned i = compact ? STOCK_ICONS : 0; i < STOCK_ICONS + file_count; ++i) {
        NovaDesktopIconCell cell = cell_at(&monitor, i);
        RECT hit = {cell.x, cell.y, cell.x + NOVA_DESKTOP_ICON_CELL_WIDTH, cell.y + cell.height};
        if ((int)i == selected) fill_rounded(graphics, hit, 12, 0x26ffffff);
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
    if (graphics) GdipDeleteGraphics(graphics);
    SetTextColor(dc, old_color);
    SetBkMode(dc, old_mode);
}

static void start_program_at(LPCWSTR program, LPCWSTR target, LPCWSTR directory)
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
    if (CreateProcessW(program, args, NULL, NULL, FALSE, 0, NULL, directory, &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
}

static void start_program(LPCWSTR program, LPCWSTR target)
{
    start_program_at(program, target, L"C:\\");
}

void ExplorerDesktopOpenFiles(void)
{
    start_program(file_explorer, L"C:\\");
}

static void icon_path(unsigned index, WCHAR path[MAX_PATH])
{
    if (index < STOCK_ICONS) lstrcpyW(path, stock[index].target);
    else file_path(path, files[index - STOCK_ICONS].name);
}

static void open_path(HWND desktop, LPCWSTR path)
{
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return;
    SHELLEXECUTEINFOW request = {.cbSize = sizeof(request), .hwnd = desktop, .lpVerb = L"open",
                                 .lpFile = path, .lpDirectory = L"C:\\", .nShow = SW_SHOWNORMAL};
    if (!ShellExecuteExW(&request) && GetLastError() == ERROR_NO_ASSOCIATION) {
        request.lpVerb = L"edit";
        ShellExecuteExW(&request);
    }
}

static void open_workspace_row(HWND desktop, unsigned row)
{
    if (row == APPS_ROW) {
        ExplorerStartOpen(desktop);
        return;
    }
    LPCWSTR program = workspace_nav[row].program;
    if (row == EXPLORE_ROW && GetFileAttributesW(program) == INVALID_FILE_ATTRIBUTES)
        program = L"C:\\Programs\\NetSurf\\netsurf.exe";
    start_program(program, NULL);
}

static void release_workspace_buttons(void)
{
    for (unsigned i = 0; i < ARRAYSIZE(workspace_buttons); ++i) {
        if (workspace_buttons[i]) DestroyWindow(workspace_buttons[i]);
        workspace_buttons[i] = NULL;
    }
}

static void place_workspace_button(HWND desktop, unsigned id, RECT r, LPCWSTR label)
{
    HWND *button = &workspace_buttons[id - WORKSPACE_SEARCH];
    if (!*button) {
        *button = CreateWindowExW(0, L"BUTTON", label, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                  r.left, r.top, r.right - r.left, r.bottom - r.top,
                                  desktop, (HMENU)(UINT_PTR)id, GetModuleHandleW(NULL), NULL);
    } else {
        SetWindowPos(*button, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

static void refresh_workspace_buttons(HWND desktop)
{
    RECT monitor;
    if (!primary_rect(desktop, &monitor) || !compact_layout(&monitor)) {
        release_workspace_buttons();
        return;
    }
    NovaDesktopWorkspaceHits layout = NovaDesktopWorkspaceLayout(monitor.right - monitor.left,
                                                                 WORKSPACE_ROWS);
    place_workspace_button(desktop, WORKSPACE_SEARCH, workspace_rect(&monitor, layout.search),
                           L"Search apps, files and settings");
    place_workspace_button(desktop, WORKSPACE_ACCOUNT, workspace_rect(&monitor, layout.account),
                           workspace_user);
    place_workspace_button(desktop, WORKSPACE_CALENDAR, workspace_rect(&monitor, layout.calendar),
                           L"Calendar");
    for (unsigned i = 0; i < WORKSPACE_ROWS; ++i)
        place_workspace_button(desktop, WORKSPACE_NAV + i, workspace_rect(&monitor, layout.nav[i]),
                               workspace_nav[i].label);
    for (unsigned i = 0; i < NOVA_WM_WORKSPACE_SHORTCUTS; ++i)
        place_workspace_button(desktop, WORKSPACE_SHORTCUT + i,
                               workspace_rect(&monitor, layout.shortcuts[i]), workspace_shortcuts[i].label);
}

BOOL NovaWorkspaceControlMessage(HWND desktop, UINT msg, WPARAM wp, LPARAM lp)
{
    unsigned id = LOWORD(wp);
    if (id < WORKSPACE_SEARCH || id >= WORKSPACE_END) return FALSE;
    HWND button = workspace_buttons[id - WORKSPACE_SEARCH];
    if (msg == WM_DRAWITEM) {
        /* The shared wallpaper pass draws the complete widget once so the
         * glass and the button art are never blended twice. */
        const DRAWITEMSTRUCT *item = (const DRAWITEMSTRUCT *)lp;
        return button && item && item->hwndItem == button && item->CtlType == ODT_BUTTON;
    }
    if (msg != WM_COMMAND || !button || (HWND)lp != button || HIWORD(wp) != BN_CLICKED)
        return FALSE;
    if (id == WORKSPACE_SEARCH) ExplorerStartOpen(desktop);
    else if (id == WORKSPACE_ACCOUNT) open_workspace_row(desktop, SETTINGS_ROW);
    else if (id == WORKSPACE_CALENDAR) open_workspace_row(desktop, CALENDAR_ROW);
    else if (id < WORKSPACE_SHORTCUT) {
        workspace_selected = id - WORKSPACE_NAV;
        InvalidateRect(desktop, NULL, FALSE);
        open_workspace_row(desktop, workspace_selected);
    } else open_workspace_row(desktop, workspace_shortcuts[id - WORKSPACE_SHORTCUT].row);
    return TRUE;
}

static BOOL workspace_click(HWND desktop, const RECT *monitor, POINT point, UINT message)
{
    NovaDesktopWorkspaceHits layout = NovaDesktopWorkspaceLayout(monitor->right - monitor->left, WORKSPACE_ROWS);
    RECT r = workspace_rect(monitor, layout.search);
    if (PtInRect(&r, point)) {
        if (message == WM_LBUTTONDOWN) ExplorerStartOpen(desktop);
        return TRUE;
    }
    for (unsigned i = 0; i < WORKSPACE_ROWS; ++i) {
        r = workspace_rect(monitor, layout.nav[i]);
        if (!PtInRect(&r, point)) continue;
        if (message == WM_LBUTTONDOWN) {
            workspace_selected = i;
            InvalidateRect(desktop, NULL, FALSE);
            open_workspace_row(desktop, i);
        }
        return TRUE;
    }
    r = workspace_rect(monitor, layout.account);
    if (PtInRect(&r, point)) {
        if (message == WM_LBUTTONDOWN) open_workspace_row(desktop, SETTINGS_ROW);
        return TRUE;
    }
    r = workspace_rect(monitor, layout.calendar);
    if (PtInRect(&r, point)) {
        if (message == WM_LBUTTONDOWN) open_workspace_row(desktop, CALENDAR_ROW);
        return TRUE;
    }
    for (unsigned i = 0; i < NOVA_WM_WORKSPACE_SHORTCUTS; ++i) {
        r = workspace_rect(monitor, layout.shortcuts[i]);
        if (PtInRect(&r, point)) {
            if (message == WM_LBUTTONDOWN) open_workspace_row(desktop, workspace_shortcuts[i].row);
            return TRUE;
        }
    }
    return FALSE;
}

static RECT icon_cell_rect(const RECT *monitor, unsigned index)
{
    NovaDesktopIconCell cell = cell_at(monitor, index);
    return (RECT){cell.x, cell.y, cell.x + NOVA_DESKTOP_ICON_CELL_WIDTH, cell.y + cell.height};
}

static int desktop_hit(const RECT *monitor, POINT point)
{
    for (unsigned i = compact_layout(monitor) ? STOCK_ICONS : 0; i < STOCK_ICONS + file_count; ++i) {
        RECT rect = icon_cell_rect(monitor, i);
        if (PtInRect(&rect, point)) return (int)i;
    }
    return -1;
}

static void select_icon(HWND desktop, int hit)
{
    if (selected == hit) return;
    selected = hit;
    InvalidateRect(desktop, NULL, FALSE);
}

BOOL ExplorerDesktopIconsClick(HWND desktop, UINT message, LPARAM position)
{
    if (!running) return FALSE;
    RECT monitor;
    if (!primary_rect(desktop, &monitor)) return FALSE;
    POINT point = {(short)LOWORD(position), (short)HIWORD(position)};
    int hit = desktop_hit(&monitor, point);
    if (hit < 0 && compact_layout(&monitor) && workspace_click(desktop, &monitor, point, message)) return TRUE;
    select_icon(desktop, hit);
    if (hit >= 0 && message == WM_LBUTTONDBLCLK) {
        WCHAR path[MAX_PATH];
        icon_path((unsigned)hit, path);
        open_path(desktop, path);
    }
    return TRUE;
}

typedef enum {
    DESKTOP_MENU_OPEN = 1, DESKTOP_MENU_ICON_TERMINAL, DESKTOP_MENU_COPY_PATH,
    DESKTOP_MENU_TERMINAL, DESKTOP_MENU_EXPLORER, DESKTOP_MENU_REFRESH,
    DESKTOP_MENU_NEXT_THEME, DESKTOP_MENU_PERSONALIZE, DESKTOP_MENU_DISPLAY,
} DesktopMenuCommand;

static const struct {
    const WCHAR *label;
    BOOL separator;
} context_items[] = {
    [DESKTOP_MENU_OPEN] = {L"Open", FALSE},
    [DESKTOP_MENU_ICON_TERMINAL] = {L"Open in Terminal", FALSE},
    [DESKTOP_MENU_COPY_PATH] = {L"Copy path", TRUE},
    [DESKTOP_MENU_TERMINAL] = {L"Open Terminal", FALSE},
    [DESKTOP_MENU_EXPLORER] = {L"Open File Explorer", FALSE},
    [DESKTOP_MENU_REFRESH] = {L"Refresh", TRUE},
    [DESKTOP_MENU_NEXT_THEME] = {L"Next wallpaper", TRUE},
    [DESKTOP_MENU_PERSONALIZE] = {L"Personalize", FALSE},
    [DESKTOP_MENU_DISPLAY] = {L"Display settings", FALSE},
};

enum { CONTEXT_ROW_H = 32, CONTEXT_SEPARATOR_H = 9, CONTEXT_CONTENT_W = 178 };
static HWND context_owner;

static BOOL context_item(UINT id, ULONG_PTR data)
{
    return id > 0 && id < sizeof(context_items) / sizeof(context_items[0]) &&
           data == (ULONG_PTR)&context_items[id];
}

static void context_fill(HDC dc, const RECT *rect, COLORREF color, BOOL rounded)
{
    HBRUSH brush = CreateSolidBrush(color);
    if (!brush) return;
    if (rounded) {
        HGDIOBJ old_brush = SelectObject(dc, brush);
        HGDIOBJ old_pen = SelectObject(dc, GetStockObject(NULL_PEN));
        RoundRect(dc, rect->left, rect->top, rect->right, rect->bottom, 10, 10);
        SelectObject(dc, old_pen);
        SelectObject(dc, old_brush);
    } else {
        FillRect(dc, rect, brush);
    }
    DeleteObject(brush);
}

BOOL ExplorerDesktopMenuMessage(HWND desktop, UINT message, LPARAM argument)
{
    if (context_owner != desktop || !argument) return FALSE;
    if (message == WM_MEASUREITEM) {
        MEASUREITEMSTRUCT *item = (MEASUREITEMSTRUCT *)argument;
        if (item->CtlType != ODT_MENU || !context_item(item->itemID, item->itemData)) return FALSE;
        item->itemWidth = CONTEXT_CONTENT_W;
        item->itemHeight = CONTEXT_ROW_H + (context_items[item->itemID].separator ? CONTEXT_SEPARATOR_H : 0);
        return TRUE;
    }
    if (message == WM_DRAWITEM) {
        const DRAWITEMSTRUCT *item = (const DRAWITEMSTRUCT *)argument;
        if (item->CtlType != ODT_MENU || !context_item(item->itemID, item->itemData)) return FALSE;
        RECT rect = item->rcItem;
        context_fill(item->hDC, &rect, RGB(43, 43, 43), FALSE);
        if (context_items[item->itemID].separator) {
            RECT line = {rect.left + 9, rect.top + 4, rect.right - 9, rect.top + 5};
            context_fill(item->hDC, &line, RGB(64, 64, 64), FALSE);
            rect.top += CONTEXT_SEPARATOR_H;
        }
        if (item->itemState & ODS_SELECTED) {
            RECT hover = {rect.left + 3, rect.top, rect.right - 3, rect.bottom};
            context_fill(item->hDC, &hover, RGB(61, 61, 61), TRUE);
        }
        rect.left += 15;
        rect.right -= 10;
        int mode = SetBkMode(item->hDC, TRANSPARENT);
        COLORREF color = SetTextColor(item->hDC, RGB(242, 242, 242));
        DrawTextW(item->hDC, context_items[item->itemID].label, -1, &rect,
                  DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        SetTextColor(item->hDC, color);
        SetBkMode(item->hDC, mode);
        return TRUE;
    }
    return FALSE;
}

static BOOL append_context_item(HMENU menu, DesktopMenuCommand command)
{
    MENUITEMINFOW item = {
        .cbSize = sizeof(item), .fMask = MIIM_FTYPE | MIIM_ID | MIIM_DATA | MIIM_STRING,
        .fType = MFT_OWNERDRAW, .wID = command, .dwItemData = (ULONG_PTR)&context_items[command],
        .dwTypeData = (LPWSTR)context_items[command].label,
    };
    return InsertMenuItemW(menu, (UINT)GetMenuItemCount(menu), TRUE, &item);
}

static void copy_path(HWND desktop, LPCWSTR path)
{
    SIZE_T size = (lstrlenW(path) + 1) * sizeof(WCHAR);
    HGLOBAL buffer = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!buffer) return;
    void *text = GlobalLock(buffer);
    if (text) {
        memcpy(text, path, size);
        GlobalUnlock(buffer);
        if (OpenClipboard(desktop)) {
            if (EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, buffer)) buffer = NULL;
            CloseClipboard();
        }
    }
    if (buffer) GlobalFree(buffer);
}

static void next_wallpaper(HWND desktop)
{
    static const WCHAR key[] = L"Software\\NovaOS\\Personalization";
    WCHAR name[32] = {0};
    DWORD bytes = sizeof(name);
    unsigned theme = NOVA_WM_WALLPAPER_AURORA;
    if (RegGetValueW(HKEY_CURRENT_USER, key, L"Theme", RRF_RT_REG_SZ, NULL, name, &bytes) == ERROR_SUCCESS) {
        name[31] = 0;
        for (unsigned i = 0; i < NOVA_WM_WALLPAPER_THEME_COUNT; ++i) {
            WCHAR candidate[32];
            if (MultiByteToWideChar(CP_UTF8, 0, nova_wallpaper_themes[i].name, -1, candidate, 32) &&
                !lstrcmpiW(candidate, name)) { theme = i; break; }
        }
    }
    const char *next = nova_wallpaper_themes[(theme + 1) % NOVA_WM_WALLPAPER_THEME_COUNT].name;
    int length = MultiByteToWideChar(CP_UTF8, 0, next, -1, name, 32);
    if (length && RegSetKeyValueW(HKEY_CURRENT_USER, key, L"Theme", REG_SZ,
                                   name, length * sizeof(WCHAR)) == ERROR_SUCCESS)
        SendMessageW(desktop, WM_SETTINGCHANGE, 0, (LPARAM)key);
}

static void context_action(HWND desktop, UINT command, LPCWSTR path)
{
    static const WCHAR terminal[] = SYSTEM_PATH L"terminal.exe";
    static const WCHAR settings[] = SYSTEM_PATH L"settings.exe";
    switch (command) {
    case DESKTOP_MENU_OPEN: open_path(desktop, path); break;
    case DESKTOP_MENU_ICON_TERMINAL: start_program_at(terminal, NULL, path); break;
    case DESKTOP_MENU_COPY_PATH: copy_path(desktop, path); break;
    case DESKTOP_MENU_TERMINAL: start_program_at(terminal, NULL, L"C:\\Documents"); break;
    case DESKTOP_MENU_EXPLORER: ExplorerDesktopOpenFiles(); break;
    case DESKTOP_MENU_REFRESH: SendMessageW(desktop, WM_SETTINGCHANGE, 0, 0); break;
    case DESKTOP_MENU_NEXT_THEME: next_wallpaper(desktop); break;
    case DESKTOP_MENU_PERSONALIZE: start_program(settings, L"ms-settings:personalization"); break;
    case DESKTOP_MENU_DISPLAY: start_program(settings, L"ms-settings:display"); break;
    }
}

BOOL ExplorerDesktopContextMenu(HWND desktop, HWND source, LPARAM position)
{
    if (!IsWindowVisible(desktop) || context_owner) return FALSE;
    if (!source) source = desktop;
    BOOL primary = source == desktop;
    RECT area;
    if (primary) {
        if (!primary_rect(desktop, &area)) return FALSE;
    } else {
        DWORD pid;
        if (!GetWindowThreadProcessId(source, &pid) || pid != GetCurrentProcessId() ||
            !IsWindowVisible(source) || !GetClientRect(source, &area) || IsRectEmpty(&area)) return FALSE;
    }

    int hit = -1;
    POINT point;
    if (position == (LPARAM)-1) {
        if (primary && running && selected >= (compact_layout(&area) ? STOCK_ICONS : 0) &&
            selected < STOCK_ICONS + (int)file_count) hit = selected;
        RECT anchor = hit < 0 ? area : icon_cell_rect(&area, (unsigned)hit);
        point = (POINT){anchor.left + 12, hit < 0 ? anchor.top + 12 : anchor.bottom};
        if (!ClientToScreen(source, &point)) return FALSE;
    } else {
        point = (POINT){(short)LOWORD(position), (short)HIWORD(position)};
        POINT client = point;
        if (!ScreenToClient(source, &client) || !PtInRect(&area, client)) return FALSE;
        if (primary && running) hit = desktop_hit(&area, client);
    }
    if (primary && running) select_icon(desktop, hit);

    /* The menu loop can pump icon refresh messages. Keep the path itself,
     * since the selected row can be removed or reordered while it is open. */
    WCHAR path[MAX_PATH] = {0};
    DesktopMenuCommand commands[6];
    UINT count = 0;
    if (hit >= 0) {
        icon_path((unsigned)hit, path);
        DWORD attributes = GetFileAttributesW(path);
        commands[count++] = DESKTOP_MENU_OPEN;
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY))
            commands[count++] = DESKTOP_MENU_ICON_TERMINAL;
        commands[count++] = DESKTOP_MENU_COPY_PATH;
    } else {
        commands[count++] = DESKTOP_MENU_TERMINAL;
        commands[count++] = DESKTOP_MENU_EXPLORER;
        commands[count++] = DESKTOP_MENU_REFRESH;
        commands[count++] = DESKTOP_MENU_NEXT_THEME;
        commands[count++] = DESKTOP_MENU_PERSONALIZE;
        commands[count++] = DESKTOP_MENU_DISPLAY;
    }

    HMENU menu = CreatePopupMenu();
    if (!menu) return FALSE;
    int height = 8;
    for (UINT i = 0; i < count; ++i) {
        if (!append_context_item(menu, commands[i])) { DestroyMenu(menu); return FALSE; }
        height += CONTEXT_ROW_H + (context_items[commands[i]].separator ? CONTEXT_SEPARATOR_H : 0);
    }
    UINT flags = TPM_RETURNCMD | TPM_RIGHTBUTTON;
    HMONITOR screen = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
    MONITORINFO display = {.cbSize = sizeof(display)};
    if (GetMonitorInfoW(screen, &display) && point.y + height > display.rcMonitor.bottom - 4)
        flags |= TPM_BOTTOMALIGN;
    context_owner = desktop;
    UINT command = (UINT)TrackPopupMenuEx(menu, flags, point.x, point.y, desktop, NULL);
    context_owner = NULL;
    DestroyMenu(menu);
    if (command && IsWindow(desktop)) context_action(desktop, command, path);
    return TRUE;
}
