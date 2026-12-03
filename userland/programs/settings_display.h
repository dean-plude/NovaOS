/* The Display page uses USER32 monitor and mode APIs. */
#pragma once

#include <shellscalingapi.h>
#include "../../kernel/apps/settings_display_layout.h"

typedef struct {
    HMONITOR handle;
    WCHAR name[32];
    bool primary;
} DisplayHead;

typedef struct {
    DisplayHead heads[NOVA_WM_SETTINGS_DISPLAY_MAX_HEADS];
    GdiRect screens[NOVA_WM_SETTINGS_DISPLAY_MAX_HEADS];
    int count, selected;
    GdiRect desktop;
    DEVMODEW current, modes[NOVA_WM_SETTINGS_DISPLAY_MAX_MODES];
    int mode_count;
    UINT effective_dpi;
    char adapter[128], monitor[96];
} DisplayPage;

static DisplayPage display_page;
static struct {
    bool active;
    int x, y, start_x, start_y, offset_x, offset_y;
} display_drag;

static BOOL CALLBACK collect_display(HMONITOR monitor, HDC context, LPRECT rect, LPARAM param)
{
    (void)context;
    (void)rect;
    DisplayPage *page = (DisplayPage *)param;
    if (page->count >= NOVA_WM_SETTINGS_DISPLAY_MAX_HEADS) return FALSE;
    MONITORINFOEXW info = {.cbSize = sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info) || IsRectEmpty(&info.rcMonitor)) return TRUE;

    DisplayHead *head = &page->heads[page->count];
    head->handle = monitor;
    head->primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
    lstrcpyW(head->name, info.szDevice);
    RECT r = info.rcMonitor;
    page->screens[page->count++] = NATIVE_RECT(r.left, r.top, r.right - r.left, r.bottom - r.top);
    return TRUE;
}

static void display_device_label(char *out, int size, LPCWSTR name)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, name, -1, out, size, NULL, NULL)) out[0] = 0;
}

static void read_selected_display(void)
{
    DisplayPage *page = &display_page;
    page->mode_count = 0;
    page->current = (DEVMODEW){.dmSize = sizeof(DEVMODEW)};
    page->effective_dpi = 0;
    page->monitor[0] = page->adapter[0] = 0;
    if (!page->count) return;

    const DisplayHead *head = &page->heads[page->selected];
    EnumDisplaySettingsExW(head->name, ENUM_CURRENT_SETTINGS, &page->current, 0);
    for (DWORD index = 0; index < NOVA_WM_SETTINGS_DISPLAY_MAX_MODES; ++index) {
        DEVMODEW mode = {.dmSize = sizeof(DEVMODEW)};
        if (!EnumDisplaySettingsExW(head->name, index, &mode, 0)) break;
        if (!mode.dmPelsWidth || !mode.dmPelsHeight) continue;
        bool known = false;
        for (int i = 0; i < page->mode_count; ++i)
            if (mode.dmPelsWidth == page->modes[i].dmPelsWidth &&
                mode.dmPelsHeight == page->modes[i].dmPelsHeight) known = true;
        if (!known) page->modes[page->mode_count++] = mode;
    }

    UINT vertical_dpi;
    if (FAILED(GetDpiForMonitor(head->handle, MDT_EFFECTIVE_DPI, &page->effective_dpi, &vertical_dpi)))
        page->effective_dpi = 0;

    DISPLAY_DEVICEW device = {.cb = sizeof(device)};
    if (EnumDisplayDevicesW(head->name, 0, &device, 0))
        display_device_label(page->monitor, sizeof(page->monitor), device.DeviceString);
    for (DWORD index = 0; index < NOVA_WM_SETTINGS_DISPLAY_MAX_HEADS; ++index) {
        device.cb = sizeof(device);
        if (!EnumDisplayDevicesW(NULL, index, &device, 0)) break;
        if (!lstrcmpiW(head->name, device.DeviceName)) {
            display_device_label(page->adapter, sizeof(page->adapter), device.DeviceString);
            break;
        }
    }
}

