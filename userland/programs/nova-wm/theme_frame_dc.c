#include "theme_frame_dc.h"
#include <nova_theme.h>
#include "../../../include/nova_wm.h"
#include <stdio.h>

__declspec(dllimport) long __stdcall NtNovaWmCtl(const NovaWmRequest *, unsigned long,
                                                void *, unsigned long);

enum { AQUA_FRAME_METRICS = 0x7f01, AQUA_FRAME_LAYOUT = 0x7f02,
       AQUA_CORNER_RADIUS = 0x7f03, AQUA_TITLE_ALIGNMENT = 0x7f04 };
enum {
    TMT_DWM_OPACITY = 2430, TMT_DWM_COLORIZATIONCOLOR = 2431,
    TMT_CAPTIONMARGINS = 3603, TMT_ATLASRECT = 8002,
};

static HDC dc;
static HBITMAP image;
static uint32_t *bits;
static int capacity_x, capacity_y;
static HTHEME cached_theme, cached_dwm;
static bool frame_themes_ready;
static unsigned cached_dpi;
static uint64_t cached_generation;
static uint64_t metrics_epoch, metrics_generation;
static bool metrics_logged;
static uint32_t frame_parts_logged;

static int logical_metric(int device_pixels, unsigned dpi)
{
    return dpi ? (int)(((int64_t)device_pixels * 96 + dpi / 2) / dpi) : device_pixels;
}

uint64_t NovaWmThemeGeneration(void)
{
    return NovaThemeGeneration();
}

void NovaWmSyncFrameMetrics(uint64_t epoch, unsigned dpi)
{
    uint64_t generation = NovaThemeGeneration();
    if (metrics_epoch == epoch && metrics_generation == generation) return;
    NovaWmFrameMetricsRequest request = {
        .header = {.size = sizeof(request), .version = NOVA_WM_PROTOCOL_VERSION,
                   .operation = NOVA_WM_FRAME_METRICS_APPLY, .epoch = epoch},
        .caption_height = 32, .button_width = 46, .close_button_width = 0,
        .button_height = 32, .button_gap = 0, .button_inset = 0, .button_side = 0,
        .title_alignment = 0, .corner_radius = 8,
    };
    HTHEME theme = (HTHEME)NovaWmOpenFrameTheme(dpi);
    if (theme) {
        RECT metrics;
        POINT layout;
        int radius, alignment;
        HRESULT hr_metrics = GetThemeRect(theme, 1, 1, AQUA_FRAME_METRICS, &metrics);
        HRESULT hr_layout = GetThemePosition(theme, 1, 1, AQUA_FRAME_LAYOUT, &layout);
        HRESULT hr_radius = GetThemeMetric(theme, NULL, 1, 1, AQUA_CORNER_RADIUS, &radius);
        HRESULT hr_alignment = GetThemeEnumValue(theme, 1, 1, AQUA_TITLE_ALIGNMENT, &alignment);
        if (SUCCEEDED(hr_radius) && radius >= 0) {
            int logical_radius = logical_metric(radius, dpi);
            if (logical_radius <= 32) request.corner_radius = logical_radius;
        }
        if (!metrics_logged) {
            printf("nova-wm: theme frame metric HRESULTs %08lx %08lx %08lx %08lx\n",
                   (unsigned long)hr_metrics, (unsigned long)hr_layout,
                   (unsigned long)hr_radius, (unsigned long)hr_alignment);
            fflush(stdout);
            metrics_logged = true;
        }
        if (SUCCEEDED(hr_metrics) && SUCCEEDED(hr_layout) &&
            SUCCEEDED(hr_radius) && SUCCEEDED(hr_alignment)) {
            /* WM geometry is in logical pixels; only the Ring 3 drawing
             * target and theme bitmaps are device-scaled. */
            request.caption_height = metrics.left;
            request.button_width = metrics.top;
            request.close_button_width = request.button_width;
            request.button_height = metrics.right;
            request.button_gap = metrics.bottom;
            request.button_inset = layout.x;
            request.button_side = layout.y;
            request.title_alignment = alignment;
            printf("nova-wm: frame metrics caption=%d button=%dx%d gap=%d inset=%d side=%d align=%d radius=%d dpi=%u\n",
                   request.caption_height, request.button_width, request.button_height,
                   request.button_gap, request.button_inset, request.button_side,
                   request.title_alignment, request.corner_radius, dpi);
            fflush(stdout);
        } else {
            /* Stock MSStyles describe WINDOW geometry through their caption
             * and button parts. Read those sizes instead of substituting
             * Aqua-specific frame dimensions. */
            SIZE caption_size = {0}, min_size = {0}, max_size = {0}, close_size = {0};
            RECT caption_bounds;
            HRESULT hr_caption = GetThemePartSize(theme, NULL, 1, 1, NULL, TS_TRUE, &caption_size);
            if (SUCCEEDED(hr_caption) && caption_size.cx > 0 && caption_size.cy > 0) {
                caption_bounds = (RECT){0, 0, caption_size.cx, caption_size.cy};
                HRESULT hr_min = GetThemePartSize(theme, NULL, 15, 1, &caption_bounds, TS_TRUE, &min_size);
                HRESULT hr_max = GetThemePartSize(theme, NULL, 17, 1, &caption_bounds, TS_TRUE, &max_size);
                HRESULT hr_close = GetThemePartSize(theme, NULL, 18, 1, &caption_bounds, TS_TRUE, &close_size);
                if (SUCCEEDED(hr_min) && SUCCEEDED(hr_max) && SUCCEEDED(hr_close)) {
                    request.caption_height = logical_metric(caption_size.cy, dpi);
                    request.button_width = logical_metric(min_size.cx > max_size.cx ?
                                                          min_size.cx : max_size.cx, dpi);
                    request.close_button_width = logical_metric(close_size.cx, dpi);
                    int height = min_size.cy > max_size.cy ? min_size.cy : max_size.cy;
                    if (close_size.cy > height) height = close_size.cy;
                    request.button_height = logical_metric(height, dpi);
                    if (request.button_height > request.caption_height)
                        request.button_height = request.caption_height;
                    MARGINS caption_margins = {0};
                    if (SUCCEEDED(GetThemeMargins(theme, NULL, 1, 1, TMT_CAPTIONMARGINS,
                                                  NULL, &caption_margins)))
                        request.button_inset = logical_metric(caption_margins.cxRightWidth, dpi);
                    printf("nova-wm: standard frame metrics caption=%d button=%d close=%d height=%d gap=%d inset=%d dpi=%u\n",
                           request.caption_height, request.button_width, request.close_button_width,
                           request.button_height, request.button_gap, request.button_inset, dpi);
                    fflush(stdout);
                }
            }
        }
    }
    long status = NtNovaWmCtl(&request.header, sizeof(request), NULL, 0);
    {
        printf("nova-wm: frame metric apply status %08lx\n", (unsigned long)status);
        fflush(stdout);
    }
    if (!status) {
        metrics_epoch = epoch;
        metrics_generation = generation;
    }
}

