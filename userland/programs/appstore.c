/* Standalone catalog reader and launcher for installed Store applications. */
#include <windows.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "native_window_paint.h"
#include "store_catalog_win32.h"
#define STORE_RECT NATIVE_RECT
#include "../../kernel/apps/store_view.h"

static StoreCatalog *catalog;
static StoreBadges *badges;
static HFONT bold, heading;
static HICON store_icon;
static unsigned category, visible_count;
static int scroll;
static unsigned visible[STORE_MAX_APPS];
static char message[96];

BOOL WINAPI GradientFill(HDC, void *, ULONG, void *, ULONG, ULONG);

static GdiColor GdiLerp(GdiColor a, GdiColor b, int blend)
{
    return RGB((GetRValue(a) * (255 - blend) + GetRValue(b) * blend) / 255,
               (GetGValue(a) * (255 - blend) + GetGValue(b) * blend) / 255,
               (GetBValue(a) * (255 - blend) + GetBValue(b) * blend) / 255);
}

static void GdiRoundGradV(GdiRect r, int radius, GdiColor top, GdiColor bottom)
{
    /* The stock tiles use an opaque vertical gradient. The HDC supplies clipping. */
    (void)radius;
    RECT rect = bounds(r);
    struct {
        LONG x, y;
        USHORT red, green, blue, alpha;
    } vertices[] = {
        {rect.left, rect.top, GetRValue(top) << 8, GetGValue(top) << 8, GetBValue(top) << 8, 0},
        {rect.right, rect.bottom, GetRValue(bottom) << 8, GetGValue(bottom) << 8, GetBValue(bottom) << 8, 0},
    };
    struct {
        ULONG first, second;
    } mesh = {0, 1};
    if (!GradientFill(dc, vertices, 2, &mesh, 1, 1))
        GdiFillRect(r, bottom);
}

static void style_text(HFONT style, int x, int y, const char *text, GdiColor color)
{
    HGDIOBJ old = SelectObject(dc, style);
    GdiTextT(x, y, text, color);
    SelectObject(dc, old);
}

static void GdiTextBold(int x, int y, const char *text, GdiColor color)
{
    style_text(bold, x, y, text, color);
}

static void GdiTextLarge(int x, int y, const char *text, GdiColor color)
{
    style_text(heading, x, y, text, color);
}

static int GdiTextBoldW(const char *text)
{
    HGDIOBJ old = SelectObject(dc, bold);
    int width = GdiTextW(text);
    SelectObject(dc, old);
    return width;
}

static void UiPaintButton(GdiRect r, const char *label, bool primary)
{
    GdiRoundRect(r, 6, primary ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
    if (!primary)
        GdiRoundBorderAlpha(r, 6, GDI_WHITE, 18);
    GdiTextCenter(r.x, r.y + (r.h - GDI_FONT_H) / 2, r.w, label, primary ? RGB(0, 0, 0) : UI_TEXT);
}

static void UiPaintScrollbar(const NovaWmScrollPaint *bar, GdiRect c)
{
    if (bar->max <= bar->page || bar->height <= 4)
        return;
    GdiRect rect = STORE_RECT(c.x + bar->x, c.y + bar->y, bar->width, bar->height);
    GdiFillRect(rect, UI_PANEL);
    int track = rect.h - 4, thumb = MulDiv(track, bar->page, bar->max);
    if (thumb < 8)
        thumb = track < 8 ? track : 8;
    int y = rect.y + 2 + MulDiv(track - thumb, bar->pos, bar->max - bar->page);
    GdiRoundRect(STORE_RECT(rect.x + 3, y, rect.w - 6, thumb), 3, UI_HOVER, GDI_TRANSPARENT);
}

#include "../../kernel/apps/store_chrome.inc"

static char *read_file(const char *path, DWORD limit, DWORD *bytes)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    LARGE_INTEGER size;
    char *text = NULL;
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart <= limit) {
        text = malloc((size_t)size.QuadPart);
        if (text &&
            (!ReadFile(f, text, (DWORD)size.QuadPart, bytes, NULL) || *bytes != (DWORD)size.QuadPart)) {
            free(text);
            text = NULL;
        }
    }
    CloseHandle(f);
    return text;
}

