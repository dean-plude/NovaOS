/*
 * uxtheme.dll — auxiliary APIs and buffered painting.
 *
 * Buffered painting is real: BeginBufferedPaint hands out a memory DC the
 * size of the target rectangle and EndBufferedPaint copies it to the
 * target, as programs that paint without flicker expect.  Buffered
 * animations never run (programs then paint the final state).
 */
#define UXAPI __declspec(dllexport)
#include <nova_uxtheme.h>
#define E_NOTIMPL_   ((HRESULT)0x80004001L)
#define E_HANDLE_    ((HRESULT)0x80070006L)
#define E_INVALIDARG_ ((HRESULT)0x80070057L)

#define PRF_CLIENT_ 4
#define OBJ_FONT_   6
#define DTPB_WINDOWDC_ 0x00000001u
#define DTPB_USECTLCOLORSTATIC_ 0x00000002u
#define DTPB_USEERASEBKGND_ 0x00000004u

/* Internal typed accessors resolve only the theme's global SysMetrics class. */
HRESULT UxthemeGetSysInt(HTHEME theme, int id, int *out);
HRESULT UxthemeGetSysBool(HTHEME theme, int id, BOOL *out);

UXAPI BOOL WINAPI IsCompositionActive(void) { return FALSE; }
UXAPI BOOL WINAPI IsThemeDialogTextureEnabled(HWND w) { (void)w; return FALSE; }

/* the theme's animation and timing function data (XAML's theme transitions
 * read their storyboards' timings and stagger here): with no theme there is
 * none, so the caller keeps its own defaults */
UXAPI HRESULT WINAPI GetThemeAnimationProperty(HTHEME t, int board, int target, int prop, void *v, DWORD n, DWORD *out)
{ (void)t; (void)board; (void)target; (void)prop; (void)v; (void)n; if (out) *out = 0; return E_HANDLE_; }
UXAPI HRESULT WINAPI GetThemeAnimationTransform(HTHEME t, int board, int target, DWORD i, void *v, DWORD n, DWORD *out)
{ (void)t; (void)board; (void)target; (void)i; (void)v; (void)n; if (out) *out = 0; return E_HANDLE_; }
UXAPI HRESULT WINAPI GetThemeTimingFunction(HTHEME t, int id, void *v, DWORD n, DWORD *out)
{ (void)t; (void)id; (void)v; (void)n; if (out) *out = 0; return E_HANDLE_; }

UXAPI HRESULT WINAPI SetWindowThemeAttribute(HWND w, int type, PVOID attr, DWORD n)
{ (void)w; (void)type; (void)attr; (void)n; return E_NOTIMPL_; }
UXAPI HRESULT WINAPI EnableThemeDialogTexture(HWND w, DWORD flags) { (void)w; (void)flags; return E_NOTIMPL_; }

UXAPI HRESULT WINAPI DrawThemeEdge(HTHEME t, HDC dc, int part, int state, const RECT *r, UINT edge, UINT flags, RECT *content)
{ (void)t; (void)part; (void)state; (void)content; return DrawEdge(dc, (RECT *)r, edge, flags) ? S_OK : E_HANDLE_; }
UXAPI HRESULT WINAPI DrawThemeIcon(HTHEME t, HDC dc, int part, int state, const RECT *r, HANDLE il, int i)
{
    typedef BOOL (WINAPI *ImageListGetIconSizeFn)(HANDLE, int *, int *);
    typedef BOOL (WINAPI *ImageListDrawFn)(HANDLE, int, HDC, int, int, UINT);
    if (!t || !dc || !r || !il || i < 0 || r->right < r->left || r->bottom < r->top)
        return E_INVALIDARG_;
    if (!IsThemePartDefined(t, part, state)) return E_HANDLE_;

    /* A HIMAGELIST is owned by COMCTL32. Resolve its exported drawing API at
     * runtime to avoid a static UXTheme <-> COMCTL32 import cycle. */
    HMODULE comctl = GetModuleHandleW(L"comctl32.dll");
    ImageListGetIconSizeFn get_size = comctl ? (void *)GetProcAddress(comctl, "ImageList_GetIconSize") : NULL;
    ImageListDrawFn draw = comctl ? (void *)GetProcAddress(comctl, "ImageList_Draw") : NULL;
    if (!get_size || !draw) return E_HANDLE_;
    int width = 0, height = 0;
    if (!get_size(il, &width, &height) || width <= 0 || height <= 0) return E_HANDLE_;

    int x = r->left + ((r->right - r->left) - width) / 2;
    int y = r->top + ((r->bottom - r->top) - height) / 2;
    int saved = SaveDC(dc);
    if (!saved) return E_HANDLE_;
    IntersectClipRect(dc, r->left, r->top, r->right, r->bottom);
    BOOL painted = draw(il, i, dc, x, y, 0x00000001u /* ILD_TRANSPARENT */);
    RestoreDC(dc, saved);
    return painted ? S_OK : E_HANDLE_;
}

