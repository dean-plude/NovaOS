/* Theme background coverage and logical hit-test segments. */
#define UXAPI __declspec(dllexport)
#include <nova_uxtheme.h>
#include <stdint.h>

GDIAPI BOOL PtInRegion(HRGN region, int x, int y);

enum {
    TMT_SIZINGMARGINS_ID = 3601,
    TMT_CONTENTMARGINS_ID = 3602,
    TMT_BGTYPE_ID = 4001,
    BT_BORDERFILL_VALUE = 1,
    MAX_THEME_REGION_EDGE = 32768,
    MAX_THEME_REGION_PIXELS = 16 * 1024 * 1024,
    MAX_THEME_REGION_RECTS = 2048,
    RDH_RECTANGLES_VALUE = 1
};

#define PROPERTY_MISSING HRESULT_FROM_WIN32(ERROR_NOT_FOUND)
#define REGION_TOO_COMPLEX HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_MEMORY)

static HRESULT background_size(HTHEME theme, int part, int state, const RECT *bounds, SIZE *size,
                               int *type)
{
    HRESULT hr = GetThemeEnumValue(theme, part, state, TMT_BGTYPE_ID, type);
    if (FAILED(hr)) return hr;
    if (!IsThemePartDefined(theme, part, 0)) return PROPERTY_MISSING;

    int64_t width = (int64_t)bounds->right - bounds->left;
    int64_t height = (int64_t)bounds->bottom - bounds->top;
    if (width < 0 || height < 0 || width > MAX_THEME_REGION_EDGE || height > MAX_THEME_REGION_EDGE)
        return E_INVALIDARG;
    *size = (SIZE){(LONG)width, (LONG)height};
    return S_OK;
}

/* Probe the existing GDI paint over two opposite backgrounds. Comparing only
 * RGB covers opaque black and white, color-keyed pixels, and partial alpha.
 * The viewport maps a small tile back to its position in the full rectangle. */
static HRESULT background_coverage(HTHEME theme, HDC reference, int part, int state,
                                   SIZE size, const RECT *tile, BYTE *covered)
{
    int width = tile->right - tile->left, height = tile->bottom - tile->top;
    size_t count = (size_t)width * (size_t)height;
    HDC dc = CreateCompatibleDC(reference);
    if (!dc) return E_OUTOFMEMORY;

    BITMAPINFO info = {0};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    DWORD *pixels = NULL;
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, (void **)&pixels, NULL, 0);
    HGDIOBJ old = bitmap && pixels ? SelectObject(dc, bitmap) : NULL;

    HRESULT hr = E_OUTOFMEMORY;
    if (old && old != (HGDIOBJ)(INT_PTR)-1) {
        hr = E_FAIL;
        if (SetViewportOrgEx(dc, -tile->left, -tile->top, NULL)) {
            RECT destination = {0, 0, size.cx, size.cy};
            for (unsigned pass = 0; pass < 2; ++pass) {
                DWORD fill = pass ? 0x00ffffff : 0;
                for (size_t i = 0; i < count; ++i) pixels[i] = fill | 0xff000000;
                hr = DrawThemeBackground(theme, dc, part, state, &destination, tile);
                if (FAILED(hr)) break;
                GdiFlush();

                for (size_t i = 0; i < count; ++i) {
                    BOOL changed = (pixels[i] & 0x00ffffff) != fill;
                    covered[i] = (BYTE)(changed || (pass && covered[i]));
                }
            }
        }
        SelectObject(dc, old);
    }
    if (bitmap) DeleteObject(bitmap);
    DeleteDC(dc);
    return hr;
}

