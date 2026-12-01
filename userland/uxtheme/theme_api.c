#define UXAPI __declspec(dllexport)
#include <nova_theme.h>
#include "theme_session.h"
#include <string.h>

#define PROPERTY_MISSING HRESULT_FROM_WIN32(ERROR_NOT_FOUND)
#define WRONG_TYPE HRESULT_FROM_WIN32(1804) /* ERROR_INVALID_DATATYPE */
#define THEME_DISABLED HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED)

enum {
    TYPE_ENUM = 200, TYPE_STRING, TYPE_INT, TYPE_BOOL, TYPE_COLOR,
    TYPE_MARGINS, TYPE_FILENAME, TYPE_SIZE, TYPE_POSITION, TYPE_RECT,
    TYPE_FONT, TYPE_INTLIST, TYPE_HBITMAP = 212, TYPE_FILENAME_LITE = 243,
    PROP_FONT = 210, PROP_TEXTCOLOR = 3803, PROP_CONTENTMARGINS = 3602,
};

typedef struct ThemeHandle {
    struct ThemeHandle *next;
    HTHEME token;
    HWND window;
    ULONGLONG generation;
    int cls;
    UINT dpi;
    DWORD flags;
} ThemeHandle;

typedef struct WindowOverride {
    struct WindowOverride *next;
    HWND window;
    LPCWSTR app, classes;
    WCHAR strings[];
} WindowOverride;

/* The session lock covers these lists as well as the current model. A stale
 * token can only be closed. Its property and drawing operations fail. */
static ThemeHandle *handles;
static WindowOverride *overrides;
static ULONG_PTR last_token;
static DWORD app_flags = STAP_ALLOW_NONCLIENT | STAP_ALLOW_CONTROLS | STAP_ALLOW_WEBCONTENT;

static BOOL local_window(HWND window)
{
    DWORD pid = 0;
    return GetWindowThreadProcessId(window, &pid) && pid == GetCurrentProcessId();
}

static WindowOverride **override_slot(HWND window)
{
    WindowOverride **slot = &overrides;
    while (*slot && (*slot)->window != window) slot = &(*slot)->next;
    return slot;
}

static ThemeHandle *find_handle(const ThemeSession *view, HTHEME token)
{
    if (!view->model || !token) return NULL;
    for (ThemeHandle *h = handles; h; h = h->next)
        if (h->token == token && h->generation == view->generation) return h;
    return NULL;
}

static void detach_window_handles(HWND window)
{
    for (ThemeHandle *h = handles; h; h = h->next)
        if (h->window == window) h->window = NULL;
}

static int resolve_class(const MsTheme *model, LPCWSTR classes, const WindowOverride *over)
{
    if (over) {
        if ((over->app && !*over->app) || (over->classes && !*over->classes)) return -1;
        if (over->classes) classes = over->classes;
        if (over->app) {
            size_t prefix = lstrlenW(over->app);
            WCHAR name[256];
            for (LPCWSTR start = classes; *start;) {
                LPCWSTR end = start;
                while (*end && *end != L';') ++end;
                size_t len = end - start;
                if (prefix + 2 + len < ARRAYSIZE(name)) {
                    memcpy(name, over->app, prefix * sizeof(WCHAR));
                    name[prefix] = name[prefix + 1] = L':';
                    memcpy(name + prefix + 2, start, len * sizeof(WCHAR));
                    name[prefix + 2 + len] = 0;
                    int cls = MsThemeClass(model, (const uint16_t *)name);
                    if (cls >= 0) return cls;
                }
                start = *end ? end + 1 : end;
            }
        }
    }
    return MsThemeClass(model, (const uint16_t *)classes);
}

UXAPI BOOL WINAPI IsThemeActive(void)
{
    const ThemeSession *view = ThemeSessionAcquire();
    BOOL active = view->model != NULL;
    ThemeSessionRelease();
    return active;
}

UXAPI BOOL WINAPI IsAppThemed(void)
{
    const ThemeSession *view = ThemeSessionAcquire();
    BOOL active = view->model && app_flags;
    ThemeSessionRelease();
    return active;
}