/* Paint the corresponding parent area in child-DC coordinates. */
UXAPI HRESULT WINAPI DrawThemeParentBackgroundEx(HWND w, HDC dc, DWORD flags, const RECT *r)
{
    const DWORD valid = DTPB_WINDOWDC_ | DTPB_USECTLCOLORSTATIC_ | DTPB_USEERASEBKGND_;
    if (!w || !dc || (flags & ~valid)) return E_INVALIDARG_;
    HWND parent = GetParent(w);
    if (!parent) return S_FALSE;

    RECT area;
    if (r) area = *r;
    else if (!GetClientRect(w, &area)) return E_HANDLE_;
    if (area.right <= area.left || area.bottom <= area.top) return S_OK;

    RECT dc_area = area;
    POINT pt = { 0, 0 };
    if (flags & DTPB_WINDOWDC_) {
        RECT wr;
        POINT client_origin = { 0, 0 };
        if (!GetWindowRect(w, &wr)) return E_HANDLE_;
        MapWindowPoints(w, NULL, &client_origin, 1);
        dc_area.left += client_origin.x - wr.left;
        dc_area.right += client_origin.x - wr.left;
        dc_area.top += client_origin.y - wr.top;
        dc_area.bottom += client_origin.y - wr.top;
        pt.x = wr.left;
        pt.y = wr.top;
        MapWindowPoints(NULL, parent, &pt, 1);
    } else MapWindowPoints(w, parent, &pt, 1);

    int saved = SaveDC(dc);
    if (!saved) return E_HANDLE_;
    IntersectClipRect(dc, dc_area.left, dc_area.top, dc_area.right, dc_area.bottom);

    if (flags & DTPB_USECTLCOLORSTATIC_) {
        HBRUSH brush = (HBRUSH)SendMessageW(parent, WM_CTLCOLORSTATIC,
                                             (WPARAM)dc, (LPARAM)w);
        if (!brush) brush = GetSysColorBrush(COLOR_BTNFACE);
        FillRect(dc, &dc_area, brush);
    }

    POINT old;
    OffsetViewportOrgEx(dc, -pt.x, -pt.y, &old);
    LRESULT erased = 0;
    if (!(flags & (DTPB_USECTLCOLORSTATIC_ | DTPB_USEERASEBKGND_)))
        erased = SendMessageW(parent, WM_ERASEBKGND, (WPARAM)dc, 0);
    else if (flags & DTPB_USEERASEBKGND_)
        erased = SendMessageW(parent, WM_ERASEBKGND, (WPARAM)dc, 0);
    LRESULT printed = 0;
    if (!(flags & DTPB_USEERASEBKGND_) || !erased)
        printed = SendMessageW(parent, WM_PRINTCLIENT, (WPARAM)dc, PRF_CLIENT_);
    SetViewportOrgEx(dc, old.x, old.y, NULL);
    RestoreDC(dc, saved);
    if (flags == 0 && !printed) return S_FALSE;
    return S_OK;
}
UXAPI HRESULT WINAPI DrawThemeParentBackground(HWND w, HDC dc, const RECT *r)
{ return DrawThemeParentBackgroundEx(w, dc, 0, r); }