static void refresh_display(void)
{
    DisplayPage *page = &display_page;
    WCHAR selected_name[32] = {0};
    if (page->count) lstrcpyW(selected_name, page->heads[page->selected].name);
    page->count = 0;
    page->selected = 0;
    page->desktop = NATIVE_RECT(0, 0, 0, 0);

    /* The layout editor and NovaOS' display position setter share desktop
     * logical coordinates. Restore PMv2 before reading each effective DPI. */
    HANDLE previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_UNAWARE);
    EnumDisplayMonitors(NULL, NULL, collect_display, (LPARAM)page);
    if (previous) SetThreadDpiAwarenessContext(previous);

    RECT desktop = {0};
    for (int i = 0; i < page->count; ++i) {
        GdiRect r = page->screens[i];
        RECT monitor = {r.x, r.y, r.x + r.w, r.y + r.h};
        UnionRect(&desktop, &desktop, &monitor);
        if (!lstrcmpiW(selected_name, page->heads[i].name)) page->selected = i;
    }
    page->desktop = NATIVE_RECT(desktop.left, desktop.top, desktop.right - desktop.left, desktop.bottom - desktop.top);
    read_selected_display();
}

static int display_footer_offset(int width)
{
    return SettingsDisplayModesY(display_page.count > 1) +
           SettingsDisplayModeHeight(display_page.mode_count, SettingsDisplayColumns(width));
}

static bool display_has_dpi_choices(void)
{
    const DisplayPage *page = &display_page;
    /* Compare the physical mode with the desktop-logical monitor width.
     * Effective DPI may already be 96 even when the screen is at 2x. */
    int width = page->screens[page->selected].w;
    return page->count && page->effective_dpi && width > 0 && page->current.dmPelsWidth >= 2ull * (unsigned)width;
}

static int display_dpi_height(void)
{
    return 26 + SETTINGS_DISPLAY_CHIP_H + SETTINGS_DISPLAY_CHIP_GAP + 18;
}

static GdiRect display_dpi_chip(int x, int footer, int index)
{
    return NATIVE_RECT(x + index * (SETTINGS_DISPLAY_CHIP_W + SETTINGS_DISPLAY_CHIP_GAP),
                       footer + 26, SETTINGS_DISPLAY_CHIP_W, SETTINGS_DISPLAY_CHIP_H);
}

static int display_height(int width)
{
    if (!display_page.count) return 50;
    return display_footer_offset(width) + (display_has_dpi_choices() ? display_dpi_height() : 0) +
           (display_page.adapter[0] ? 76 : 0);
}

static GdiRect display_mode_chip(int x, int y, int width, int index)
{
    int step = SETTINGS_DISPLAY_CHIP_W + SETTINGS_DISPLAY_CHIP_GAP;
    int columns = SettingsDisplayColumns(width);
    return NATIVE_RECT(x + index % columns * step,
                       y + index / columns * (SETTINGS_DISPLAY_CHIP_H + SETTINGS_DISPLAY_CHIP_GAP),
                       SETTINGS_DISPLAY_CHIP_W, SETTINGS_DISPLAY_CHIP_H);
}