void *NovaWmOpenFrameTheme(unsigned dpi)
{
    /* The compositor has no USER window from which UXTheme could infer DPI. */
    uint64_t generation = NovaThemeGeneration();
    if (!frame_themes_ready || cached_dpi != dpi || cached_generation != generation) {
        if (cached_theme) CloseThemeData(cached_theme);
        if (cached_dwm) CloseThemeData(cached_dwm);
        cached_theme = OpenThemeDataForDpi(NULL, L"WINDOW", dpi);
        cached_dwm = NULL;
        RECT metrics, atlas;
        int opacity;
        SIZE size;
        if (!cached_theme || FAILED(GetThemeRect(cached_theme, 1, 1, AQUA_FRAME_METRICS, &metrics))) {
            HTHEME dwm = OpenThemeDataForDpi(NULL, L"DWMWindow", dpi);
            /* Identify the modern atlas layout. Older versions give part 46
             * a different meaning. Validate that the selected atlas decodes. */
            if (dwm && SUCCEEDED(GetThemeRect(dwm, DWM_TOPFRAME, 1, TMT_ATLASRECT, &atlas)) &&
                SUCCEEDED(GetThemeInt(dwm, DWM_TOPFRAME, 1, TMT_DWM_OPACITY, &opacity)) &&
                SUCCEEDED(GetThemePartSize(dwm, NULL, DWM_TOPFRAME, 1, NULL, TS_TRUE, &size)))
                cached_dwm = dwm;
            else if (dwm) CloseThemeData(dwm);
        }
        cached_dpi = dpi;
        cached_generation = generation;
        frame_themes_ready = true;
    }
    return cached_theme;
}