UXAPI DWORD WINAPI GetThemeAppProperties(void)
{
    ThemeSessionAcquire();
    DWORD flags = app_flags;
    ThemeSessionRelease();
    return flags;
}

UXAPI void WINAPI SetThemeAppProperties(DWORD flags)
{
    ThemeSessionAcquire();
    app_flags = flags & (STAP_ALLOW_NONCLIENT | STAP_ALLOW_CONTROLS | STAP_ALLOW_WEBCONTENT);
    ThemeSessionRelease();
}

static HTHEME open_theme(HWND window, LPCWSTR classes, DWORD flags, UINT dpi, BOOL associate)
{
    if (!classes || !*classes || !dpi || (flags & ~(OTD_FORCE_RECT_SIZING | OTD_NONCLIENT))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (window && !local_window(window)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return NULL;
    }

    const ThemeSession *view = ThemeSessionAcquire();
    DWORD error = ERROR_NOT_FOUND;
    HTHEME token = NULL;
    DWORD mask = (flags & OTD_NONCLIENT) ? STAP_ALLOW_NONCLIENT : STAP_ALLOW_CONTROLS;
    if (view->model && (app_flags & mask)) {
        const WindowOverride *over = window ? *override_slot(window) : NULL;
        int cls = resolve_class(view->model, classes, over);
        if (cls >= 0) {
            ThemeHandle *h = HeapAlloc(GetProcessHeap(), 0, sizeof(*h));
            if (h) {
                if (!++last_token) ++last_token;
                token = (HTHEME)last_token;
                HWND owner = associate ? window : NULL;
                if (owner) detach_window_handles(owner);
                *h = (ThemeHandle){handles, token, owner, view->generation, cls, dpi, flags};
                handles = h;
            } else error = ERROR_NOT_ENOUGH_MEMORY;
        }
    }
    ThemeSessionRelease();
    if (!token) SetLastError(error);
    return token;
}

UXAPI HTHEME WINAPI OpenThemeDataEx(HWND window, LPCWSTR classes, DWORD flags)
{
    UINT dpi = window ? GetDpiForWindow(window) : GetDpiForSystem();
    return open_theme(window, classes, flags, dpi ? dpi : 96, TRUE);
}

UXAPI HTHEME WINAPI OpenThemeData(HWND window, LPCWSTR classes)
{
    return OpenThemeDataEx(window, classes, 0);
}

UXAPI HTHEME WINAPI OpenThemeDataForDpi(HWND window, LPCWSTR classes, UINT dpi)
{
    return open_theme(window, classes, 0, dpi, TRUE);
}

UXAPI HTHEME WINAPI NovaOpenControlThemeData(HWND window, LPCWSTR classes, DWORD flags)
{
    UINT dpi = window ? GetDpiForWindow(window) : GetDpiForSystem();
    return open_theme(window, classes, flags, dpi ? dpi : 96, FALSE);
}

UXAPI HTHEME WINAPI GetWindowTheme(HWND window)
{
    if (!window) return NULL;
    const ThemeSession *view = ThemeSessionAcquire();
    HTHEME token = NULL;
    for (ThemeHandle *h = handles; h; h = h->next) {
        if (h->window == window && h->generation == view->generation && view->model) {
            token = h->token;
            break;
        }
    }
    ThemeSessionRelease();
    return token;
}

UXAPI HRESULT WINAPI CloseThemeData(HTHEME token)
{
    ThemeSessionAcquire();
    ThemeHandle **slot = &handles;
    while (*slot && (*slot)->token != token) slot = &(*slot)->next;
    ThemeHandle *h = *slot;
    BOOL found = h != NULL;
    if (found) {
        *slot = h->next;
        HeapFree(GetProcessHeap(), 0, h);
    }
    ThemeSessionRelease();
    return found ? S_OK : E_HANDLE;
}

UXAPI HRESULT WINAPI SetWindowTheme(HWND window, LPCWSTR app, LPCWSTR classes)
{
    if (!local_window(window)) return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    WindowOverride *next = NULL;
    if (app || classes) {
        size_t a = app ? lstrlenW(app) + 1u : 0;
        size_t c = classes ? lstrlenW(classes) + 1u : 0;
        if (a > 32768 || c > 32768) return E_INVALIDARG;
        next = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*next) + (a + c) * sizeof(WCHAR));
        if (!next) return E_OUTOFMEMORY;
        next->window = window;
        if (app) next->app = memcpy(next->strings, app, a * sizeof(WCHAR));
        if (classes) next->classes = memcpy(next->strings + a, classes, c * sizeof(WCHAR));
    }
    ThemeSessionAcquire();
    WindowOverride **slot = override_slot(window);
    WindowOverride *old = *slot;
    if (next) next->next = old ? old->next : NULL;
    *slot = next ? next : old ? old->next : NULL;
    if (old) HeapFree(GetProcessHeap(), 0, old);
    detach_window_handles(window);
    ThemeSessionRelease();
    SendMessageW(window, WM_THEMECHANGED, 0, 0);
    return S_OK;
}