UXAPI HRESULT WINAPI GetThemeSysFont(HTHEME t, int id, LOGFONTW *lf)
{
    if (!lf) return E_INVALIDARG_;
    if (t && SUCCEEDED(GetThemeFont(t, NULL, 0, 0, id, lf))) return S_OK;
    if (!GetObjectW(GetStockObject(DEFAULT_GUI_FONT), sizeof(*lf), lf)) return E_HANDLE_;
    return S_OK;
}
UXAPI COLORREF WINAPI GetThemeSysColor(HTHEME t, int id) { (void)t; return GetSysColor(id); }
UXAPI HBRUSH WINAPI GetThemeSysColorBrush(HTHEME t, int id) { (void)t; return GetSysColorBrush(id); }
UXAPI int WINAPI GetThemeSysSize(HTHEME t, int id) { (void)t; return GetSystemMetrics(id); }
UXAPI BOOL WINAPI GetThemeSysBool(HTHEME t, int id)
{
    BOOL value = FALSE;
    return SUCCEEDED(UxthemeGetSysBool(t, id, &value)) ? value : FALSE;
}
UXAPI HRESULT WINAPI GetThemeSysInt(HTHEME t, int id, int *v)
{
    return UxthemeGetSysInt(t, id, v);
}
UXAPI HRESULT WINAPI GetThemeTransitionDuration(HTHEME t, int part, int from, int to, int prop, DWORD *ms)
{ (void)t; (void)part; (void)from; (void)to; (void)prop; if (ms) *ms = 0; return E_HANDLE_; }

/* -----------------------------------------------------------------------
 * Buffered painting
 * ----------------------------------------------------------------------- */
typedef struct {
    DWORD magic;
    HDC target, mem;
    HBITMAP bmp, old;
    RECT r;
} Buffered;
#define BP_MAGIC 0x42504E54

UXAPI HRESULT WINAPI BufferedPaintInit(void) { return S_OK; }
UXAPI HRESULT WINAPI BufferedPaintUnInit(void) { return S_OK; }

UXAPI HANDLE WINAPI BeginBufferedPaint(HDC target, const RECT *r, int format, void *params, HDC *out)
{
    (void)format; (void)params;
    if (out) *out = 0;
    if (!target || !r || r->right <= r->left || r->bottom <= r->top) return 0;
    Buffered *b = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*b));
    if (!b) return 0;
    b->magic = BP_MAGIC;
    b->target = target;
    b->r = *r;
    b->mem = CreateCompatibleDC(target);
    b->bmp = CreateCompatibleBitmap(target, r->right - r->left, r->bottom - r->top);
    if (!b->mem || !b->bmp) {
        if (b->mem) DeleteDC(b->mem);
        if (b->bmp) DeleteObject(b->bmp);
        HeapFree(GetProcessHeap(), 0, b);
        return 0;
    }
    b->old = SelectObject(b->mem, b->bmp);
    SetViewportOrgEx(b->mem, -r->left, -r->top, NULL);   /* the program draws in target coordinates */
    SelectObject(b->mem, GetCurrentObject(target, OBJ_FONT_));
    SetTextColor(b->mem, GetTextColor(target));
    SetBkColor(b->mem, GetBkColor(target));
    SetBkMode(b->mem, GetBkMode(target));
    if (out) *out = b->mem;
    return b;
}

static Buffered *buffered(HANDLE h) { Buffered *b = h; return b && b->magic == BP_MAGIC ? b : 0; }

UXAPI HRESULT WINAPI EndBufferedPaint(HANDLE h, BOOL update)
{
    Buffered *b = buffered(h);
    if (!b) return E_INVALIDARG_;
    SetViewportOrgEx(b->mem, 0, 0, NULL);
    if (update) BitBlt(b->target, b->r.left, b->r.top, b->r.right - b->r.left, b->r.bottom - b->r.top, b->mem, 0, 0, SRCCOPY);
    SelectObject(b->mem, b->old);
    DeleteObject(b->bmp);
    DeleteDC(b->mem);
    b->magic = 0;
    HeapFree(GetProcessHeap(), 0, b);
    return S_OK;
}

UXAPI HDC WINAPI GetBufferedPaintDC(HANDLE h) { Buffered *b = buffered(h); return b ? b->mem : 0; }
UXAPI HDC WINAPI GetBufferedPaintTargetDC(HANDLE h) { Buffered *b = buffered(h); return b ? b->target : 0; }
UXAPI HRESULT WINAPI GetBufferedPaintTargetRect(HANDLE h, RECT *r)
{ Buffered *b = buffered(h); if (!b || !r) return E_INVALIDARG_; *r = b->r; return S_OK; }
UXAPI HRESULT WINAPI GetBufferedPaintBits(HANDLE h, void **bits, int *row)
{ (void)h; if (bits) *bits = 0; if (row) *row = 0; return E_NOTIMPL_; }