void *NovaWmOpenDwmFrameTheme(unsigned dpi)
{
    NovaWmOpenFrameTheme(dpi);
    return cached_dwm;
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

static bool draw_frame_dib(HTHEME theme, int part, int state, bool dwm, int glyph,
                           NovaThemeRect bounds, int width, int height,
                           const char *title, NovaThemeRect text)
{
    int saved = SaveDC(dc);
    if (!saved) return false;
    IntersectClipRect(dc, 0, 0, width, height);
    RECT rect = {bounds.left, bounds.top, bounds.right, bounds.bottom};
    bool caption = dwm && (part == DWM_TOPFRAME || part == DWM_TOPFRAME_NO_SHADOW);
    int opacity = 100;
    if (caption) {
        int tint = 0;
        GetThemeInt(theme, DWM_TOPFRAME, state, TMT_DWM_OPACITY, &opacity);
        GetThemeInt(theme, DWM_TOPFRAME, state, TMT_DWM_COLORIZATIONCOLOR, &tint);
        COLORREF color = tint ? RGB((tint >> 16) & 255, (tint >> 8) & 255, tint & 255)
                             : GetSysColor(COLOR_BTNFACE);
        HBRUSH brush = CreateSolidBrush(color);
        if (!brush || !FillRect(dc, &rect, brush)) {
            if (brush) DeleteObject(brush);
            RestoreDC(dc, saved);
            return false;
        }
        DeleteObject(brush);
    }
    HRESULT r = caption && opacity == 0 ? S_OK :
                DrawThemeBackground(theme, dc, part, state, &rect, NULL);
    if (SUCCEEDED(r) && glyph) {
        SIZE size;
        r = GetThemePartSize(theme, dc, glyph, state, NULL, TS_TRUE, &size);
        if (SUCCEEDED(r)) {
            /* The selected glyph entry already contains device pixels for
             * its own DPI. Recover the atlas frame size before centering. */
            UINT glyph_dpi = cached_dpi >= 192 ? 192 : cached_dpi >= 144 ? 144 :
                             cached_dpi >= 120 ? 120 : 96;
            int w = (int)(((int64_t)size.cx * 96 + glyph_dpi / 2) / glyph_dpi);
            int h = (int)(((int64_t)size.cy * 96 + glyph_dpi / 2) / glyph_dpi);
            int x = rect.left + (rect.right - rect.left - w) / 2;
            int y = rect.top + (rect.bottom - rect.top - h) / 2;
            RECT area = {x, y, x + w, y + h};
            r = DrawThemeBackground(theme, dc, glyph, state, &area, &rect);
        }
    }
    if (part > 0 && part < 32 && !(frame_parts_logged & (1u << part))) {
        frame_parts_logged |= 1u << part;
        printf("nova-wm: frame draw part=%d state=%d hr=%08lx bounds=%d,%d-%d,%d\n",
               part, state, (unsigned long)r, rect.left, rect.top, rect.right, rect.bottom);
        fflush(stdout);
    }
    if (r == S_OK && title && *title && text.right > text.left) {
        WCHAR label[256];
        int n = MultiByteToWideChar(CP_UTF8, 0, title, -1, label, ARRAYSIZE(label));
        if (n) {
            RECT area = {text.left, text.top, text.right, text.bottom};
            LOGFONTW title_lf = {0};
            title_lf.lfHeight = -(int)((13u * cached_dpi + 48u) / 96u);
            title_lf.lfWeight = 600;
            title_lf.lfCharSet = DEFAULT_CHARSET;
            lstrcpyW(title_lf.lfFaceName, L"Segoe UI");
            HFONT title_font = CreateFontIndirectW(&title_lf);
            HGDIOBJ previous_font = title_font ? SelectObject(dc, title_font) : NULL;
            int alignment = 0;
            UINT format = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX;
            if (SUCCEEDED(GetThemeEnumValue(theme, part, state, AQUA_TITLE_ALIGNMENT, &alignment)) && alignment == 1)
                format = (format & ~DT_LEFT) | DT_CENTER;
            if ((int)lstrlenW(label)) {
                COLORREF color = GetSysColor(state == 2 ? COLOR_INACTIVECAPTIONTEXT : COLOR_CAPTIONTEXT);
                GetThemeColor(theme, caption ? DWM_TOPFRAME : part, state, 3803, &color);
                SetTextColor(dc, color);
                r = DrawThemeText(theme, dc, part, state, label, n - 1, format, 0, &area);
            }
            if (previous_font) SelectObject(dc, previous_font);
            if (title_font) DeleteObject(title_font);
        }
    }
    RestoreDC(dc, saved);
    return r == S_OK;
}

bool NovaWmDrawFrameDib(void *theme, int part, int state, NovaThemeRect bounds,
                        int width, int height, const char *title, NovaThemeRect text)
{
    return draw_frame_dib(theme, part, state, false, 0, bounds, width, height, title, text);
}

bool NovaWmDrawDwmFrameDib(void *theme, int part, int state, int glyph,
                           NovaThemeRect bounds, int width, int height,
                           const char *title, NovaThemeRect text)
{
    return draw_frame_dib(theme, part, state, true, glyph, bounds, width, height, title, text);
}