UXAPI void WINAPI NovaThemeWindowDestroyed(HWND window)
{
    ThemeSessionAcquire();
    WindowOverride **slot = override_slot(window);
    WindowOverride *old = *slot;
    if (old) {
        *slot = old->next;
        HeapFree(GetProcessHeap(), 0, old);
    }
    detach_window_handles(window);
    ThemeSessionRelease();
}

static HRESULT property(const ThemeSession *view, ThemeHandle *h, int part, int state,
                        int id, MsProperty *p)
{
    if (!h) return E_HANDLE;
    if (part < 0 || state < 0 || id <= 0) return E_INVALIDARG;
    return MsThemeResolve(view->model, h->cls, part, state, id, p, NULL) ? S_OK : PROPERTY_MISSING;
}

static HRESULT inline_property(const ThemeSession *view, ThemeHandle *h, int part, int state,
                               int id, DWORD type, DWORD size, MsProperty *p)
{
    HRESULT r = property(view, h, part, state, id, p);
    if (FAILED(r)) return r;
    if (p->type != type) return WRONG_TYPE;
    return p->data && p->size >= size ? S_OK : PROPERTY_MISSING;
}

static HRESULT get_scalar(HTHEME token, int part, int state, int id, DWORD type, void *out)
{
    if (!out) return E_POINTER;
    const ThemeSession *view = ThemeSessionAcquire();
    MsProperty p;
    HRESULT r = inline_property(view, find_handle(view, token), part, state, id, type, 4, &p);
    if (SUCCEEDED(r)) {
        DWORD value = MsThemeReadU32(p.data);
        if (type == TYPE_BOOL) value = !!value;
        memcpy(out, &value, sizeof(value));
    }
    ThemeSessionRelease();
    return r;
}

UXAPI HRESULT WINAPI GetThemeColor(HTHEME h, int part, int state, int id, COLORREF *out)
{
    return get_scalar(h, part, state, id, TYPE_COLOR, out);
}

UXAPI HRESULT WINAPI GetThemeInt(HTHEME h, int part, int state, int id, int *out)
{
    return get_scalar(h, part, state, id, TYPE_INT, out);
}

UXAPI HRESULT WINAPI GetThemeBool(HTHEME h, int part, int state, int id, BOOL *out)
{
    return get_scalar(h, part, state, id, TYPE_BOOL, out);
}

UXAPI HRESULT WINAPI GetThemeEnumValue(HTHEME h, int part, int state, int id, int *out)
{
    return get_scalar(h, part, state, id, TYPE_ENUM, out);
}

static int scale_metric(int value, UINT dpi)
{
    int64_t n = (int64_t)value * dpi;
    n = (n + (n < 0 ? -48 : 48)) / 96;
    return n > INT32_MAX ? INT32_MAX : n < INT32_MIN ? INT32_MIN : (int)n;
}

UXAPI HRESULT WINAPI GetThemeMetric(HTHEME token, HDC dc, int part, int state, int id, int *out)
{
    (void)dc;
    if (!out) return E_POINTER;
    const ThemeSession *view = ThemeSessionAcquire();
    ThemeHandle *h = find_handle(view, token);
    MsProperty p;
    HRESULT r = inline_property(view, h, part, state, id, TYPE_SIZE, 4, &p);
    if (SUCCEEDED(r)) *out = scale_metric(MsThemeReadI32(p.data), h->dpi);
    ThemeSessionRelease();
    return r;
}