static void load_catalog(void)
{
    static const char *const paths[] = {"C:" STORE_CATALOG_PATH, "C:" STORE_DEFAULT_PATH};
    DWORD bytes;
    for (unsigned i = 0; i < sizeof(paths) / sizeof(*paths); ++i) {
        char *data = read_file(paths[i], STORE_JSON_MAX, &bytes);
        if (!data)
            continue;
        StoreCatalog *parsed = store_catalog_parse(data, bytes);
        free(data);
        if (!parsed)
            continue;
        free(catalog);
        catalog = parsed;
        strcpy(message, i ? "Using offline catalog" : "Using saved catalog");
        break;
    }
    if (!catalog)
        strcpy(message, "No valid local catalog");
    char *data = read_file("C:" STORE_BADGES_PATH, STORE_BADGES_MAX, &bytes);
    if (data) {
        StoreBadges *parsed = store_badges_parse(data, bytes);
        free(data);
        if (parsed) {
            free(badges);
            badges = parsed;
        }
    }
}

static bool installed_path(const StoreApp *app, char path[MAX_PATH])
{
    int length;
    if (app->exe) {
        /* Wildcard archive paths still use the built-in Store's resolver. */
        if (strpbrk(app->exe, "*?"))
            return false;
        length = snprintf(path, MAX_PATH, "%s%s", app->exe[0] == '\\' ? "C:" : "C:\\Programs\\", app->exe);
    } else if (app->kind == KIND_PORTABLE) {
        length = snprintf(path, MAX_PATH, "C:\\Downloads\\%s", app->file);
    } else
        return false;
    if (length < 0 || length >= MAX_PATH)
        return false;
    DWORD attrs = GetFileAttributesA(path);
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

static void rebuild_rows(void)
{
    visible_count = 0;
    if (!catalog)
        return;
    for (int i = 0; i < catalog->count; ++i) {
        const StoreApp *app = &catalog->apps[i];
        char path[MAX_PATH];
        if (category == CAT_ALL || category == (unsigned)app->category ||
            (category == CAT_INSTALLED && installed_path(app, path)))
            visible[visible_count++] = (unsigned)i;
    }
}

static void read_row(void *unused, unsigned index, StoreRowView *row)
{
    (void)unused;
    const StoreApp *app = &catalog->apps[visible[index]];
    char path[MAX_PATH];
    bool installed = installed_path(app, path);
    const StoreBadge *badge = store_badge(badges, app->name);
    static char badge_label[48], status[96];
    if (!badge)
        badge_label[0] = 0;
    else if (badge->result != BADGE_PASSED)
        strcpy(badge_label, "Failed last nightly");
    else if (badge->rating)
        snprintf(badge_label, sizeof(badge_label), "Verified: %s", badge->rating);
    else
        strcpy(badge_label, "Verified");
    if (installed)
        snprintf(status, sizeof(status), "Installed  -  %s", app->note);
    else if (app->size_mb)
        snprintf(status, sizeof(status), "%u MB  -  %s", app->size_mb, app->note);
    else
        snprintf(status, sizeof(status), "%s", app->note);
    *row = (StoreRowView){
        .color = app->color,
        .button = installed ? BTN_OPEN : BTN_NONE,
        .flags = (installed ? 0 : STORE_ROW_READ_ONLY) |
                 (badge && badge->result == BADGE_PASSED ? STORE_ROW_BADGE_PASSED : 0),
        .name = app->name,
        .publisher = app->publisher,
        .summary = app->summary,
        .label = app->label,
        .badge = badge_label,
        .status = status,
    };
}

static void draw_icon(void *unused, int x, int y, int size)
{
    (void)unused;
    if (store_icon)
        DrawIconEx(dc, px(x), px(y), store_icon, px(size), px(size), 0, NULL, DI_NORMAL);
}

static int maximum(GdiRect c)
{
    int last = (int)visible_count * STORE_ROW + 12 - (c.h - STORE_HEAD);
    return last > 0 ? last : 0;
}

static void paint(HWND w)
{
    PAINTSTRUCT ps;
    dc = BeginPaint(w, &ps);
    update = ps.rcPaint;
    GdiRect c = client(w);
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    GdiSetClip(c);
    GdiFillRect(c, UI_BG);
    if (c.w >= 500 && c.h > STORE_HEAD) {
        NovaWmStoreHeader header = {.category = category, .count = visible_count};
        snprintf(header.catalog_status, sizeof(header.catalog_status), "%s", message);
        snprintf(header.count_text, sizeof(header.count_text), "%u app%s", visible_count,
                 visible_count == 1 ? "" : "s");
        if (badges)
            snprintf(header.nightly, sizeof(header.nightly), "Nightly %s", badges->date);
        if (scroll > maximum(c))
            scroll = maximum(c);
        GdiRect bar = StoreBarRect(c);
        header.bar = (NovaWmScrollPaint){
            .x = bar.x,
            .y = bar.y,
            .width = bar.w,
            .height = bar.h,
            .max = (int)visible_count * STORE_ROW + 12,
            .page = bar.h,
            .pos = scroll,
        };
        StorePaintView(&header, c, read_row, NULL, draw_icon, NULL);
    }
    SelectObject(dc, old);
    EndPaint(w, &ps);
}

static bool hit(GdiRect r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

static void click(HWND w, int x, int y)
{
    GdiRect c = client(w);
    if (hit(StoreRefreshRect(c), x, y)) {
        load_catalog();
        rebuild_rows();
    } else if (hit(StoreCategoryRect(CAT_UPDATES), x, y)) {
        strcpy(message, "Updates use the built-in Store");
    } else if (x < STORE_SIDE) {
        for (int i = 0; i < CAT_UPDATES; ++i)
            if (hit(StoreCategoryRect(i), x, y)) {
                category = (unsigned)i;
                scroll = 0;
                rebuild_rows();
                break;
            }
    } else {
        GdiRect list = StoreListRect(c, maximum(c) > 0);
        int offset = y - list.y - 6 + scroll;
        if (offset >= 0 && y >= list.y && y < list.y + list.h) {
            unsigned index = (unsigned)(offset / STORE_ROW);
            if (index < visible_count &&
                hit(StoreButtonRect(list, StoreRowY(list, (int)index, scroll)), x, y)) {
                const StoreApp *app = &catalog->apps[visible[index]];
                char path[MAX_PATH];
                if (installed_path(app, path)) {
                    STARTUPINFOA startup = {.cb = sizeof(startup)};
                    PROCESS_INFORMATION process;
                    char args[MAX_PATH + 4];
                    snprintf(args, sizeof(args), "\"%s\"", path);
                    if (CreateProcessA(path, args, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process)) {
                        CloseHandle(process.hThread);
                        CloseHandle(process.hProcess);
                    } else
                        strcpy(message, "Could not open the app");
                }
            }
        }
    }
    InvalidateRect(w, NULL, FALSE);
}

static void fonts(HWND w)
{
    UINT current = GetDpiForWindow(w);
    dpi = current ? current : 96;
    if (font)
        DeleteObject(font);
    if (bold)
        DeleteObject(bold);
    if (heading)
        DeleteObject(heading);
    font = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY,
                       DEFAULT_PITCH, L"Inter");
    bold = CreateFontW(-px(13), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY,
                       DEFAULT_PITCH, L"Inter");
    heading = CreateFontW(-px(24), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY,
                          DEFAULT_PITCH, L"Inter");
}

static LRESULT CALLBACK window_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT:
        paint(w);
        return 0;
    case WM_LBUTTONUP:
        click(w, logical((short)LOWORD(lp)), logical((short)HIWORD(lp)));
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_F5) {
            load_catalog();
            rebuild_rows();
            InvalidateRect(w, NULL, FALSE);
            return 0;
        }
        break;
    case WM_MOUSEWHEEL:
        scroll -= 3 * STORE_ROW * (short)HIWORD(wp) / WHEEL_DELTA;
        if (scroll < 0)
            scroll = 0;
        InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        fonts(w);
        SetWindowPos(w, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE:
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
    load_catalog();
    rebuild_rows();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW cls = {
        .lpfnWndProc = window_proc,
        .hInstance = instance,
        .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)),
        .lpszClassName = L"NovaAppStore",
    };
    if (!RegisterClassW(&cls))
        return 1;
    UINT system_dpi = GetDpiForSystem();
    if (system_dpi)
        dpi = system_dpi;
    RECT frame = {0, 0, px(820), px(540)};
    AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    HWND w =
        CreateWindowExW(0, cls.lpszClassName, L"App Store", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                        frame.right - frame.left, frame.bottom - frame.top, NULL, NULL, instance, NULL);
    if (!w)
        return 1;
    fonts(w);
    store_icon = (HICON)LoadImageW(NULL, L"C:\\Windows\\Web\\Icons\\Beam\\app-store.ico", IMAGE_ICON, 0, 0,
                                   LR_LOADFROMFILE);
    ShowWindow(w, SW_SHOW);
    UpdateWindow(w);
    MSG msg;
    BOOL result;
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (font)
        DeleteObject(font);
    if (bold)
        DeleteObject(bold);
    if (heading)
        DeleteObject(heading);
    if (store_icon)
        DestroyIcon(store_icon);
    free(catalog);
    free(badges);
    return result < 0;
}