static void display_row(int x, int y, int width, const char *label, const char *value)
{
    GdiRoundRect(NATIVE_RECT(x, y, width, 44), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(x + 16, y + 14, label, UI_TEXT);
    GdiTextT(x + width - 16 - GdiTextW(value), y + 14, value, UI_TEXT2);
}

static void paint_display(int x, int y, int width)
{
    DisplayPage *page = &display_page;
    if (!page->count) {
        GdiTextT(x, y + 12, "No displays found", UI_TEXT2);
        return;
    }

    int selected = page->selected;
    GdiRect desktop = page->screens[selected];
    unsigned scale = desktop.w && page->current.dmPelsWidth ?
        page->current.dmPelsWidth * 100 / desktop.w : 100;
    char resolution[160] = "Unavailable";
    if (page->current.dmPelsWidth && page->current.dmPelsHeight)
        snprintf(resolution, sizeof(resolution), "%lu x %lu", page->current.dmPelsWidth, page->current.dmPelsHeight);
    if (page->count > 1) {
        GdiTextBold(x, y, "Arrange displays", UI_TEXT);
        int top = y + SETTINGS_DISPLAY_ARRANGE_Y;
        GdiRect card = NATIVE_RECT(x, top, width, SETTINGS_DISPLAY_ARRANGE_H);
        GdiRoundRect(card, 8, UI_CARD, GDI_TRANSPARENT);
        SettingsDisplayArrangement a = SettingsDisplayArrange(x, top, width, page->desktop);
        GdiRect saved = GdiClipRect();
        GdiSetClip(intersection(saved, card));
        HGDIOBJ old = SelectObject(dc, heading);
        for (int i = 0; i < page->count; ++i) {
            GdiRect r = SettingsDisplayMonitorRect(&a, page->screens[i]);
            if (display_drag.active && i == selected) {
                r.x = display_drag.x;
                r.y = display_drag.y;
            }
            const char label[2] = {(char)('1' + i), 0};
            GdiRoundRect(NATIVE_RECT(r.x + 1, r.y + 1, r.w - 2, r.h - 2), 4,
                         i == selected ? UI_ACCENT : UI_HOVER, GDI_TRANSPARENT);
            GdiTextCenter(r.x, r.y + r.h / 2 - 15, r.w, label, UI_TEXT);
        }
        SelectObject(dc, old);
        GdiSetClip(saved);
        char label[48];
        snprintf(label, sizeof(label), "Display %d%s", selected + 1,
                 page->heads[selected].primary ? " (main display)" : "");
        size_t len = strlen(resolution);
        snprintf(resolution + len, sizeof(resolution) - len, ", %u%%, at (%d, %d)%s%s",
                 scale, desktop.x, desktop.y, page->monitor[0] ? " - " : "", page->monitor);
        GdiTextBold(x, y + SETTINGS_DISPLAY_SELECTED_Y, label, UI_TEXT);
        display_row(x, y + SETTINGS_DISPLAY_SELECTED_Y + 26, width, "Resolution", resolution);
    } else {
        GdiTextBold(x, y, "Scale & layout", UI_TEXT);
        display_row(x, y + 26, width, "Display resolution", resolution);
        char scale_text[48];
        snprintf(scale_text, sizeof(scale_text), "%u%% (desktop %d x %d)", scale, desktop.w, desktop.h);
        display_row(x, y + 76, width, "Scale", scale_text);
    }

    int mode_y = y + SettingsDisplayModesY(page->count > 1);
    GdiTextBold(x, mode_y - 26, "Resolution", UI_TEXT);
    if (!page->mode_count) GdiTextT(x, mode_y, "No resolutions available", UI_TEXT2);
    for (int i = 0; i < page->mode_count; ++i) {
        const DEVMODEW *mode = &page->modes[i];
        bool active = mode->dmPelsWidth == page->current.dmPelsWidth && mode->dmPelsHeight == page->current.dmPelsHeight;
        GdiRect chip = display_mode_chip(x, mode_y, width, i);
        char label[32];
        snprintf(label, sizeof(label), "%lu x %lu", mode->dmPelsWidth, mode->dmPelsHeight);
        GdiRoundRect(chip, 6, active ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
        GdiTextCenter(chip.x, chip.y + 8, chip.w, label, UI_TEXT);
    }

    int footer = y + display_footer_offset(width);
    if (display_has_dpi_choices()) {
        GdiTextBold(x, footer, "DPI for DPI-aware apps", UI_TEXT);
        static const char *const labels[] = { "96 (100%)", "192 (200%)" };
        for (int i = 0; i < 2; ++i) {
            GdiRect chip = display_dpi_chip(x, footer, i);
            bool active = page->effective_dpi == (unsigned)(96 * (i + 1));
            GdiRoundRect(chip, 6, active ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
            GdiTextCenter(chip.x, chip.y + 8, chip.w, labels[i], UI_TEXT);
        }
        footer += display_dpi_height();
    }
    if (page->adapter[0]) {
        GdiTextBold(x, footer, "Display adapter", UI_TEXT);
        display_row(x, footer + 26, width, "Adapter", page->adapter);
    }
}

static void apply_display(HWND window, DEVMODEW *mode)
{
    const WCHAR *device = display_page.heads[display_page.selected].name;
    LONG result = ChangeDisplaySettingsExW(device, mode, NULL, CDS_TEST, NULL);
    if (result == DISP_CHANGE_SUCCESSFUL)
        result = ChangeDisplaySettingsExW(device, mode, NULL, CDS_UPDATEREGISTRY, NULL);
    refresh_display();
    InvalidateRect(window, NULL, FALSE);
    if (result != DISP_CHANGE_SUCCESSFUL)
        MessageBoxW(window, L"The display settings could not be applied.", L"Display", MB_OK | MB_ICONWARNING);
}

static void display_mouse_down(HWND window, int left, int top, int width, int x, int y)
{
    DisplayPage *page = &display_page;
    if (page->count > 1) {
        SettingsDisplayArrangement a = SettingsDisplayArrange(left, top + SETTINGS_DISPLAY_ARRANGE_Y,
                                                                width, page->desktop);
        for (int i = page->count - 1; i >= 0; --i) {
            GdiRect r = SettingsDisplayMonitorRect(&a, page->screens[i]);
            if (!inside(r, x, y)) continue;
            page->selected = i;
            read_selected_display();
            if (!page->heads[i].primary) {
                display_drag.active = true;
                display_drag.start_x = display_drag.x = r.x;
                display_drag.start_y = display_drag.y = r.y;
                display_drag.offset_x = x - r.x;
                display_drag.offset_y = y - r.y;
                SetCapture(window);
                if (GetCapture() != window) display_drag.active = false;
            }
            return;
        }
    }
    int mode_y = top + SettingsDisplayModesY(page->count > 1);
    for (int i = 0; i < page->mode_count; ++i) {
        if (!inside(display_mode_chip(left, mode_y, width, i), x, y)) continue;
        DEVMODEW mode = {.dmSize = sizeof(mode), .dmFields = DM_PELSWIDTH | DM_PELSHEIGHT,
                         .dmPelsWidth = page->modes[i].dmPelsWidth, .dmPelsHeight = page->modes[i].dmPelsHeight};
        if (mode.dmPelsWidth != page->current.dmPelsWidth || mode.dmPelsHeight != page->current.dmPelsHeight)
            apply_display(window, &mode);
        return;
    }
    if (!display_has_dpi_choices()) return;
    int footer = top + display_footer_offset(width);
    for (int i = 0; i < 2; ++i) {
        if (!inside(display_dpi_chip(left, footer, i), x, y)) continue;
        DEVMODEW mode = {.dmSize = sizeof(mode), .dmFields = DM_LOGPIXELS, .dmLogPixels = 96 * (i + 1)};
        if (page->effective_dpi != mode.dmLogPixels) apply_display(window, &mode);
        return;
    }
}

static void cancel_display_drag(HWND window)
{
    if (!display_drag.active) return;
    display_drag.active = false;
    if (GetCapture() == window) ReleaseCapture();
    InvalidateRect(window, NULL, FALSE);
}

static void display_mouse_up(HWND window, int left, int top, int width, int x, int y)
{
    if (!display_drag.active) return;
    DisplayPage *page = &display_page;
    int drop_x = x - display_drag.offset_x, drop_y = y - display_drag.offset_y;
    bool moved = drop_x != display_drag.start_x || drop_y != display_drag.start_y;
    cancel_display_drag(window);
    if (!moved || page->count < 2) return;

    SettingsDisplayArrangement a = SettingsDisplayArrange(left, top + SETTINGS_DISPLAY_ARRANGE_Y, width, page->desktop);
    int mx = (drop_x - a.ox) * a.den / a.num, my = (drop_y - a.oy) * a.den / a.num;
    SettingsDisplaySnap(page->screens, page->count, page->selected, &mx, &my);
    GdiRect original = page->screens[page->selected];
    if (mx != original.x || my != original.y) {
        DEVMODEW mode = {.dmSize = sizeof(mode), .dmFields = DM_POSITION, .dmPosition = {mx, my}};
        apply_display(window, &mode);
    }
}