static HRESULT region_from_coverage(const BYTE *covered, SIZE size, const RECT *bounds, HRGN *out)
{
    /* Region rectangles are canonically sorted in bands. Keep one extra row
     * so a repeated band can extend even when the finalized list is full. */
    size_t bytes = sizeof(RGNDATAHEADER) +
                   (MAX_THEME_REGION_RECTS + ((size_t)size.cx + 1) / 2) * sizeof(RECT);
    HANDLE heap = GetProcessHeap();
    RGNDATA *data = HeapAlloc(heap, 0, bytes);
    if (!data) return E_OUTOFMEMORY;
    RECT *rects = (RECT *)((BYTE *)data + sizeof(RGNDATAHEADER));

    DWORD count = 0, previous = 0;
    for (LONG y = 0; y < size.cy; ++y) {
        DWORD row_start = count;
        const BYTE *row = covered + (size_t)y * (size_t)size.cx;
        for (LONG x = 0; x < size.cx;) {
            if (!row[x]) {
                ++x;
                continue;
            }

            LONG left = x;
            do { ++x; } while (x < size.cx && row[x]);
            rects[count++] = (RECT){bounds->left + left, bounds->top + y,
                                   bounds->left + x, bounds->top + (y + 1)};
        }

        if (count != row_start && row_start - previous == count - row_start &&
            rects[previous].bottom == bounds->top + y) {
            DWORD same = 0;
            while (same < count - row_start &&
                   rects[previous + same].left == rects[row_start + same].left &&
                   rects[previous + same].right == rects[row_start + same].right)
                ++same;
            if (same == count - row_start) {
                for (DWORD i = previous; i < row_start; ++i) ++rects[i].bottom;
                count = row_start;
                continue;
            }
        }
        if (count > MAX_THEME_REGION_RECTS) {
            HeapFree(heap, 0, data);
            return REGION_TOO_COMPLEX;
        }
        previous = row_start;
    }

    HRGN region = NULL;
    if (!count) {
        region = CreateRectRgn(0, 0, 0, 0);
    } else if (count == 1) {
        region = CreateRectRgn(rects[0].left, rects[0].top, rects[0].right, rects[0].bottom);
    } else {
        RECT box = rects[0];
        for (DWORD i = 1; i < count; ++i) {
            if (rects[i].left < box.left) box.left = rects[i].left;
            if (rects[i].right > box.right) box.right = rects[i].right;
            if (rects[i].bottom > box.bottom) box.bottom = rects[i].bottom;
        }
        data->rdh = (RGNDATAHEADER){sizeof(data->rdh), RDH_RECTANGLES_VALUE, count,
                                    count * sizeof(RECT), box};
        region = ExtCreateRegion(NULL, sizeof(data->rdh) + data->rdh.nRgnSize, data);
    }
    HeapFree(heap, 0, data);
    if (!region) return E_OUTOFMEMORY;
    *out = region;
    return S_OK;
}

