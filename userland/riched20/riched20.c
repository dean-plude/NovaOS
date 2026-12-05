/*
 * riched20.dll — the Rich Edit control (classes RichEdit20W and
 * RichEdit20A; msftedit.dll builds this file again for RICHEDIT50W).
 *
 * The window is a text host over the text services (CreateTextServices,
 * userland/textserv), as Windows' Rich Edit window is: the text, its
 * character and paragraph formats, RTF in and out, the selection, the
 * keyboard and the mouse are the text services'; this file gives them the
 * window (its client area, caret, capture, focus, timers, scroll bars and
 * device context), draws them in WM_PAINT, and passes their notifications
 * to the parent: EN_CHANGE and the edit control's other codes as
 * WM_COMMAND, EN_SELCHANGE, EN_MSGFILTER and EN_REQUESTRESIZE as
 * WM_NOTIFY.  Installers show their licence in one (Inno Setup, NSIS), as
 * do WordPad-like editors, chat windows and .NET's and Delphi's rich text
 * boxes.  Written from the Rich Edit and windowless Rich Edit
 * documentation.
 */
#include <windows.h>
#include <novatextserv.h>

#ifndef RICHEDIT_CLASS_W                          /* (msftedit.c defines RICHEDIT50W alone) */
#define RICHEDIT_CLASS_W L"RichEdit20W"
#define RICHEDIT_CLASS_A L"RichEdit20A"
#endif

void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);

HRESULT WINAPI CreateTextServices(IUnknown *outer, ITextHost *host, IUnknown **out);
HRESULT WINAPI ShutdownTextServices(IUnknown *services);

/* ---- the documentation's messages and values beyond the text services' -- */
#define EM_GETAUTOURLDETECT (WM_USER + 92)
#define EM_SETBKGNDCOLOR    (WM_USER + 67)
#define EM_REQUESTRESIZE    (WM_USER + 65)
#define EM_SETTARGETDEVICE  (WM_USER + 72)
#define EM_FORMATRANGE      (WM_USER + 57)
#define EM_SHOWSCROLLBAR    (WM_USER + 96)
#define EM_SETFONTSIZE      (WM_USER + 223)
#define EM_GETZOOM          (WM_USER + 224)
#define EM_SETZOOM          (WM_USER + 225)
#define ENM_UPDATE_         0x00000002
#define ENM_KEYEVENTS       0x00010000
#define ENM_MOUSEEVENTS     0x00020000
#define ENM_REQUESTRESIZE   0x00040000
#define EN_REQUESTRESIZE    0x0701
#ifndef ES_SAVESEL
#define ES_SAVESEL          0x00008000
#endif
#define ES_DISABLENOSCROLL_ 0x00002000
#define ES_NOOLEDRAGDROP_   0x00000008
#define ES_VERTICAL_        0x00400000
#ifndef EC_RIGHTMARGIN
#define EC_RIGHTMARGIN      0x0002
#endif
#ifndef EC_USEFONTINFO
#define EC_USEFONTINFO      0xffff
#endif

typedef struct { NMHDR nmhdr; UINT msg; WPARAM wParam; LPARAM lParam; } MSGFILTER_;
typedef struct { NMHDR nmhdr; RECT rc; } REQRESIZE_;
typedef struct { CHARRANGE chrg; LPWSTR lpstrText; } TEXTRANGEW_;

/* ---- per window ---------------------------------------------------------- */
typedef struct {
    ITextHost2 iface;
    HWND h;
    IUnknown *unk;                                /* the text services' own IUnknown */
    ITextServices2 *ts;
    BOOL ansi;                                    /* a RichEdit20A window: its text ranges are ANSI */
    DWORD style, exstyle;
    DWORD bars;                                   /* the scroll bars it was made with (WS_VSCROLL, WS_HSCROLL) */
    CHARFORMAT2W cf;                              /* the default character format (WM_SETFONT's font) */
    PARAFORMAT2 pf;
    HFONT font;
    COLORREF bk;                                  /* EM_SETBKGNDCOLOR's */
    BOOL bkset, inbars, destroyed;
    LONG urls;                                    /* EM_AUTOURLDETECT's */
    int lmargin, rmargin;                         /* EM_SETMARGINS' (pixels) */
    SCROLLINFO last[2];                           /* the scroll bars as last set */
} Rich;

static const WCHAR PROP[] = L"NovaRichEdit";
static Rich *rich(HWND h) { return (Rich *)GetPropW(h, PROP); }
#define R(me) ((Rich *)(me))

