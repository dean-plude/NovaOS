#include "theme_frame_dc.h"
#include <nova_theme.h>

static HDC dc;
static HBITMAP image;
static uint32_t *bits;
static int capacity_x, capacity_y;
static void *cached_theme;
static unsigned cached_dpi;
static uint64_t cached_generation;

uint64_t NovaWmThemeGeneration(void)
{
    return NovaThemeGeneration();
}

void *NovaWmOpenFrameTheme(unsigned dpi)
{
    /* The compositor has no USER window from which UXTheme could infer DPI. */
    uint64_t generation = NovaThemeGeneration();
    if (cached_theme && (cached_dpi != dpi || cached_generation != generation)) {
        CloseThemeData(cached_theme);
        cached_theme = NULL;
    }
    if (!cached_theme) {
        cached_theme = OpenThemeDataForDpi(NULL, L"WINDOW", dpi);
        if (cached_theme) {
            cached_dpi = dpi;
            cached_generation = generation;
        }
    }
    return cached_theme;
}

void NovaWmCloseFrameTheme(void *theme)
{
    /* The compositor reuses one handle for the current theme generation/DPI. */
    (void)theme;
}

uint32_t *NovaWmFrameDib(int width, int height, int *stride)
{
    if (width <= 0 || height <= 0 || (uint64_t)width * height > 16u * 1024u * 1024u)
        return NULL;
    if (!dc) dc = CreateCompatibleDC(NULL);
    if (!dc) return NULL;
    if (width > capacity_x || height > capacity_y) {
        int next_x = width > capacity_x ? width : capacity_x;
        int next_y = height > capacity_y ? height : capacity_y;
        BITMAPINFO info = {0};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = next_x;
        info.bmiHeader.biHeight = -next_y;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void *pixels = NULL;
        HBITMAP replacement = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, NULL, 0);
        if (!replacement || !pixels) {
            if (replacement) DeleteObject(replacement);
            return NULL;
        }
        HGDIOBJ old = SelectObject(dc, replacement);
        if (!old) {
            DeleteObject(replacement);
            return NULL;
        }
        if (image) DeleteObject(image);
        image = replacement;
        bits = pixels;
        capacity_x = next_x;
        capacity_y = next_y;
    }
    *stride = capacity_x;
    return bits;
}

bool NovaWmDrawFrameDib(void *theme, int part, int state, NovaThemeRect bounds,
                        int width, int height, const char *title, NovaThemeRect text)
{
    int saved = SaveDC(dc);
    if (!saved) return false;
    IntersectClipRect(dc, 0, 0, width, height);
    RECT rect = {bounds.left, bounds.top, bounds.right, bounds.bottom};
    HRESULT r = DrawThemeBackground(theme, dc, part, state, &rect, NULL);
    if (r == S_OK && title && *title && text.right > text.left) {
        WCHAR label[256];
        int n = MultiByteToWideChar(CP_UTF8, 0, title, -1, label, ARRAYSIZE(label));
        if (n) {
            RECT area = {text.left, text.top, text.right, text.bottom};
            UINT format = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX;
            if ((int)lstrlenW(label)) {
                SetTextColor(dc, GetSysColor(COLOR_CAPTIONTEXT));
                r = DrawThemeText(theme, dc, part, state, label, n - 1, format, 0, &area);
            }
        }
    }
    RestoreDC(dc, saved);
    return r == S_OK;
}