UXAPI HRESULT WINAPI GetThemeBackgroundRegion(HTHEME theme, HDC dc, int part, int state,
                                              const RECT *bounds, HRGN *out)
{
    if (!bounds || !out) return E_INVALIDARG;
    *out = NULL;

    SIZE size;
    int type;
    HRESULT hr = background_size(theme, part, state, bounds, &size, &type);
    if (FAILED(hr)) return hr;

    size_t count = (size_t)size.cx * (size_t)size.cy;
    if (!count) {
        *out = CreateRectRgn(0, 0, 0, 0);
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    if (count > MAX_THEME_REGION_PIXELS) return REGION_TOO_COMPLEX;

    HANDLE heap = GetProcessHeap();
    BYTE *covered = HeapAlloc(heap, 0, count);
    if (!covered) return E_OUTOFMEMORY;
    RECT tile = {0, 0, size.cx, size.cy};
    hr = background_coverage(theme, dc, part, state, size, &tile, covered);
    if (SUCCEEDED(hr)) hr = region_from_coverage(covered, size, bounds, out);
    HeapFree(heap, 0, covered);
    return hr;
}

static HRESULT hit_margins(HTHEME theme, HDC dc, int part, int state, DWORD options,
                           const RECT *bounds, int type, MARGINS *out)
{
    if (options & HTTB_SYSTEMSIZINGMARGINS) {
        int xdpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 0;
        int ydpi = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 0;
        UINT sysdpi = GetDpiForSystem();
        int horizontal = GetSystemMetricsForDpi(SM_CXFRAME, xdpi > 0 ? (UINT)xdpi : sysdpi);
        int vertical = GetSystemMetricsForDpi(SM_CYFRAME, ydpi > 0 ? (UINT)ydpi : sysdpi);
        *out = (MARGINS){horizontal, horizontal, vertical, vertical};
        return S_OK;
    }

    HRESULT hr = GetThemeMargins(theme, dc, part, state, TMT_CONTENTMARGINS_ID, bounds, out);
    if (hr == PROPERTY_MISSING)
        hr = GetThemeMargins(theme, dc, part, state, TMT_SIZINGMARGINS_ID, bounds, out);
    if (hr != PROPERTY_MISSING) return hr;

    SIZE minimum = {0};
    if (type == BT_BORDERFILL_VALUE) {
        hr = GetThemePartSize(theme, dc, part, state, NULL, TS_MIN, &minimum);
        if (FAILED(hr)) return hr;
    }
    *out = (MARGINS){minimum.cx / 2, minimum.cx / 2, minimum.cy / 2, minimum.cy / 2};
    return S_OK;
}

static int axis_segment(LONG pos, LONG span, int leading, int trailing)
{
    if (leading < 0) leading = 0;
    if (trailing < 0) trailing = 0;
    int64_t total = (int64_t)leading + trailing;
    if (total > span) {
        leading = (int)((int64_t)span * leading / total);
        trailing = span - leading;
    }
    return pos < leading ? 0 : span - 1 - pos < trailing ? 2 : 1;
}

static WORD segment_code(int x, int y, DWORD options)
{
    static const WORD sides[3][3] = {
        {HTTOPLEFT, HTTOP, HTTOPRIGHT},
        {HTLEFT, HTCLIENT, HTRIGHT},
        {HTBOTTOMLEFT, HTBOTTOM, HTBOTTOMRIGHT}
    };
    if (x == 1 && y == 1) return HTCLIENT;
    if (options == HTTB_BACKGROUNDSEG || options == HTTB_SYSTEMSIZINGMARGINS)
        return sides[y][x];

    DWORD horizontal = x == 0 ? HTTB_RESIZINGBORDER_LEFT : x == 2 ? HTTB_RESIZINGBORDER_RIGHT : 0;
    DWORD vertical = y == 0 ? HTTB_RESIZINGBORDER_TOP : y == 2 ? HTTB_RESIZINGBORDER_BOTTOM : 0;
    if (options & (horizontal | vertical))
        return sides[options & vertical ? y : 1][options & horizontal ? x : 1];
    if (y == 0 && (options & HTTB_CAPTION)) return HTCAPTION;
    return options & (HTTB_FIXEDBORDER | HTTB_RESIZINGBORDER) ? HTBORDER : HTCLIENT;
}

UXAPI HRESULT WINAPI HitTestThemeBackground(HTHEME theme, HDC dc, int part, int state, DWORD options,
                                            const RECT *bounds, HRGN region, POINT point, WORD *out)
{
    if (!bounds || !out) return E_INVALIDARG;
    SIZE size;
    int type;
    HRESULT hr = background_size(theme, part, state, bounds, &size, &type);
    if (FAILED(hr)) return hr;

    const DWORD valid = HTTB_FIXEDBORDER | HTTB_CAPTION | HTTB_RESIZINGBORDER |
                        HTTB_SIZINGTEMPLATE | HTTB_SYSTEMSIZINGMARGINS;
    if (options & ~valid) return E_INVALIDARG;
    /* A sizing template uses the theme's own sizing margins. If callers set
     * both mutually-exclusive margin modes, the template takes precedence. */
    if (options & HTTB_SIZINGTEMPLATE) options &= ~HTTB_SYSTEMSIZINGMARGINS;
    if (region) {
        RECT actual;
        if (!GetRgnBox(region, &actual)) return E_HANDLE;
    }
    if (!PtInRect(bounds, point) || (region && !PtInRegion(region, point.x, point.y))) {
        *out = HTNOWHERE;
        return S_OK;
    }

    LONG x = point.x - bounds->left, y = point.y - bounds->top;
    if (!region) {
        BYTE covered;
        RECT tile = {x, y, x + 1, y + 1};
        hr = background_coverage(theme, dc, part, state, size, &tile, &covered);
        if (FAILED(hr)) return hr;
        if (!covered) {
            *out = HTNOWHERE;
            return S_OK;
        }
    }

    MARGINS margins;
    hr = hit_margins(theme, dc, part, state, options, bounds, type, &margins);
    if (FAILED(hr)) return hr;
    *out = segment_code(axis_segment(x, size.cx, margins.cxLeftWidth, margins.cxRightWidth),
                        axis_segment(y, size.cy, margins.cyTopHeight, margins.cyBottomHeight), options);
    return S_OK;
}