static void *xalloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
static void xfree(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

static LRESULT tsend(Rich *r, UINT m, WPARAM wp, LPARAM lp, HRESULT *hr)
{
    LRESULT res = 0;
    HRESULT x = r->ts ? r->ts->lpVtbl->TxSendMessage(r->ts, m, wp, lp, &res) : S_FALSE;
    if (hr) *hr = x;
    return res;
}

static DWORD event_mask(Rich *r) { return (DWORD)tsend(r, EM_GETEVENTMASK, 0, 0, 0); }

static void command(Rich *r, WORD code)
{
    HWND parent = GetParent(r->h);
    if (parent) SendMessageW(parent, WM_COMMAND, MAKEWPARAM((WORD)GetWindowLongPtrW(r->h, GWLP_ID), code), (LPARAM)r->h);
}

static LRESULT notify(Rich *r, NMHDR *nm, UINT code)
{
    HWND parent = GetParent(r->h);
    nm->hwndFrom = r->h;
    nm->idFrom = (UINT_PTR)GetWindowLongPtrW(r->h, GWLP_ID);
    nm->code = code;
    return parent ? SendMessageW(parent, WM_NOTIFY, nm->idFrom, (LPARAM)nm) : 0;
}

/* the text services' property bits, from the window's style */
static DWORD bits_of(Rich *r)
{
    DWORD s = r->style, b = TXTBIT_RICHTEXT | TXTBIT_ALLOWBEEP;
    if (s & ES_MULTILINE) b |= TXTBIT_MULTILINE;
    if (s & ES_READONLY) b |= TXTBIT_READONLY;
    if (s & ES_PASSWORD) b |= TXTBIT_USEPASSWORD;
    if (!(s & ES_NOHIDESEL)) b |= TXTBIT_HIDESELECTION;
    if (s & ES_SAVESEL) b |= TXTBIT_SAVESELECTION;
    if (s & ES_VERTICAL_) b |= TXTBIT_VERTICAL;
    if (s & ES_NOOLEDRAGDROP_) b |= TXTBIT_DISABLEDRAG;
    if (!(s & (ES_AUTOHSCROLL | WS_HSCROLL))) b |= TXTBIT_WORDWRAP;   /* (no horizontal scrolling: the lines wrap) */
    return b;
}

/* the scroll bars: where the text services' view is (a bar shows only
 * while the text needs it, unless ES_DISABLENOSCROLL) */
static void sync_bars(Rich *r)
{
    int pass, i;
    if (r->inbars || !r->ts || r->destroyed) return;
    r->inbars = TRUE;
    for (pass = 0; pass < 3; pass++) {           /* (a bar shown or hidden changes the width, and the text's height) */
        BOOL changed = FALSE;
        for (i = 0; i < 2; i++) {
            int bar = i ? SB_HORZ : SB_VERT;
            LONG mn = 0, mx = 0, pos = 0, page = 0;
            BOOL en = FALSE;
            SCROLLINFO si;
            if (!(r->bars & (i ? WS_HSCROLL : WS_VSCROLL))) continue;
            if (i) r->ts->lpVtbl->TxGetHScroll(r->ts, &mn, &mx, &pos, &page, &en);
            else r->ts->lpVtbl->TxGetVScroll(r->ts, &mn, &mx, &pos, &page, &en);
            memset(&si, 0, sizeof(si));
            si.cbSize = sizeof(si);
            si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | ((r->style & ES_DISABLENOSCROLL_) ? SIF_DISABLENOSCROLL : 0);
            si.nMin = mn;
            si.nMax = mx > mn ? mx - 1 : mn;
            si.nPage = (UINT)(page > 0 ? page : 0);
            si.nPos = pos;
            if (r->last[i].cbSize && r->last[i].nMax == si.nMax && r->last[i].nPage == si.nPage && r->last[i].nPos == si.nPos) continue;
            r->last[i] = si;
            SetScrollInfo(r->h, bar, &si, TRUE);
            changed = TRUE;
        }
        if (!changed) break;
    }
    r->inbars = FALSE;
}

/* ---- ITextHost --------------------------------------------------------- */
static HRESULT STDMETHODCALLTYPE h_qi(ITextHost2 *me, REFIID iid, void **out)
{
    static const IID host = NOVA_IID_ITextHost, host2 = NOVA_IID_ITextHost2;
    if (!out) return E_POINTER;
    if (!memcmp(iid, &IID_IUnknown, sizeof(IID)) || !memcmp(iid, &host, sizeof(IID)) || !memcmp(iid, &host2, sizeof(IID))) {
        *out = me;
        return S_OK;
    }
    *out = 0;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE h_addref(ITextHost2 *me) { (void)me; return 1; }   /* (the window owns it) */
static ULONG STDMETHODCALLTYPE h_release(ITextHost2 *me) { (void)me; return 1; }
static HDC TXAPI h_getdc(ITextHost2 *me) { return GetDC(R(me)->h); }
static INT TXAPI h_releasedc(ITextHost2 *me, HDC dc) { return ReleaseDC(R(me)->h, dc); }
static BOOL TXAPI h_showbar(ITextHost2 *me, INT bar, BOOL show) { return ShowScrollBar(R(me)->h, bar, show); }
static BOOL TXAPI h_enablebar(ITextHost2 *me, INT flags, INT arrows) { return EnableScrollBar(R(me)->h, flags, arrows); }
static BOOL TXAPI h_setrange(ITextHost2 *me, INT bar, LONG mn, INT mx, BOOL redraw) { return SetScrollRange(R(me)->h, bar, mn, mx, redraw); }
static BOOL TXAPI h_setpos(ITextHost2 *me, INT bar, INT pos, BOOL redraw) { SetScrollPos(R(me)->h, bar, pos, redraw); return TRUE; }
static void TXAPI h_invalidate(ITextHost2 *me, LPCRECT rc, BOOL mode) { InvalidateRect(R(me)->h, rc, mode); }
static void TXAPI h_viewchange(ITextHost2 *me, BOOL update)
{
    Rich *r = R(me);
    (void)update;
    if (r->destroyed) return;
    sync_bars(r);
    if (event_mask(r) & ENM_UPDATE_) command(r, EN_UPDATE);
}
static BOOL TXAPI h_createcaret(ITextHost2 *me, HBITMAP bmp, INT w, INT h) { return CreateCaret(R(me)->h, bmp, w, h); }
static BOOL TXAPI h_showcaret(ITextHost2 *me, BOOL show) { return show ? ShowCaret(R(me)->h) : HideCaret(R(me)->h); }
static BOOL TXAPI h_setcaretpos(ITextHost2 *me, INT x, INT y) { return SetCaretPos(x, y); }
static BOOL TXAPI h_settimer(ITextHost2 *me, UINT id, UINT ms) { return SetTimer(R(me)->h, id, ms, 0) != 0; }
static void TXAPI h_killtimer(ITextHost2 *me, UINT id) { KillTimer(R(me)->h, id); }
static void TXAPI h_scrollex(ITextHost2 *me, INT dx, INT dy, LPCRECT scroll, LPCRECT clip, HRGN rgn, LPRECT upd, UINT flags)
{
    ScrollWindowEx(R(me)->h, dx, dy, scroll, clip, rgn, upd, flags);
}
static void TXAPI h_setcapture(ITextHost2 *me, BOOL on) { if (on) SetCapture(R(me)->h); else if (GetCapture() == R(me)->h) ReleaseCapture(); }
static void TXAPI h_setfocus(ITextHost2 *me) { SetFocus(R(me)->h); }
static void TXAPI h_setcursor(ITextHost2 *me, HCURSOR c, BOOL text) { (void)me; (void)text; SetCursor(c); }
static BOOL TXAPI h_s2c(ITextHost2 *me, LPPOINT pt) { return ScreenToClient(R(me)->h, pt); }
static BOOL TXAPI h_c2s(ITextHost2 *me, LPPOINT pt) { return ClientToScreen(R(me)->h, pt); }
static HRESULT TXAPI h_activate(ITextHost2 *me, LONG *old) { (void)me; if (old) *old = 0; return S_OK; }
static HRESULT TXAPI h_deactivate(ITextHost2 *me, LONG state) { (void)me; (void)state; return S_OK; }
static HRESULT TXAPI h_clientrect(ITextHost2 *me, LPRECT rc) { return GetClientRect(R(me)->h, rc) ? S_OK : E_FAIL; }
static HRESULT TXAPI h_inset(ITextHost2 *me, LPRECT rc)   /* (HIMETRIC: EM_SETMARGINS' margins) */
{
    Rich *r = R(me);
    if (!rc) return E_INVALIDARG;
    SetRect(rc, r->lmargin * 2540 / 96, 0, r->rmargin * 2540 / 96, 0);
    return S_OK;
}
static HRESULT TXAPI h_charformat(ITextHost2 *me, const CHARFORMATW **cf) { *cf = &R(me)->cf.cf; return S_OK; }
static HRESULT TXAPI h_paraformat(ITextHost2 *me, const PARAFORMAT **pf) { *pf = &R(me)->pf.pf; return S_OK; }
static COLORREF TXAPI h_syscolor(ITextHost2 *me, int i)
{
    Rich *r = R(me);
    BOOL enabled = IsWindowEnabled(r->h);
    if (i == COLOR_WINDOW) return r->bkset ? r->bk : GetSysColor(enabled ? COLOR_WINDOW : COLOR_3DFACE);
    if (i == COLOR_WINDOWTEXT && !enabled) return GetSysColor(COLOR_GRAYTEXT);
    return GetSysColor(i);
}
static HRESULT TXAPI h_backstyle(ITextHost2 *me, TXTBACKSTYLE *s)
{
    *s = (R(me)->exstyle & WS_EX_TRANSPARENT) ? TXTBACK_TRANSPARENT : TXTBACK_OPAQUE;
    return S_OK;
}
static HRESULT TXAPI h_maxlen(ITextHost2 *me, DWORD *n) { (void)me; *n = 0; return S_OK; }   /* (the text services' own: 32,767) */
static HRESULT TXAPI h_scrollbars(ITextHost2 *me, DWORD *b)
{
    *b = R(me)->style & (WS_VSCROLL | WS_HSCROLL | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_DISABLENOSCROLL_);
    return S_OK;
}
static HRESULT TXAPI h_password(ITextHost2 *me, WCHAR *c) { (void)me; *c = L'*'; return S_OK; }
static HRESULT TXAPI h_accelpos(ITextHost2 *me, LONG *cp) { (void)me; if (cp) *cp = -1; return S_OK; }
static HRESULT TXAPI h_extent(ITextHost2 *me, LPSIZEL e) { (void)me; (void)e; return E_NOTIMPL; }
static HRESULT TXAPI h_cfchange(ITextHost2 *me, const CHARFORMATW *cf) { (void)me; (void)cf; return S_OK; }
static HRESULT TXAPI h_pfchange(ITextHost2 *me, const PARAFORMAT *pf) { (void)me; (void)pf; return S_OK; }
static HRESULT TXAPI h_bits(ITextHost2 *me, DWORD mask, DWORD *bits) { *bits = bits_of(R(me)) & mask; return S_OK; }
static HRESULT TXAPI h_notify(ITextHost2 *me, DWORD code, void *data)
{
    Rich *r = R(me);
    if (r->destroyed) return S_OK;
    switch (code) {                               /* (the edit control's codes go as WM_COMMAND) */
    case EN_CHANGE: case EN_UPDATE: case EN_MAXTEXT: case EN_HSCROLL: case EN_VSCROLL:
    case EN_SETFOCUS: case EN_KILLFOCUS: case EN_ERRSPACE:
        command(r, (WORD)code);
        return S_OK;
    }
    if (!data) return S_OK;
    return notify(r, (NMHDR *)data, code) ? S_FALSE : S_OK;
}
static HIMC_ TXAPI h_immget(ITextHost2 *me) { (void)me; return 0; }
static void TXAPI h_immrelease(ITextHost2 *me, HIMC_ c) { (void)me; (void)c; }
static HRESULT TXAPI h_selbar(ITextHost2 *me, LONG *w) { (void)me; *w = 0; return S_OK; }
static BOOL TXAPI h_dblpending(ITextHost2 *me) { (void)me; return FALSE; }
static HRESULT TXAPI h_window(ITextHost2 *me, HWND *w) { *w = R(me)->h; return S_OK; }
static HRESULT TXAPI h_foreground(ITextHost2 *me) { SetForegroundWindow(R(me)->h); return S_OK; }
static HPALETTE TXAPI h_palette(ITextHost2 *me) { (void)me; return 0; }
static HRESULT TXAPI h_eastasian(ITextHost2 *me, LONG *f) { (void)me; if (f) *f = 0; return S_OK; }
static HCURSOR TXAPI h_setcursor2(ITextHost2 *me, HCURSOR c, BOOL text) { (void)me; (void)text; return SetCursor(c); }
static void TXAPI h_freenotify(ITextHost2 *me) { (void)me; }
static HRESULT TXAPI h_editstyle(ITextHost2 *me, DWORD item, DWORD *data) { (void)me; (void)item; if (data) *data = 0; return S_OK; }
static HRESULT TXAPI h_styles(ITextHost2 *me, DWORD *s, DWORD *x)
{
    if (s) *s = (DWORD)GetWindowLongW(R(me)->h, GWL_STYLE);
    if (x) *x = (DWORD)GetWindowLongW(R(me)->h, GWL_EXSTYLE);
    return S_OK;
}
static HRESULT TXAPI h_dropcaret(ITextHost2 *me, BOOL show, HDC dc, LPCRECT rc) { (void)me; (void)show; (void)dc; (void)rc; return S_OK; }
static HRESULT TXAPI h_destroycaret(ITextHost2 *me) { (void)me; DestroyCaret(); return S_OK; }
static HRESULT TXAPI h_horzextent(ITextHost2 *me, LONG *e) { (void)me; if (e) *e = 0; return S_OK; }

static const ITextHost2Vtbl host_vtbl = {
    h_qi, h_addref, h_release,
    h_getdc, h_releasedc, h_showbar, h_enablebar, h_setrange, h_setpos, h_invalidate, h_viewchange,
    h_createcaret, h_showcaret, h_setcaretpos, h_settimer, h_killtimer, h_scrollex, h_setcapture, h_setfocus,
    h_setcursor, h_s2c, h_c2s, h_activate, h_deactivate, h_clientrect, h_inset, h_charformat, h_paraformat,
    h_syscolor, h_backstyle, h_maxlen, h_scrollbars, h_password, h_accelpos, h_extent, h_cfchange, h_pfchange,
    h_bits, h_notify, h_immget, h_immrelease, h_selbar,
    h_dblpending, h_window, h_foreground, h_palette, h_eastasian, h_setcursor2, h_freenotify, h_editstyle,
    h_styles, h_dropcaret, h_destroycaret, h_horzextent,
};

/* ---- the default format ------------------------------------------------ */
/* the font as a character format: its face, size (twips), weight and effects */
static void font_format(Rich *r, HFONT f)
{
    LOGFONTW lf;
    HDC dc;
    int dpi = 96;
    CHARFORMAT2W *cf = &r->cf;
    memset(cf, 0, sizeof(*cf));
    cf->cf.cbSize = sizeof(*cf);
    cf->cf.dwMask = CFM_BOLD | CFM_ITALIC | CFM_UNDERLINE | CFM_STRIKEOUT | CFM_SIZE | CFM_COLOR | CFM_FACE | CFM_OFFSET;
    cf->cf.dwEffects = CFE_AUTOCOLOR;
    cf->cf.yHeight = 180;                         /* (no font: Segoe UI, 9 points) */
    memcpy(cf->cf.szFaceName, L"Segoe UI", 9 * sizeof(WCHAR));
    if (!f || GetObjectW(f, sizeof(lf), &lf) != sizeof(lf)) return;
    if ((dc = GetDC(0))) { dpi = GetDeviceCaps(dc, LOGPIXELSY); ReleaseDC(0, dc); }
    if (dpi <= 0) dpi = 96;
    if (lf.lfHeight) {
        LONG px = lf.lfHeight < 0 ? -lf.lfHeight : lf.lfHeight * 4 / 5;   /* (a cell height: about the character's) */
        cf->cf.yHeight = (px * 1440 + dpi / 2) / dpi;
    }
    if (lf.lfWeight >= 600) cf->cf.dwEffects |= CFE_BOLD;
    if (lf.lfItalic) cf->cf.dwEffects |= CFE_ITALIC;
    if (lf.lfUnderline) cf->cf.dwEffects |= CFE_UNDERLINE;
    if (lf.lfStrikeOut) cf->cf.dwEffects |= CFE_STRIKEOUT;
    cf->cf.bCharSet = lf.lfCharSet;
    cf->cf.bPitchAndFamily = lf.lfPitchAndFamily;
    if (lf.lfFaceName[0]) memcpy(cf->cf.szFaceName, lf.lfFaceName, sizeof(cf->cf.szFaceName));
    cf->cf.szFaceName[31] = 0;
    cf->wWeight = (WORD)(lf.lfWeight ? lf.lfWeight : FW_NORMAL);
}

static void para_format(Rich *r)
{
    PARAFORMAT2 *pf = &r->pf;
    memset(pf, 0, sizeof(*pf));
    pf->pf.cbSize = sizeof(*pf);
    pf->pf.dwMask = PFM_ALIGNMENT | PFM_STARTINDENT | PFM_RIGHTINDENT | PFM_OFFSET | PFM_TABSTOPS;
    pf->pf.wAlignment = (r->style & ES_CENTER) ? PFA_CENTER : (r->style & ES_RIGHT) ? PFA_RIGHT : PFA_LEFT;
}

/* ---- text in ANSI windows ------------------------------------------------ */
/* EM_GETTEXTRANGE in a RichEdit20A window: the text in the ANSI code page */
static LRESULT text_range(Rich *r, CHARRANGE cr, void *out)
{
    LONG n = (LONG)tsend(r, WM_GETTEXTLENGTH, 0, 0, 0) + 1, got;
    WCHAR *w;
    TEXTRANGEW_ tr;
    if (!out) return 0;
    if (!r->ansi) {
        tr.chrg = cr;
        tr.lpstrText = (LPWSTR)out;
        return tsend(r, EM_GETTEXTRANGE, 0, (LPARAM)&tr, 0);
    }
    if (!(w = xalloc((SIZE_T)n * sizeof(WCHAR)))) return 0;
    tr.chrg = cr;
    tr.lpstrText = w;
    got = (LONG)tsend(r, EM_GETTEXTRANGE, 0, (LPARAM)&tr, 0);
    got = got > 0 ? WideCharToMultiByte(CP_ACP, 0, w, got, (char *)out, got * 2, 0, 0) : 0;
    ((char *)out)[got > 0 ? got : 0] = 0;
    xfree(w);
    return got > 0 ? got : 0;
}

/* EM_GETLINE: line @line's text, without a terminating zero, into a buffer
 * whose first WORD holds its size in characters */
static LRESULT get_line(Rich *r, LONG line, void *buf)
{
    LONG cp, len, max, n;
    WCHAR *w;
    TEXTRANGEW_ tr;
    if (!buf) return 0;
    max = *(WORD *)buf;
    cp = (LONG)tsend(r, EM_LINEINDEX, (WPARAM)line, 0, 0);
    if (cp < 0 || !max) return 0;
    len = (LONG)tsend(r, EM_LINELENGTH, (WPARAM)cp, 0, 0);
    if (!(w = xalloc((SIZE_T)(len + 2) * sizeof(WCHAR)))) return 0;
    tr.chrg.cpMin = cp;
    tr.chrg.cpMax = cp + len + 1;                 /* (the line's end too, as Rich Edit gives it) */
    tr.lpstrText = w;
    n = (LONG)tsend(r, EM_GETTEXTRANGE, 0, (LPARAM)&tr, 0);
    if (n > 0 && w[n - 1] != L'\r') n = n > len ? len : n;
    if (n > max) n = max;                         /* (UTF-16: user32 hands an ANSI caller its text converted) */
    if (n > 0) memcpy(buf, w, (SIZE_T)n * sizeof(WCHAR));
    xfree(w);
    return n > 0 ? n : 0;
}

/* ---- the window ---------------------------------------------------------- */
static void paint(Rich *r, HDC dc, const RECT *upd)
{
    RECT rc;
    RECTL b;
    RECT u;
    GetClientRect(r->h, &rc);
    b.left = rc.left; b.top = rc.top; b.right = rc.right; b.bottom = rc.bottom;
    u = upd ? *upd : rc;
    r->ts->lpVtbl->TxDraw(r->ts, DVASPECT_CONTENT, 0, 0, 0, dc, 0, &b, 0, &u, 0, 0, TXTVIEW_ACTIVE);
}

/* EN_MSGFILTER: the parent sees a key or mouse message first (ENM_KEYEVENTS,
 * ENM_MOUSEEVENTS) and may keep it from the control */
static BOOL filtered(Rich *r, UINT m, WPARAM *wp, LPARAM *lp)
{
    DWORD mask = event_mask(r), want;
    MSGFILTER_ mf;
    if (m >= WM_KEYFIRST && m <= WM_KEYLAST) want = ENM_KEYEVENTS;
    else if ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || m == WM_MOUSEWHEEL) want = ENM_MOUSEEVENTS;
    else return FALSE;
    if (!(mask & want)) return FALSE;
    memset(&mf, 0, sizeof(mf));
    mf.msg = m;
    mf.wParam = *wp;
    mf.lParam = *lp;
    if (notify(r, &mf.nmhdr, EN_MSGFILTER)) return TRUE;
    *wp = mf.wParam;                              /* (the parent may change it) */
    *lp = mf.lParam;
    return FALSE;
}

static LRESULT CALLBACK RichProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    Rich *r = rich(h);
    HRESULT hr;
    LRESULT res;
    if (!r || !r->ts) {
        if (m != WM_NCCREATE) return DefWindowProcW(h, m, wp, lp);
        {
            CREATESTRUCTW *cs = (CREATESTRUCTW *)lp;
            static const IID iid_ts2 = NOVA_IID_ITextServices2;
            if (!(r = xalloc(sizeof(Rich)))) return FALSE;
            r->iface.lpVtbl = &host_vtbl;
            r->h = h;
            r->style = (DWORD)cs->style;
            r->exstyle = (DWORD)cs->dwExStyle;
            r->bars = r->style & (WS_VSCROLL | WS_HSCROLL);
#ifdef RICHEDIT_CLASS_A
            {
                WCHAR cls[32];
                GetClassNameW(h, cls, 32);
                r->ansi = !lstrcmpiW(cls, RICHEDIT_CLASS_A);
            }
#endif
            font_format(r, 0);
            para_format(r);
            SetPropW(h, PROP, r);
            if (CreateTextServices(0, (ITextHost *)&r->iface, &r->unk) != S_OK || !r->unk
                || r->unk->lpVtbl->QueryInterface(r->unk, &iid_ts2, (void **)&r->ts) != S_OK || !r->ts) {
                if (r->unk) r->unk->lpVtbl->Release(r->unk);
                RemovePropW(h, PROP);
                xfree(r);
                return FALSE;
            }
            return DefWindowProcW(h, m, wp, lp);
        }
    }
    switch (m) {
    case WM_CREATE: {                             /* (the text it was made with may be RTF) */
        CREATESTRUCTW *cs = (CREATESTRUCTW *)lp;
        RECT rc;
        GetClientRect(h, &rc);
        r->ts->lpVtbl->OnTxInPlaceActivate(r->ts, &rc);
        if (cs->lpszName && !IS_INTRESOURCE(cs->lpszName) && cs->lpszName[0]) tsend(r, WM_SETTEXT, 0, (LPARAM)cs->lpszName, 0);
        tsend(r, EM_SETMODIFY, FALSE, 0, 0);
        sync_bars(r);
        return 0;
    }
    case WM_NCDESTROY: {
        IUnknown *unk = r->unk;
        r->destroyed = TRUE;
        RemovePropW(h, PROP);
        if (unk) {
            ShutdownTextServices(unk);
            r->ts->lpVtbl->Release(r->ts);
            unk->lpVtbl->Release(unk);
        }
        xfree(r);
        return DefWindowProcW(h, m, wp, lp);
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:                                /* (a DC in wParam is painted into, as VCL's double buffering hands one) */
        if (!wp) {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            if (dc) paint(r, dc, &ps.rcPaint);
            EndPaint(h, &ps);
            return 0;
        }
        paint(r, (HDC)wp, 0);
        return 0;
    case WM_PRINTCLIENT: paint(r, (HDC)wp, 0); return 0;
    case WM_SIZE:
        r->ts->lpVtbl->OnTxPropertyBitsChange(r->ts, TXTBIT_CLIENTRECTCHANGE, 0);
        sync_bars(r);
        return 0;
    case WM_SETFOCUS:
        tsend(r, m, wp, lp, 0);
        command(r, EN_SETFOCUS);
        return 0;
    case WM_KILLFOCUS:
        tsend(r, m, wp, lp, 0);
        DestroyCaret();
        command(r, EN_KILLFOCUS);
        return 0;
    case WM_ENABLE: InvalidateRect(h, 0, TRUE); return 0;
    case WM_SETCURSOR:
        if ((HWND)wp == h && LOWORD(lp) == HTCLIENT) {
            POINT pt;
            RECT rc;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            GetClientRect(h, &rc);
            r->ts->lpVtbl->OnTxSetCursor(r->ts, DVASPECT_CONTENT, 0, 0, 0, 0, 0, &rc, pt.x, pt.y);
            return TRUE;
        }
        return DefWindowProcW(h, m, wp, lp);
    case WM_GETDLGCODE: {                         /* (as the edit control's) */
        LRESULT c = DLGC_WANTCHARS | DLGC_WANTARROWS;
        MSG *msg = (MSG *)lp;
        if (!(r->style & ES_SAVESEL)) c |= DLGC_HASSETSEL;
        if (r->style & ES_MULTILINE) c |= DLGC_WANTALLKEYS;
        if (msg && msg->message == WM_KEYDOWN && (r->style & ES_MULTILINE)
            && ((msg->wParam == VK_RETURN && !(r->style & ES_WANTRETURN)) || msg->wParam == VK_ESCAPE || msg->wParam == VK_TAB))
            c &= ~DLGC_WANTALLKEYS;
        return c;
    }
    case WM_KEYDOWN: case WM_KEYUP: case WM_CHAR: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK: case WM_MOUSEMOVE: case WM_RBUTTONDOWN:
    case WM_RBUTTONUP: case WM_MOUSEWHEEL:
        if (filtered(r, m, &wp, &lp)) return 0;
        if (m == WM_CHAR && wp == VK_TAB && !(r->style & ES_MULTILINE)) return DefWindowProcW(h, m, wp, lp);
        res = tsend(r, m, wp, lp, &hr);
        if (hr == S_FALSE) return DefWindowProcW(h, m, wp, lp);   /* (the wheel's left to the parent, a right click's menu to WM_CONTEXTMENU) */
        return res;
    case WM_TIMER: tsend(r, m, wp, lp, 0); return 0;
    case WM_VSCROLL: case WM_HSCROLL:             /* (a thumb's position is 16 bits in wParam: the bar's own is read) */
        if (!lp && (LOWORD(wp) == SB_THUMBTRACK || LOWORD(wp) == SB_THUMBPOSITION)) {
            SCROLLINFO si;
            POINT pt = { 0, 0 };
            memset(&si, 0, sizeof(si));
            si.cbSize = sizeof(si);
            si.fMask = SIF_TRACKPOS | SIF_POS;
            GetScrollInfo(h, m == WM_VSCROLL ? SB_VERT : SB_HORZ, &si);
            tsend(r, EM_GETSCROLLPOS, 0, (LPARAM)&pt, 0);
            if (m == WM_VSCROLL) pt.y = LOWORD(wp) == SB_THUMBTRACK ? si.nTrackPos : si.nPos;
            else pt.x = LOWORD(wp) == SB_THUMBTRACK ? si.nTrackPos : si.nPos;
            if (LOWORD(wp) == SB_THUMBPOSITION && si.nTrackPos) { if (m == WM_VSCROLL) pt.y = si.nTrackPos; else pt.x = si.nTrackPos; }
            tsend(r, EM_SETSCROLLPOS, 0, (LPARAM)&pt, 0);
            return 0;
        }
        tsend(r, m, wp, lp, 0);
        return 0;
    case WM_SETFONT:
        r->font = (HFONT)wp;
        font_format(r, r->font);
        r->ts->lpVtbl->OnTxPropertyBitsChange(r->ts, TXTBIT_CHARFORMATCHANGE, TXTBIT_CHARFORMATCHANGE);
        if (LOWORD(lp)) InvalidateRect(h, 0, TRUE);
        return 0;
    case WM_GETFONT: return (LRESULT)r->font;
    case WM_STYLECHANGED:
        if (wp == (WPARAM)GWL_STYLE) {
            r->style = ((STYLESTRUCT *)lp)->styleNew;
            r->ts->lpVtbl->OnTxPropertyBitsChange(r->ts, 0xffffffff & ~(TXTBIT_CHARFORMATCHANGE | TXTBIT_PARAFORMATCHANGE), bits_of(r));
        } else if (wp == (WPARAM)GWL_EXSTYLE) {
            r->exstyle = ((STYLESTRUCT *)lp)->styleNew;
            InvalidateRect(h, 0, TRUE);
        }
        return 0;
    case EM_SETREADONLY: {                        /* (the style says so too, as the edit control's) */
        DWORD s = (DWORD)GetWindowLongW(h, GWL_STYLE);
        s = wp ? s | ES_READONLY : s & ~(DWORD)ES_READONLY;
        r->style = wp ? r->style | ES_READONLY : r->style & ~(DWORD)ES_READONLY;
        SetWindowLongW(h, GWL_STYLE, (LONG)s);
        tsend(r, m, wp, lp, 0);
        return TRUE;
    }
    case EM_GETTEXTRANGE: {
        TEXTRANGEW_ *tr = (TEXTRANGEW_ *)lp;
        return tr ? text_range(r, tr->chrg, tr->lpstrText) : 0;
    }
    case EM_GETSELTEXT: {
        CHARRANGE cr = { 0, 0 };
        tsend(r, EM_EXGETSEL, 0, (LPARAM)&cr, 0);
        return text_range(r, cr, (void *)lp);
    }
    case EM_GETLINE: return get_line(r, (LONG)wp, (void *)lp);
    case EM_SETBKGNDCOLOR: {
        COLORREF old = r->bkset ? r->bk : GetSysColor(COLOR_WINDOW);
        r->bkset = !wp;
        r->bk = (COLORREF)lp;
        InvalidateRect(h, 0, TRUE);
        return old;
    }
    case EM_AUTOURLDETECT: r->urls = (LONG)wp; tsend(r, m, wp, lp, 0); return 0;
    case EM_GETAUTOURLDETECT: return r->urls;
    case EM_SETMARGINS: {
        int lm = LOWORD(lp), rm = HIWORD(lp);
        if (wp & EC_LEFTMARGIN) r->lmargin = lm == EC_USEFONTINFO ? 1 : lm;
        if (wp & EC_RIGHTMARGIN) r->rmargin = rm == EC_USEFONTINFO ? 1 : rm;
        r->ts->lpVtbl->OnTxPropertyBitsChange(r->ts, TXTBIT_VIEWINSETCHANGE, TXTBIT_VIEWINSETCHANGE);
        return 0;
    }
    case EM_GETMARGINS: return MAKELONG(r->lmargin, r->rmargin);
    case EM_GETRECT:
        if (lp) {
            GetClientRect(h, (RECT *)lp);
            ((RECT *)lp)->left += r->lmargin;
            ((RECT *)lp)->right -= r->rmargin;
        }
        return 0;
    case EM_SETRECT: case EM_SETRECTNP: return 0;
    case EM_SHOWSCROLLBAR:
        if (wp == SB_VERT || wp == SB_HORZ) {
            DWORD bit = wp == SB_VERT ? WS_VSCROLL : WS_HSCROLL;
            r->bars = lp ? r->bars | bit : r->bars & ~bit;
            ShowScrollBar(h, (int)wp, (BOOL)lp);
            r->last[wp == SB_HORZ].cbSize = 0;
            sync_bars(r);
        }
        return 0;
    case EM_REQUESTRESIZE:                        /* (EN_REQUESTRESIZE: the height the text needs) */
        if (event_mask(r) & ENM_REQUESTRESIZE) {
            REQRESIZE_ rq;
            DWORD w = 0, ht = 0;
            memset(&rq, 0, sizeof(rq));
            GetClientRect(h, &rq.rc);
            r->ts->lpVtbl->TxGetCachedSize(r->ts, &w, &ht);
            rq.rc.bottom = rq.rc.top + (LONG)ht;
            notify(r, &rq.nmhdr, EN_REQUESTRESIZE);
        }
        return 0;
    case EM_SETTARGETDEVICE: case EM_SETFONTSIZE: case EM_SETZOOM: return TRUE;
    case EM_GETZOOM: if (wp) *(int *)wp = 0; if (lp) *(int *)lp = 0; return TRUE;
    case EM_FORMATRANGE: return 0;
    case WM_GETTEXT: case WM_GETTEXTLENGTH: case WM_SETTEXT:
        res = tsend(r, m, wp, lp, &hr);
        if (hr == S_FALSE) return DefWindowProcW(h, m, wp, lp);
        if (m == WM_SETTEXT) res = TRUE;
        return res;
    }
    res = tsend(r, m, wp, lp, &hr);
    if (hr == S_FALSE) return DefWindowProcW(h, m, wp, lp);
    return res;
}

static void register_classes(HINSTANCE inst)
{
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_GLOBALCLASS | CS_DBLCLKS;
    wc.lpfnWndProc = RichProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(0, (LPCWSTR)IDC_IBEAM);
    wc.lpszClassName = RICHEDIT_CLASS_W;
    RegisterClassExW(&wc);
#ifdef RICHEDIT_CLASS_A
    wc.lpszClassName = RICHEDIT_CLASS_A;
    RegisterClassExW(&wc);
#endif
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD why, LPVOID reserved)
{
    (void)reserved;
    if (why == DLL_PROCESS_ATTACH) register_classes(inst);
    return TRUE;
}

/* What riched20.dll exports besides its classes (CreateTextServices, the
 * windowless Rich Edit, is userland/textserv/textserv.c) */
__declspec(dllexport) HRESULT WINAPI DllGetVersion(DWORD *info)
{
    if (!info || info[0] < 20) return E_INVALIDARG;   /* DLLVERSIONINFO: cbSize, major, minor, build, platform */
    info[1] = 5; info[2] = 31; info[3] = 23; info[4] = 2;
    return S_OK;
}