static HRESULT get_dimensions(HTHEME token, int part, int state, int id, DWORD type,
                              void *out, int elements)
{
    if (!out) return E_POINTER;
    const ThemeSession *view = ThemeSessionAcquire();
    ThemeHandle *h = find_handle(view, token);
    MsProperty p;
    HRESULT r = inline_property(view, h, part, state, id, type, elements * 4, &p);
    if (SUCCEEDED(r)) {
        int values[4];
        for (int i = 0; i < elements; ++i) values[i] = MsThemeReadI32(p.data + 4 * i);
        if (type == TYPE_MARGINS) {
            for (int i = 0; i < elements; ++i) values[i] = scale_metric(values[i], h->dpi);
        }
        memcpy(out, values, elements * sizeof(*values));
    }
    ThemeSessionRelease();
    return r;
}

UXAPI HRESULT WINAPI GetThemePosition(HTHEME h, int part, int state, int id, POINT *out)
{
    return get_dimensions(h, part, state, id, TYPE_POSITION, out, 2);
}

UXAPI HRESULT WINAPI GetThemeRect(HTHEME h, int part, int state, int id, RECT *out)
{
    return get_dimensions(h, part, state, id, TYPE_RECT, out, 4);
}

UXAPI HRESULT WINAPI GetThemeMargins(HTHEME h, HDC dc, int part, int state, int id,
                                     const RECT *bounds, MARGINS *out)
{
    (void)dc;
    (void)bounds;
    return get_dimensions(h, part, state, id, TYPE_MARGINS, out, 4);
}

static uint16_t read_word(const uint8_t *p)
{
    return p[0] | (uint16_t)p[1] << 8;
}

static HRESULT copy_utf16(const uint8_t *src, size_t count, LPWSTR out, int capacity)
{
    size_t i = 0;
    while (i < count && read_word(src + i * 2)) ++i;
    if (i >= (size_t)capacity) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    for (size_t j = 0; j < i; ++j) out[j] = read_word(src + j * 2);
    out[i] = 0;
    return S_OK;
}

static HRESULT get_string(HTHEME token, int part, int state, int id, LPWSTR out, int capacity,
                          BOOL filename)
{
    if (!out || capacity <= 0) return E_INVALIDARG;
    const ThemeSession *view = ThemeSessionAcquire();
    MsProperty p;
    HRESULT r = property(view, find_handle(view, token), part, state, id, &p);
    if (SUCCEEDED(r)) {
        if (filename ? (p.type != TYPE_FILENAME && p.type != TYPE_FILENAME_LITE && p.type != TYPE_HBITMAP)
                     : p.type != TYPE_STRING) r = WRONG_TYPE;
        else if (p.data) r = copy_utf16(p.data, p.size / 2, out, capacity);
        else if (filename && p.resource_id) {
            MsResource asset;
            if (MsThemeResource(view->model, "IMAGE", p.resource_id, &asset) ||
                MsThemeResource(view->model, "STREAM", p.resource_id, &asset)) {
                WCHAR digits[10];
                DWORD number = p.resource_id;
                int n = 0;
                do {
                    digits[n++] = L'0' + number % 10;
                    number /= 10;
                } while (number);
                if (capacity <= n + 1) r = HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
                else {
                    out[0] = L'#';
                    for (int i = 0; i < n; ++i) out[i + 1] = digits[n - i - 1];
                    out[n + 1] = 0;
                }
            } else r = PROPERTY_MISSING;
        } else {
            const uint8_t *bytes;
            uint16_t length;
            r = MsThemeStringResource(view->model, p.resource_id, &bytes, &length)
              ? copy_utf16(bytes, length, out, capacity) : PROPERTY_MISSING;
        }
    }
    ThemeSessionRelease();
    return r;
}

UXAPI HRESULT WINAPI GetThemeString(HTHEME h, int part, int state, int id, LPWSTR out, int n)
{
    return get_string(h, part, state, id, out, n, FALSE);
}