/* Fill the buffer (or part of it) with @alpha: there is no alpha channel
 * in a compatible bitmap, so only clearing to black is meaningful */
UXAPI HRESULT WINAPI BufferedPaintClear(HANDLE h, const RECT *r)
{
    Buffered *b = buffered(h);
    if (!b) return E_INVALIDARG_;
    RECT c = r ? *r : b->r;
    FillRect(b->mem, &c, GetStockObject(BLACK_BRUSH));
    return S_OK;
}
UXAPI HRESULT WINAPI BufferedPaintSetAlpha(HANDLE h, const RECT *r, BYTE alpha)
{ (void)r; (void)alpha; return buffered(h) ? S_OK : E_INVALIDARG_; }

/* Animations: none run, so programs paint the end state directly */
UXAPI HANDLE WINAPI BeginBufferedAnimation(HWND w, HDC target, const RECT *r, int format, void *params,
                                            void *anim, HDC *from, HDC *to)
{
    (void)w; (void)target; (void)r; (void)format; (void)params; (void)anim;
    if (from) *from = 0;
    if (to) *to = 0;
    return 0;
}
UXAPI HRESULT WINAPI EndBufferedAnimation(HANDLE h, BOOL update) { (void)h; (void)update; return S_OK; }
UXAPI BOOL WINAPI BufferedPaintRenderAnimation(HWND w, HDC dc) { (void)w; (void)dc; return FALSE; }
UXAPI HRESULT WINAPI BufferedPaintStopAllAnimations(HWND w) { (void)w; return S_OK; }

/* Panning feedback (the window bouncing at a scroll limit under touch):
 * there is no touch input, so nothing moves */
UXAPI BOOL WINAPI BeginPanningFeedback(HWND h) { (void)h; return TRUE; }
UXAPI BOOL WINAPI UpdatePanningFeedback(HWND h, LONG x, LONG y, BOOL inertia) { (void)h; (void)x; (void)y; (void)inertia; return TRUE; }
UXAPI BOOL WINAPI EndPanningFeedback(HWND h, BOOL animate) { (void)h; (void)animate; return TRUE; }

/* The dark mode, exported by ordinal alone (as Windows 10 1809 and later
 * do; programs such as WinSCP and Notepad++ find them with GetProcAddress
 * by number): whether the user picked dark apps (Settings' "Choose your
 * app mode", HKCU\...\Themes\Personalize AppsUseLightTheme 0) or a dark
 * Windows (SystemUsesLightTheme 0).  NovaOS draws window frames and
 * menus light whatever a program allows, so only the program's own
 * drawing follows the answer. */
#define K_PERSONALIZE_ L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"

static int g_app_mode;                  /* PreferredAppMode: 0 default, 1 allow dark, 2 force dark, 3 force light */

static BOOL dark(LPCWSTR value)
{
    DWORD v = 1, n = sizeof(v);
    return RegGetValueW(HKEY_CURRENT_USER, K_PERSONALIZE_, value, RRF_RT_REG_DWORD, NULL, &v, &n) == ERROR_SUCCESS && !v;
}

UXAPI void WINAPI RefreshImmersiveColorPolicyState(void) { }
UXAPI BOOL WINAPI GetIsImmersiveColorUsingHighContrast(int mode) { (void)mode; return FALSE; }
UXAPI BOOL WINAPI ShouldAppsUseDarkMode(void) { return dark(L"AppsUseLightTheme"); }
UXAPI BOOL WINAPI ShouldSystemUseDarkMode(void) { return dark(L"SystemUsesLightTheme"); }
UXAPI BOOL WINAPI AllowDarkModeForWindow(HWND w, BOOL allow) { (void)allow; return IsWindow(w); }
UXAPI BOOL WINAPI IsDarkModeAllowedForWindow(HWND w) { (void)w; return FALSE; }
/* (Windows 10 1809 had AllowDarkModeForApp(BOOL) here, of the same shape) */
UXAPI int WINAPI SetPreferredAppMode(int mode)
{
    int old = g_app_mode;
    if (mode >= 0 && mode <= 3) g_app_mode = mode;
    return old;
}
UXAPI BOOL WINAPI IsDarkModeAllowedForApp(void) { return g_app_mode == 1 || g_app_mode == 2; }
UXAPI void WINAPI FlushMenuThemes(void) { }