UXAPI HRESULT WINAPI GetThemeFilename(HTHEME h, int part, int state, int id, LPWSTR out, int n)
{
    return get_string(h, part, state, id, out, n, TRUE);
}

UXAPI HRESULT WINAPI GetThemePropertyOrigin(HTHEME token, int part, int state, int id, PROPERTYORIGIN *out)
{
    if (!out) return E_POINTER;
    const ThemeSession *view = ThemeSessionAcquire();
    ThemeHandle *h = find_handle(view, token);
    HRESULT r = E_HANDLE;
    if (h) {
        if (part < 0 || state < 0 || id <= 0) r = E_INVALIDARG;
        else {
            int origin = PO_NOTFOUND;
            MsProperty p;
            MsThemeResolve(view->model, h->cls, part, state, id, &p, &origin);
            *out = origin;
            r = S_OK;
        }
    }
    ThemeSessionRelease();
    return r;
}

/* System properties live in the global SysMetrics class, independently of
 * the class associated with this HTHEME. Keep these helpers internal to
 * UXTheme rather than resolving part/state zero on the caller's class. */
static HRESULT get_system_scalar(HTHEME token, int id, DWORD type, void *out)
{
    if (!out) return E_POINTER;
    if (id <= 0) return E_INVALIDARG;
    const ThemeSession *view = ThemeSessionAcquire();
    ThemeHandle *h = find_handle(view, token);
    HRESULT r = E_HANDLE;
    if (h) {
        static const uint16_t globals[] = {'g','l','o','b','a','l','s',0};
        int cls = MsThemeClass(view->model, globals);
        MsProperty p;
        if (cls < 0 || !MsThemeResolve(view->model, cls, 0, 0, id, &p, NULL))
            r = PROPERTY_MISSING;
        else if (p.type != type) r = WRONG_TYPE;
        else if (!p.data || p.size < sizeof(uint32_t)) r = PROPERTY_MISSING;
        else {
            uint32_t value = MsThemeReadU32(p.data);
            if (type == TYPE_BOOL) value = !!value;
            memcpy(out, &value, sizeof(value));
            r = S_OK;
        }
    }
    ThemeSessionRelease();
    return r;
}

HRESULT UxthemeGetSysInt(HTHEME token, int id, int *out)
{
    return get_system_scalar(token, id, TYPE_INT, out);
}

HRESULT UxthemeGetSysBool(HTHEME token, int id, BOOL *out)
{
    return get_system_scalar(token, id, TYPE_BOOL, out);
}

static BOOL resource_font(const uint8_t *bytes, uint16_t length, LOGFONTW *font)
{
    /* Text font resources store a family and a point size followed by
     * optional comma-separated style attributes. */
    size_t i = 0;
    while (i < length && read_word(bytes + i * 2) != L',') ++i;
    size_t family_length = i;
    while (family_length && read_word(bytes + (family_length - 1) * 2) == L' ')
        --family_length;
    if (!family_length || family_length >= ARRAYSIZE(font->lfFaceName) || i == length)
        return FALSE;
    for (size_t j = 0; j < family_length; ++j) font->lfFaceName[j] = read_word(bytes + j * 2);
    ++i;
    while (i < length && read_word(bytes + i * 2) == L' ') ++i;
    unsigned points = 0;
    while (i < length) {
        WCHAR c = read_word(bytes + i * 2);
        if (c < L'0' || c > L'9') break;
        points = points * 10 + c - L'0';
        if (points > 144) return FALSE;
        ++i;
    }
    if (!points) return FALSE;
    font->lfHeight = -(LONG)((points * 96 + 36) / 72);
    font->lfWeight = FW_NORMAL;
    font->lfCharSet = DEFAULT_CHARSET;
    while (i < length) {
        WCHAR c = read_word(bytes + i * 2);
        if (c != L',' && c != L' ') return FALSE;
        if (c == L' ') { ++i; continue; }
        do { ++i; } while (i < length && read_word(bytes + i * 2) == L' ');
        size_t start = i;
        while (i < length && read_word(bytes + i * 2) != L',') ++i;
        WCHAR attribute[16];
        if (FAILED(copy_utf16(bytes + start * 2, i - start, attribute, ARRAYSIZE(attribute))))
            return FALSE;
        int n = lstrlenW(attribute);
        while (n && attribute[n - 1] == L' ') attribute[--n] = 0;
        if (!lstrcmpiW(attribute, L"bold")) font->lfWeight = FW_BOLD;
        else if (!lstrcmpiW(attribute, L"italic")) font->lfItalic = TRUE;
        else if (!lstrcmpiW(attribute, L"underline")) font->lfUnderline = TRUE;
        else if (!lstrcmpiW(attribute, L"strikeout")) font->lfStrikeOut = TRUE;
        else return FALSE;
    }
    return TRUE;
}

static HRESULT theme_font(const ThemeSession *view, ThemeHandle *h, int part, int state, int id,
                          LOGFONTW *out)
{
    MsProperty p;
    HRESULT r = property(view, h, part, state, id, &p);
    if (FAILED(r)) return r;
    if (p.type != TYPE_FONT) return WRONG_TYPE;
    LOGFONTW font = {0};
    if (p.data && p.size >= sizeof(font)) memcpy(&font, p.data, sizeof(font));
    else {
        const uint8_t *bytes;
        uint16_t length;
        if (!MsThemeStringResource(view->model, p.resource_id, &bytes, &length) ||
            !resource_font(bytes, length, &font)) return PROPERTY_MISSING;
    }
    font.lfFaceName[ARRAYSIZE(font.lfFaceName) - 1] = 0;
    font.lfHeight = scale_metric(font.lfHeight, h->dpi);
    font.lfWidth = scale_metric(font.lfWidth, h->dpi);
    *out = font;
    return S_OK;
}

UXAPI HRESULT WINAPI GetThemeFont(HTHEME token, HDC dc, int part, int state, int id, LOGFONTW *out)
{
    (void)dc;
    if (!out) return E_POINTER;
    const ThemeSession *view = ThemeSessionAcquire();
    HRESULT r = theme_font(view, find_handle(view, token), part, state, id, out);
    ThemeSessionRelease();
    return r;
}

UXAPI BOOL WINAPI IsThemePartDefined(HTHEME token, int part, int state)
{
    const ThemeSession *view = ThemeSessionAcquire();
    ThemeHandle *h = find_handle(view, token);
    BOOL r = h && MsThemePartDefined(view->model, h->cls, part, state);
    ThemeSessionRelease();
    return r;
}

UXAPI BOOL WINAPI IsThemeBackgroundPartiallyTransparent(HTHEME token, int part, int state)
{
    const ThemeSession *view = ThemeSessionAcquire();
    ThemeHandle *h = find_handle(view, token);
    BOOL r = h && MsThemeDrawIsTransparent(view->draw_cache, view->model, h->cls, h->dpi, part, state);
    ThemeSessionRelease();
    return r;
}

UXAPI HRESULT WINAPI DrawThemeBackgroundEx(HTHEME token, HDC dc, int part, int state,
                                           const RECT *bounds, const DTBGOPTS *options)
{
    if (!dc || !bounds || (options && options->dwSize != sizeof(*options))) return E_INVALIDARG;
    const ThemeSession *view = ThemeSessionAcquire();
    ThemeHandle *h = find_handle(view, token);
    HRESULT r = h ? MsThemeDrawBackground(view->draw_cache, view->model, h->cls, h->dpi,
                                          dc, part, state, bounds, options,
                                          !!(h->flags & OTD_FORCE_RECT_SIZING)) : E_HANDLE;
    ThemeSessionRelease();
    return r;
}

UXAPI HRESULT WINAPI DrawThemeBackground(HTHEME token, HDC dc, int part, int state,
                                         const RECT *bounds, const RECT *clip)
{
    DTBGOPTS options = {.dwSize = sizeof(options), .dwFlags = DTBG_CLIPRECT};
    if (clip) options.rcClip = *clip;
    return DrawThemeBackgroundEx(token, dc, part, state, bounds, clip ? &options : NULL);
}

UXAPI HRESULT WINAPI GetThemePartSize(HTHEME token, HDC dc, int part, int state,
                                      const RECT *bounds, THEMESIZE kind, SIZE *out)
{
    (void)dc;
    if (!out || kind < TS_MIN || kind > TS_DRAW) return E_INVALIDARG;
    const ThemeSession *view = ThemeSessionAcquire();
    ThemeHandle *h = find_handle(view, token);
    HRESULT r = h ? MsThemeDrawPartSize(view->draw_cache, view->model, h->cls, h->dpi,
                                        part, state, bounds, kind, out,
                                        !!(h->flags & OTD_FORCE_RECT_SIZING)) : E_HANDLE;
    ThemeSessionRelease();
    return r;
}

static LONG add_metric(LONG edge, int64_t delta)
{
    int64_t n = (int64_t)edge + delta;
    return n > INT32_MAX ? INT32_MAX : n < INT32_MIN ? INT32_MIN : (LONG)n;
}

static HRESULT content_rect(HTHEME token, HDC dc, int part, int state, const RECT *in,
                            RECT *out, int sign)
{
    if (!in || !out) return E_INVALIDARG;
    MARGINS m = {0};
    HRESULT r = GetThemeMargins(token, dc, part, state, PROP_CONTENTMARGINS, in, &m);
    if (r == PROPERTY_MISSING && IsThemePartDefined(token, part, 0)) r = S_OK;
    if (SUCCEEDED(r)) {
        RECT result = {
            add_metric(in->left, (int64_t)sign * m.cxLeftWidth),
            add_metric(in->top, (int64_t)sign * m.cyTopHeight),
            add_metric(in->right, -(int64_t)sign * m.cxRightWidth),
            add_metric(in->bottom, -(int64_t)sign * m.cyBottomHeight),
        };
        if (result.right < result.left) result.right = result.left;
        if (result.bottom < result.top) result.bottom = result.top;
        *out = result;
    }
    return r;
}

UXAPI HRESULT WINAPI GetThemeBackgroundContentRect(HTHEME h, HDC dc, int part, int state,
                                                   const RECT *in, RECT *out)
{
    return content_rect(h, dc, part, state, in, out, 1);
}

UXAPI HRESULT WINAPI GetThemeBackgroundExtent(HTHEME h, HDC dc, int part, int state,
                                              const RECT *in, RECT *out)
{
    return content_rect(h, dc, part, state, in, out, -1);
}

static HRESULT draw_text(HTHEME token, HDC dc, int part, int state, LPCWSTR text,
                         int count, DWORD flags, RECT *rect, const DTTOPTS *options,
                         TEXTMETRICW *metrics)
{
    const DWORD supported = DTT_TEXTCOLOR | DTT_FONTPROP | DTT_COLORPROP | DTT_STATEID |
                             DTT_CALCRECT | DTT_CALLBACK;
    if (!dc || (!metrics && (!rect || !text || count < -1))) return E_INVALIDARG;
    if (options && options->dwSize != sizeof(*options)) return E_INVALIDARG;
    DWORD opts = options ? options->dwFlags : 0;
    if (opts & ~supported) return E_NOTIMPL;
    if ((opts & DTT_CALLBACK) && !options->pfnDrawTextCallback) return E_INVALIDARG;
    if (opts & DTT_STATEID) state = options->iStateId;
    if (opts & DTT_CALCRECT) flags |= DT_CALCRECT;
    if (flags & DT_MODIFYSTRING) return E_NOTIMPL;

    const ThemeSession *view = ThemeSessionAcquire();
    ThemeHandle *h = find_handle(view, token);
    if (!h || part < 0 || state < 0) {
        ThemeSessionRelease();
        return h ? E_INVALIDARG : E_HANDLE;
    }
    LOGFONTW lf;
    int font_prop = (opts & DTT_FONTPROP) ? options->iFontPropId : PROP_FONT;
    HRESULT font_result = theme_font(view, h, part, state, font_prop, &lf);
    COLORREF fg = GetTextColor(dc);
    if (opts & DTT_TEXTCOLOR) fg = options->crText;
    else {
        int color_prop = (opts & DTT_COLORPROP) ? options->iColorPropId : PROP_TEXTCOLOR;
        MsProperty p;
        HRESULT color_result = inline_property(view, h, part, state, color_prop, TYPE_COLOR, 4, &p);
        if (SUCCEEDED(color_result)) fg = MsThemeReadU32(p.data);
        else if (opts & DTT_COLORPROP) {
            ThemeSessionRelease();
            return color_result;
        }
    }
    ThemeSessionRelease();
    if (FAILED(font_result) && (opts & DTT_FONTPROP)) return font_result;

    HFONT font = SUCCEEDED(font_result) ? CreateFontIndirectW(&lf) : NULL;
    HGDIOBJ old_font = font ? SelectObject(dc, font) : NULL;
    int old_mode = SetBkMode(dc, TRANSPARENT);
    COLORREF old_color = SetTextColor(dc, fg);
    HRESULT result = S_OK;
    if (metrics) {
        if (!GetTextMetricsW(dc, metrics)) result = E_FAIL;
    } else if (opts & DTT_CALLBACK) {
        if (!options->pfnDrawTextCallback(dc, (LPWSTR)text, count, rect, flags, options->lParam) && count && *text)
            result = E_FAIL;
    } else if (!DrawTextW(dc, text, count, rect, flags) && count && *text) result = E_FAIL;
    SetTextColor(dc, old_color);
    SetBkMode(dc, old_mode);
    if (old_font) SelectObject(dc, old_font);
    if (font) DeleteObject(font);
    return result;
}

UXAPI HRESULT WINAPI DrawThemeTextEx(HTHEME h, HDC dc, int part, int state, LPCWSTR text,
                                      int count, DWORD flags, RECT *rect, const DTTOPTS *options)
{
    return draw_text(h, dc, part, state, text, count, flags, rect, options, NULL);
}

UXAPI HRESULT WINAPI DrawThemeText(HTHEME h, HDC dc, int part, int state, LPCWSTR text,
                                    int count, DWORD flags, DWORD flags2, const RECT *rect)
{
    if (!rect) return E_INVALIDARG;
    if (flags2) return E_NOTIMPL;
    RECT copy = *rect;
    return DrawThemeTextEx(h, dc, part, state, text, count, flags, &copy, NULL);
}

UXAPI HRESULT WINAPI GetThemeTextExtent(HTHEME h, HDC dc, int part, int state, LPCWSTR text,
                                         int count, DWORD flags, const RECT *bounds, RECT *out)
{
    if (!out) return E_POINTER;
    RECT rect = bounds ? *bounds : (RECT){0};
    HRESULT result = DrawThemeTextEx(h, dc, part, state, text, count, flags | DT_CALCRECT, &rect, NULL);
    if (SUCCEEDED(result)) *out = rect;
    return result;
}

UXAPI HRESULT WINAPI GetThemeTextMetrics(HTHEME h, HDC dc, int part, int state, TEXTMETRICW *out)
{
    if (!out) return E_POINTER;
    return draw_text(h, dc, part, state, NULL, 0, 0, NULL, NULL, out);
}

static HRESULT copy_theme_name(LPCWSTR value, LPWSTR out, int capacity)
{
    if (!out) return S_OK;
    if (!value) return PROPERTY_MISSING;
    return copy_utf16((const uint8_t *)value, lstrlenW(value), out, capacity);
}

UXAPI HRESULT WINAPI GetCurrentThemeName(LPWSTR file, int filesz, LPWSTR color, int colorsz,
                                         LPWSTR size, int sizesz)
{
    if ((file && filesz <= 0) || (color && colorsz <= 0) || (size && sizesz <= 0))
        return E_INVALIDARG;
    const ThemeSession *view = ThemeSessionAcquire();
    HRESULT r = THEME_DISABLED;
    if (view->model) {
        r = copy_theme_name(view->path, file, filesz);
        if (SUCCEEDED(r)) r = copy_theme_name((LPCWSTR)MsThemeColorVariant(view->model), color, colorsz);
        if (SUCCEEDED(r)) r = copy_theme_name((LPCWSTR)MsThemeSizeVariant(view->model), size, sizesz);
    }
    ThemeSessionRelease();
    return r;
}
