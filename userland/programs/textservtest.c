/* textservtest.exe — the windowless Rich Edit (userland/textserv/textserv.c)
 * as XAML's text boxes use it: this program is the host (ITextHost2, the
 * way XAML's TextServicesHost is), loads WinUIEdit.dll by name, checks
 * the IIDs it exports, creates the text services with CreateTextServices
 * and drives them with TxSendMessage: typing, Backspace and the editing
 * keys, the selection, the clipboard, undo and redo, the text limit,
 * read-only, single and multiple lines with word wrap, a password box,
 * the mouse, and the notifications the host gets (EN_CHANGE,
 * EN_SELCHANGE, EN_MAXTEXT, the caret).  TxDraw draws into a bitmap whose
 * pixels are checked: text, the selection's highlight, and a password
 * box's text drawn as the password characters.  The Text Object Model as
 * XAML's TextBoxBase uses it (ITextDocument2 by QueryInterface, ranges,
 * the selection, units, points, undo with tomSuspend, Freeze, the
 * clipboard; IRichEditOle by EM_GETOLEINTERFACE), ranges following edits
 * and outliving the text services, and TxDrawD2D onto a Direct2D render
 * target (opaque, and transparent over what is there).  The cut, copy and
 * paste keys offered to the host first (EN_*REQUESTED), and the Windows
 * Runtime document a XAML RichEditBox hands out (Microsoft.UI.Text's
 * ITextDocument, ranges and selection).  Built for 32 bits
 * too, where ITextServices' methods are thiscall, as on Windows.
 *
 *   textservtest    the test */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <wchar.h>
#include <novatextserv.h>
#include <winstring.h>

static int pass, fail;
static void check(const char *what, int ok)
{
    if (ok) pass++;
    else printf("FAIL: %s\n", what), fail++;
}

/* ---- the host ----------------------------------------------------------- */
typedef struct {
    ITextHost2 iface;
    LONG ref;
    DWORD bits;
    RECT client;
    CHARFORMATW cf;
    union { PARAFORMAT pf; PARAFORMAT2 pf2; };  /* (TxGetParaFormat's: a PARAFORMAT2 when its cbSize says so) */
    int changes, textchanges, selchanges, maxtext, carets, caretshown, focusreq, capture, careth;
    CHARRANGE lastsel;
    POINT caret;
    HDC dc;                                     /* TxGetDC's */
    TXTBACKSTYLE back;
    int requests[3];                            /* EN_PASTEREQUESTED, EN_COPYREQUESTED, EN_CUTREQUESTED */
    int handle_requests;                        /* (answer them handled: the host does it its own way) */
} HOSTOBJ;

#define H(p) ((HOSTOBJ *)(p))
static const IID iid_unknown = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const IID iid_host = NOVA_IID_ITextHost, iid_host2 = NOVA_IID_ITextHost2;
static const IID iid_ts = NOVA_IID_ITextServices, iid_ts2 = NOVA_IID_ITextServices2;

static HRESULT STDMETHODCALLTYPE h_qi(ITextHost2 *me, REFIID iid, void **out)
{
    if (IsEqualGUID(iid, &iid_unknown) || IsEqualGUID(iid, &iid_host) || IsEqualGUID(iid, &iid_host2)) {
        *out = me;
        H(me)->ref++;
        return S_OK;
    }
    *out = 0;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE h_addref(ITextHost2 *me) { return ++H(me)->ref; }
static ULONG STDMETHODCALLTYPE h_release(ITextHost2 *me) { return --H(me)->ref; }
static HDC TXAPI h_getdc(ITextHost2 *me) { return H(me)->dc; }
static INT TXAPI h_releasedc(ITextHost2 *me, HDC dc) { (void)me; (void)dc; return 1; }
static BOOL TXAPI h_showsb(ITextHost2 *me, INT b, BOOL s) { (void)me; (void)b; (void)s; return TRUE; }
static BOOL TXAPI h_enablesb(ITextHost2 *me, INT f, INT a) { (void)me; (void)f; (void)a; return TRUE; }
static BOOL TXAPI h_sbrange(ITextHost2 *me, INT b, LONG mn, INT mx, BOOL r) { (void)me; (void)b; (void)mn; (void)mx; (void)r; return TRUE; }
static BOOL TXAPI h_sbpos(ITextHost2 *me, INT b, INT p, BOOL r) { (void)me; (void)b; (void)p; (void)r; return TRUE; }
static void TXAPI h_invalidate(ITextHost2 *me, LPCRECT rc, BOOL m) { (void)me; (void)rc; (void)m; }
static void TXAPI h_viewchange(ITextHost2 *me, BOOL u) { (void)me; (void)u; }
static BOOL TXAPI h_createcaret(ITextHost2 *me, HBITMAP b, INT w, INT h) { (void)b; (void)w; H(me)->careth = h; H(me)->carets++; return TRUE; }
static BOOL TXAPI h_showcaret(ITextHost2 *me, BOOL s) { H(me)->caretshown = s; return TRUE; }
static BOOL TXAPI h_caretpos(ITextHost2 *me, INT x, INT y) { H(me)->caret.x = x; H(me)->caret.y = y; return TRUE; }
static BOOL TXAPI h_settimer(ITextHost2 *me, UINT id, UINT t) { (void)me; (void)id; (void)t; return TRUE; }
static void TXAPI h_killtimer(ITextHost2 *me, UINT id) { (void)me; (void)id; }
static void TXAPI h_scroll(ITextHost2 *me, INT dx, INT dy, LPCRECT a, LPCRECT b, HRGN r, LPRECT u, UINT f)
{ (void)me; (void)dx; (void)dy; (void)a; (void)b; (void)r; (void)u; (void)f; }
static void TXAPI h_capture(ITextHost2 *me, BOOL c) { H(me)->capture = c; }
static void TXAPI h_setfocus(ITextHost2 *me) { H(me)->focusreq++; }
static void TXAPI h_setcursor(ITextHost2 *me, HCURSOR c, BOOL t) { (void)me; (void)c; (void)t; }
static BOOL TXAPI h_s2c(ITextHost2 *me, LPPOINT p) { (void)me; (void)p; return TRUE; }
static BOOL TXAPI h_c2s(ITextHost2 *me, LPPOINT p) { (void)me; (void)p; return TRUE; }
static HRESULT TXAPI h_activate(ITextHost2 *me, LONG *o) { (void)me; if (o) *o = 0; return S_OK; }
static HRESULT TXAPI h_deactivate(ITextHost2 *me, LONG s) { (void)me; (void)s; return S_OK; }
static HRESULT TXAPI h_clientrect(ITextHost2 *me, LPRECT rc) { *rc = H(me)->client; return S_OK; }
static HRESULT TXAPI h_inset(ITextHost2 *me, LPRECT rc) { (void)me; SetRect(rc, 0, 0, 0, 0); return S_OK; }
static HRESULT TXAPI h_charformat(ITextHost2 *me, const CHARFORMATW **cf) { *cf = &H(me)->cf; return S_OK; }
static HRESULT TXAPI h_paraformat(ITextHost2 *me, const PARAFORMAT **pf) { *pf = &H(me)->pf; return S_OK; }
static COLORREF TXAPI h_syscolor(ITextHost2 *me, int i)
{
    (void)me;
    switch (i) {                                /* (fixed colours, to find in the bitmap) */
    case COLOR_WINDOW: return RGB(255, 255, 255);
    case COLOR_WINDOWTEXT: return RGB(0, 0, 0);
    case COLOR_HIGHLIGHT: return RGB(0, 120, 215);
    case COLOR_HIGHLIGHTTEXT: return RGB(255, 255, 255);
    }
    return GetSysColor(i);
}
static HRESULT TXAPI h_backstyle(ITextHost2 *me, TXTBACKSTYLE *s) { *s = H(me)->back; return S_OK; }
static HRESULT TXAPI h_maxlen(ITextHost2 *me, DWORD *n) { (void)me; *n = INFINITE;   /* (as XAML's text boxes: no limit) */ return S_OK; }
static HRESULT TXAPI h_scrollbars(ITextHost2 *me, DWORD *b) { (void)me; *b = 0; return S_OK; }
static HRESULT TXAPI h_pwchar(ITextHost2 *me, WCHAR *c) { (void)me; *c = 0x25cf; return S_OK; }   /* ● */
static HRESULT TXAPI h_accel(ITextHost2 *me, LONG *cp) { (void)me; *cp = -1; return S_OK; }
static HRESULT TXAPI h_extent(ITextHost2 *me, LPSIZEL e) { (void)me; (void)e; return E_NOTIMPL; }
static HRESULT TXAPI h_cfchange(ITextHost2 *me, const CHARFORMATW *cf) { (void)me; (void)cf; return S_OK; }
static HRESULT TXAPI h_pfchange(ITextHost2 *me, const PARAFORMAT *pf) { (void)me; (void)pf; return S_OK; }
static HRESULT TXAPI h_bits(ITextHost2 *me, DWORD mask, DWORD *bits) { *bits = H(me)->bits & mask; return S_OK; }
static HRESULT TXAPI h_notify(ITextHost2 *me, DWORD code, void *data)
{
    if (code == EN_CHANGE) { H(me)->changes++; if (data && (((CHANGENOTIFY *)data)->dwChangeType & CN_TEXTCHANGED)) H(me)->textchanges++; }
    else if (code == EN_SELCHANGE) { H(me)->selchanges++; H(me)->lastsel = ((SELCHANGE *)data)->chrg; }
    else if (code == EN_MAXTEXT) H(me)->maxtext++;
    else if (code >= 0x0730 && code <= 0x0732) {  /* (WinUIEdit's cut/copy/paste requests: data is a bool) */
        H(me)->requests[code - 0x0730]++;
        if (H(me)->handle_requests) *(unsigned char *)data = 1;
    }
    return S_OK;
}
static HIMC_ TXAPI h_imm(ITextHost2 *me) { (void)me; return 0; }
static void TXAPI h_immrelease(ITextHost2 *me, HIMC_ h) { (void)me; (void)h; }
static HRESULT TXAPI h_selbar(ITextHost2 *me, LONG *w) { (void)me; *w = 0; return S_OK; }
static BOOL TXAPI h_dblclick(ITextHost2 *me) { (void)me; return FALSE; }
static HRESULT TXAPI h_window(ITextHost2 *me, HWND *w) { (void)me; *w = 0; return S_OK; }
static HRESULT TXAPI h_foreground(ITextHost2 *me) { (void)me; return S_OK; }
static HPALETTE TXAPI h_palette(ITextHost2 *me) { (void)me; return 0; }
static HRESULT TXAPI h_eaflags(ITextHost2 *me, LONG *f) { (void)me; *f = 0; return S_OK; }
static HCURSOR TXAPI h_setcursor2(ITextHost2 *me, HCURSOR c, BOOL t) { (void)me; (void)t; return c; }
static void TXAPI h_freenotif(ITextHost2 *me) { (void)me; }
static HRESULT TXAPI h_editstyle(ITextHost2 *me, DWORD i, DWORD *d) { (void)me; (void)i; *d = 0; return S_OK; }
static HRESULT TXAPI h_winstyles(ITextHost2 *me, DWORD *s, DWORD *x) { (void)me; *s = 0; *x = 0; return S_OK; }
static HRESULT TXAPI h_dropcaret(ITextHost2 *me, BOOL s, HDC dc, LPCRECT rc) { (void)me; (void)s; (void)dc; (void)rc; return S_OK; }
static HRESULT TXAPI h_destroycaret(ITextHost2 *me) { (void)me; return S_OK; }
static HRESULT TXAPI h_horzextent(ITextHost2 *me, LONG *e) { (void)me; *e = 0; return S_OK; }

static const ITextHost2Vtbl host_vtbl = {
    h_qi, h_addref, h_release, h_getdc, h_releasedc, h_showsb, h_enablesb, h_sbrange, h_sbpos,
    h_invalidate, h_viewchange, h_createcaret, h_showcaret, h_caretpos, h_settimer, h_killtimer,
    h_scroll, h_capture, h_setfocus, h_setcursor, h_s2c, h_c2s, h_activate, h_deactivate,
    h_clientrect, h_inset, h_charformat, h_paraformat, h_syscolor, h_backstyle, h_maxlen,
    h_scrollbars, h_pwchar, h_accel, h_extent, h_cfchange, h_pfchange, h_bits, h_notify,
    h_imm, h_immrelease, h_selbar, h_dblclick, h_window, h_foreground, h_palette, h_eaflags,
    h_setcursor2, h_freenotif, h_editstyle, h_winstyles, h_dropcaret, h_destroycaret, h_horzextent,
};

static void host_init(HOSTOBJ *h, DWORD bits, int width, HDC dc)
{
    memset(h, 0, sizeof(*h));
    h->iface.lpVtbl = &host_vtbl;
    h->ref = 1;
    h->bits = bits;
    SetRect(&h->client, 0, 0, width, 24);
    h->cf.cbSize = sizeof(h->cf);
    h->cf.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR;
    h->cf.dwEffects = CFE_AUTOCOLOR;
    h->cf.yHeight = 180;
    wcscpy(h->cf.szFaceName, L"Segoe UI");
    h->pf.cbSize = sizeof(h->pf);
    h->dc = dc;
    h->back = TXTBACK_OPAQUE;
}

/* ---- helpers ------------------------------------------------------------ */
static ITextServices2 *ts;
static HOSTOBJ host;

static LRESULT msg(UINT m, WPARAM wp, LPARAM lp)
{
    LRESULT r = 0;
    ts->lpVtbl->TxSendMessage(ts, m, wp, lp, &r);
    return r;
}
static HRESULT msg_hr(UINT m, WPARAM wp, LPARAM lp)
{
    LRESULT r = 0;
    return ts->lpVtbl->TxSendMessage(ts, m, wp, lp, &r);
}
static void type(const WCHAR *s) { while (*s) msg(WM_CHAR, *s++, 1); }
static void key(UINT vk) { msg(WM_KEYDOWN, vk, 1); }

static int text_is(const WCHAR *want)
{
    BSTR b = 0;
    int ok;
    if (ts->lpVtbl->TxGetText(ts, &b) != S_OK) return 0;
    ok = wcscmp(b ? b : L"", want) == 0;
    if (!ok) printf("  text is \"%ls\", want \"%ls\"\n", b ? b : L"", want);
    SysFreeString(b);
    return ok;
}

static void set_sel(LONG a, LONG b) { CHARRANGE cr = {a, b}; msg(EM_EXSETSEL, 0, (LPARAM)&cr); }
static CHARRANGE get_sel(void) { CHARRANGE cr = {-1, -1}; msg(EM_EXGETSEL, 0, (LPARAM)&cr); return cr; }

static int clipboard_is(const WCHAR *want)
{
    HANDLE h;
    int ok = 0;
    if (!OpenClipboard(0)) return 0;
    if ((h = GetClipboardData(CF_UNICODETEXT))) {
        const WCHAR *p = GlobalLock(h);
        ok = p && wcscmp(p, want) == 0;
        if (!ok) printf("  clipboard is \"%ls\", want \"%ls\"\n", p ? p : L"(null)", want);
        GlobalUnlock(h);
    }
    CloseClipboard();
    return ok;
}

static ITextServices2 *create(PCREATETEXTSERVICES fn, HOSTOBJ *h, IUnknown **unk)
{
    ITextServices2 *s = 0;
    *unk = 0;
    if (fn(0, (ITextHost *)&h->iface, unk) != S_OK || !*unk) return 0;
    (*unk)->lpVtbl->QueryInterface(*unk, &iid_ts2, (void **)&s);
    return s;
}

/* a 32-bit DIB section to draw into, and what is in it */
#define BW 240
#define BH 24
static DWORD *bits_of;
static HBITMAP make_bitmap(HDC dc)
{
    BITMAPINFO bi;
    void *p = 0;
    HBITMAP bmp;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = BW;
    bi.bmiHeader.biHeight = -BH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &p, 0, 0);
    bits_of = p;
    return bmp;
}
static int count_pixels(DWORD rgb)               /* (DIB pixels are 0x00RRGGBB) */
{
    int i, n = 0;
    for (i = 0; i < BW * BH; i++) n += (bits_of[i] & 0xffffff) == rgb;
    return n;
}
static int count_dark(void)
{
    int i, n = 0;
    for (i = 0; i < BW * BH; i++) {
        DWORD p = bits_of[i];
        n += ((p >> 16) & 0xff) < 128 && ((p >> 8) & 0xff) < 128 && (p & 0xff) < 128;
    }
    return n;
}
static void draw(HDC dc)
{
    RECTL rc = {0, 0, BW, BH};
    ts->lpVtbl->TxDraw(ts, DVASPECT_CONTENT, 0, 0, 0, dc, 0, &rc, 0, 0, 0, 0, TXTVIEW_ACTIVE);
    GdiFlush();
}

/* ---- the tests ---------------------------------------------------------- */
static void exports(HMODULE m, const char *name)
{
    static const struct { const char *sym; IID iid; } iids[] = {
        {"IID_ITextServices", NOVA_IID_ITextServices}, {"IID_ITextServices2", NOVA_IID_ITextServices2},
        {"IID_ITextHost", NOVA_IID_ITextHost}, {"IID_ITextHost2", NOVA_IID_ITextHost2},
        {"IID_ITextDocument2", NOVA_IID_ITextDocument2},
        {"IID_IRicheditWindowlessAccessibility", NOVA_IID_IRicheditWindowlessAccessibility},
    };
    char what[160];
    unsigned i;
    for (i = 0; i < sizeof(iids) / sizeof(iids[0]); i++) {
        const IID *p = (const IID *)GetProcAddress(m, iids[i].sym);
        snprintf(what, sizeof(what), "%s exports %s", name, iids[i].sym);
        check(what, p && IsEqualGUID(p, &iids[i].iid));
    }
    snprintf(what, sizeof(what), "%s exports CreateTextServices and ShutdownTextServices", name);
    check(what, GetProcAddress(m, "CreateTextServices") && GetProcAddress(m, "ShutdownTextServices"));
}

static void typing(void)
{
    LONG x0;
    msg(EM_SETEVENTMASK, 0, ENM_CHANGE | ENM_SELCHANGE);
    check("EM_GETEVENTMASK", msg(EM_GETEVENTMASK, 0, 0) == (ENM_CHANGE | ENM_SELCHANGE));
    msg(WM_SETFOCUS, 0, 0);
    check("focus: a caret, shown", host.carets == 1 && host.caretshown);
    x0 = host.caret.x;
    type(L"Hello");
    check("typing: the text", text_is(L"Hello"));
    check("typing: EN_CHANGE for each character", host.changes == 5);
    check("EN_CHANGE says the text changed (CHANGENOTIFY, CN_TEXTCHANGED)", host.textchanges == 5);
    check("typing: the caret moved right", host.caret.x > x0);
    check("typing: the selection is the caret, after the text", get_sel().cpMin == 5 && get_sel().cpMax == 5);
    msg(WM_CHAR, 8, 1);
    check("Backspace", text_is(L"Hell"));
    type(L"o world");
    key(VK_HOME);
    check("Home", get_sel().cpMin == 0 && host.lastsel.cpMax == 0);
    key(VK_RIGHT); key(VK_RIGHT); key(VK_RIGHT); key(VK_RIGHT); key(VK_RIGHT);
    type(L",");
    check("Right x5 and typing there", text_is(L"Hello, world"));
    key(VK_END);
    check("End", get_sel().cpMin == 12);
    key(VK_LEFT);
    key(VK_DELETE);
    check("Left, Delete", text_is(L"Hello, worl"));
    type(L"d");
    check("the text through WM_GETTEXTLENGTH", msg(WM_GETTEXTLENGTH, 0, 0) == 12);
    check("Enter on one line goes to the host", msg_hr(WM_CHAR, L'\r', 1) == S_FALSE && text_is(L"Hello, world"));
}

static void selection_and_clipboard(void)
{
    WCHAR buf[64];
    int sels = host.selchanges;
    set_sel(7, 12);
    check("EM_EXSETSEL: EN_SELCHANGE with the range", host.selchanges == sels + 1 && host.lastsel.cpMin == 7 && host.lastsel.cpMax == 12);
    check("EM_GETSELTEXT", msg(EM_GETSELTEXT, 0, (LPARAM)buf) == 5 && wcscmp(buf, L"world") == 0);
    check("EM_SELECTIONTYPE", msg(EM_SELECTIONTYPE, 0, 0) == SEL_TEXT);
    msg(WM_COPY, 0, 0);
    check("WM_COPY", clipboard_is(L"world"));
    check("EM_CANPASTE", msg(EM_CANPASTE, 0, 0) != 0);
    key(VK_END);
    type(L" ");
    msg(WM_PASTE, 0, 0);
    check("WM_PASTE", text_is(L"Hello, world world"));
    set_sel(0, 7);
    msg(WM_CUT, 0, 0);
    check("WM_CUT: the text", text_is(L"world world"));
    check("WM_CUT: the clipboard", clipboard_is(L"Hello, "));
    check("EM_CANUNDO", msg(EM_CANUNDO, 0, 0) != 0);
    msg(EM_UNDO, 0, 0);
    check("EM_UNDO puts the cut text back", text_is(L"Hello, world world"));
    check("EM_CANREDO", msg(EM_CANREDO, 0, 0) != 0);
    msg(EM_REDO, 0, 0);
    check("EM_REDO cuts it again", text_is(L"world world"));
    set_sel(0, 5);
    msg(EM_REPLACESEL, TRUE, (LPARAM)L"big");
    check("EM_REPLACESEL", text_is(L"big world"));
    set_sel(0, -1);
    check("EM_EXSETSEL to -1 selects all", get_sel().cpMin == 0 && get_sel().cpMax == 9);
    msg(WM_CLEAR, 0, 0);
    check("WM_CLEAR", text_is(L""));
    /* typing is one undo step */
    type(L"abc");
    msg(EM_UNDO, 0, 0);
    check("typing undoes as one step", text_is(L""));
    msg(WM_SETTEXT, 0, (LPARAM)L"one\r\ntwo");
    check("one line keeps the first paragraph", text_is(L"one"));
    check("WM_SETTEXT empties the undo", msg(EM_CANUNDO, 0, 0) == 0);
    {
        SETTEXTEX st = {ST_SELECTION, 1200};
        GETTEXTEX gt = {sizeof(buf), GT_DEFAULT, 1200, 0, 0};
        set_sel(3, 3);
        msg(EM_SETTEXTEX, (WPARAM)&st, (LPARAM)L" two");
        check("EM_SETTEXTEX ST_SELECTION, EM_GETTEXTEX", msg(EM_GETTEXTEX, (WPARAM)&gt, (LPARAM)buf) == 7 && wcscmp(buf, L"one two") == 0);
    }
}

static void limits(void)
{
    msg(WM_SETTEXT, 0, (LPARAM)L"");
    msg(EM_EXLIMITTEXT, 0, 5);
    host.maxtext = 0;
    type(L"123456");
    check("EM_EXLIMITTEXT: no more than the limit", text_is(L"12345"));
    check("EM_EXLIMITTEXT: EN_MAXTEXT", host.maxtext == 1);
    msg(EM_EXLIMITTEXT, 0, 1000);
    msg(EM_SETREADONLY, TRUE, 0);
    type(L"x");
    msg(WM_CHAR, 8, 1);
    msg(WM_PASTE, 0, 0);
    check("EM_SETREADONLY: no typing, Backspace or paste", text_is(L"12345"));
    msg(EM_SETREADONLY, FALSE, 0);
    msg(EM_SETMODIFY, FALSE, 0);
    type(L"6");
    check("EM_GETMODIFY", msg(EM_GETMODIFY, 0, 0) != 0 && text_is(L"123456"));
}

static void mouse(void)
{
    POINTL pt;
    LONG cp;
    msg(WM_SETTEXT, 0, (LPARAM)L"click here");
    msg(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(200, 5));
    check("click past the end: the caret at the end", get_sel().cpMin == 10 && get_sel().cpMax == 10 && host.capture);
    msg(WM_LBUTTONUP, 0, MAKELPARAM(200, 5));
    msg(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(0, 5));
    msg(WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(200, 5));
    msg(WM_LBUTTONUP, 0, MAKELPARAM(200, 5));
    check("drag: selects", get_sel().cpMin == 0 && get_sel().cpMax == 10 && !host.capture);
    msg(EM_POSFROMCHAR, (WPARAM)&pt, 6);
    pt.x += 1;
    cp = (LONG)msg(EM_CHARFROMPOS, 0, (LPARAM)&pt);
    check("EM_POSFROMCHAR and EM_CHARFROMPOS agree", cp == 6 && pt.x > 10);
    msg(WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(pt.x + 2, 5));
    msg(WM_LBUTTONUP, 0, 0);
    check("double-click selects the word", get_sel().cpMin == 6 && get_sel().cpMax == 10);
}

static void multiline(void)
{
    WCHAR buf[32];
    LONG w = 0, h = 0, w2, h2 = 0, lineh;
    host.bits |= TXTBIT_MULTILINE | TXTBIT_WORDWRAP;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_MULTILINE | TXTBIT_WORDWRAP, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"one\r\ntwo");
    check("multi-line: paragraphs end in \\r", text_is(L"one\rtwo"));
    check("multi-line: WM_GETTEXT gives \\r\\n", msg(WM_GETTEXT, 32, (LPARAM)buf) == 8 && wcscmp(buf, L"one\r\ntwo") == 0);
    check("multi-line: EM_GETLINECOUNT", msg(EM_GETLINECOUNT, 0, 0) == 2);
    key(VK_DOWN);
    check("multi-line: Down", msg(EM_LINEFROMCHAR, get_sel().cpMin, 0) == 1);
    key(VK_END);
    msg(WM_CHAR, L'\r', 1);
    type(L"three");
    check("multi-line: Enter starts a paragraph", text_is(L"one\rtwo\rthree") && msg(EM_GETLINECOUNT, 0, 0) == 3);
    ts->lpVtbl->TxGetNaturalSize(ts, DVASPECT_CONTENT, 0, 0, 0, TXTNS_FITTOCONTENT, 0, &w, &h);
    check("TxGetNaturalSize: three lines high", w > 10 && h > 20 && h % 3 == 0);
    lineh = h / 3;
    msg(WM_SETTEXT, 0, (LPARAM)L"aaa bbb ccc ddd eee fff");
    host.client.right = 50;
    check("word wrap in a narrow box", msg(EM_GETLINECOUNT, 0, 0) >= 3);
    w2 = 50;
    ts->lpVtbl->TxGetNaturalSize(ts, DVASPECT_CONTENT, 0, 0, 0, TXTNS_FITTOCONTENT, 0, &w2, &h2);
    check("TxGetNaturalSize wraps to the width", w2 <= 51 && h2 >= 3 * lineh);
    host.client.right = BW;
    host.bits &= ~(TXTBIT_MULTILINE | TXTBIT_WORDWRAP);
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_MULTILINE | TXTBIT_WORDWRAP, host.bits);
    check("back to one line: the first paragraph", text_is(L"aaa bbb ccc ddd eee fff"));
}

static void drawing(HDC dc)
{
    int dark, hl;
    msg(WM_SETTEXT, 0, (LPARAM)L"Drawn text");
    set_sel(0, 0);
    draw(dc);
    dark = count_dark();
    check("TxDraw: the text is drawn", dark > 20);
    check("TxDraw: no highlight without a selection", count_pixels(0x0078d7) == 0);
    set_sel(0, 5);
    draw(dc);
    hl = count_pixels(0x0078d7);
    check("TxDraw: the selection is highlighted", hl > 50);
    check("TxDraw: the selected text is drawn on it", count_dark() < dark);
    msg(WM_KILLFOCUS, 0, 0);
    check("focus lost: the caret hidden", !host.caretshown);
    host.bits |= TXTBIT_HIDESELECTION;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_HIDESELECTION, host.bits);
    draw(dc);
    check("TXTBIT_HIDESELECTION: no highlight without focus", count_pixels(0x0078d7) == 0);
    host.bits &= ~TXTBIT_HIDESELECTION;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_HIDESELECTION, host.bits);
    msg(WM_SETFOCUS, 0, 0);
}

/* a password box draws its password character for each one, and never copies */
static void password(HDC dc)
{
    DWORD *a = malloc(BW * BH * 4);
    HRESULT hr;
    msg(WM_SETTEXT, 0, (LPARAM)L"\x25cf\x25cf\x25cf\x25cf\x25cf\x25cf");
    set_sel(0, 0);
    draw(dc);
    memcpy(a, bits_of, BW * BH * 4);
    host.bits |= TXTBIT_USEPASSWORD;
    hr = ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_USEPASSWORD, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"secret");
    set_sel(0, 0);
    draw(dc);
    check("password: drawn as the password characters", hr == S_OK && memcmp(a, bits_of, BW * BH * 4) == 0);
    check("password: the text is kept", text_is(L"secret"));
    OpenClipboard(0); EmptyClipboard(); CloseClipboard();
    {
        HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, 16);
        wcscpy(GlobalLock(g), L"before");
        GlobalUnlock(g);
        OpenClipboard(0); SetClipboardData(CF_UNICODETEXT, g); CloseClipboard();
    }
    set_sel(0, -1);
    msg(WM_COPY, 0, 0);
    msg(WM_CUT, 0, 0);
    check("password: no copy or cut", clipboard_is(L"before") && text_is(L"secret"));
    host.bits &= ~TXTBIT_USEPASSWORD;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_USEPASSWORD, host.bits);
    free(a);
}

/* the other DLLs give the same text services */
static void others(void)
{
    static const char *names[] = {"msftedit.dll", "riched20.dll"};
    unsigned i;
    for (i = 0; i < 2; i++) {
        HMODULE m = LoadLibraryA(names[i]);
        PCREATETEXTSERVICES fn = m ? (PCREATETEXTSERVICES)GetProcAddress(m, "CreateTextServices") : 0;
        HOSTOBJ h;
        IUnknown *unk = 0;
        ITextServices2 *s;
        char what[96];
        LRESULT r = 0;
        BSTR b = 0;
        host_init(&h, 0, BW, 0);
        s = fn ? create(fn, &h, &unk) : 0;
        if (s) {
            s->lpVtbl->TxSendMessage(s, WM_CHAR, L'x', 1, &r);
            s->lpVtbl->TxGetText(s, &b);
        }
        snprintf(what, sizeof(what), "%s: CreateTextServices, typing", names[i]);
        check(what, s && b && wcscmp(b, L"x") == 0);
        SysFreeString(b);
        if (s) s->lpVtbl->Release(s);
        if (unk) unk->lpVtbl->Release(unk);
    }
}

/* ---- the Text Object Model ---------------------------------------------- */
static const IID iid_doc2 = NOVA_IID_ITextDocument2, iid_doc = NOVA_IID_ITextDocument;
static const IID iid_range2 = NOVA_IID_ITextRange2, iid_sel2 = NOVA_IID_ITextSelection2;

static int bstr_is(BSTR b, const WCHAR *want) { return b && wcscmp(b, want) == 0; }

static int range_text_is(ITextRange2 *r, const WCHAR *want)
{
    BSTR b = 0;
    int ok = r->lpVtbl->GetText(r, &b) == S_OK && bstr_is(b, want);
    if (!ok) printf("  (range text: \"%ls\", want \"%ls\")\n", b ? b : L"(null)", want);
    SysFreeString(b);
    return ok;
}

static int ends_are(ITextRange2 *r, LONG s, LONG e)
{
    LONG a = -1, b = -1;
    r->lpVtbl->GetStart(r, &a);
    r->lpVtbl->GetEnd(r, &b);
    if (a != s || b != e) printf("  (range %ld..%ld, want %ld..%ld)\n", (long)a, (long)b, (long)s, (long)e);
    return a == s && b == e;
}

static ITextRange2 *range(ITextDocument2 *d, LONG s, LONG e)
{
    ITextRange2 *r = 0;
    d->lpVtbl->Range2(d, s, e, &r);              /* (active, anchor) */
    return r;
}

static ITextRange2 *kept;                       /* (a range that outlives the text services) */

static void tom(HMODULE m)
{
    const IID *exported = (const IID *)GetProcAddress(m, "IID_ITextDocument2");
    ITextDocument2 *d = 0, *d1 = 0, *d2 = 0;
    IRichEditOle_ *ole = 0;
    ITextSelection2 *sel = 0, *sel2 = 0;
    ITextRange2 *r, *w;
    LONG n = 0, x = 0, y = 0, x2 = 0, y2 = 0, delta = 0;
    BSTR b = 0;
    LRESULT lr = 0;

    check("TOM: QueryInterface(IID_ITextDocument2) as XAML does",
          exported && ts->lpVtbl->QueryInterface(ts, exported, (void **)&d) == S_OK && d);
    if (!d) return;
    ts->lpVtbl->QueryInterface(ts, &iid_doc, (void **)&d1);
    ts->lpVtbl->TxSendMessage(ts, EM_GETOLEINTERFACE, 0, (LPARAM)&ole, &lr);
    if (ole) ole->lpVtbl->QueryInterface(ole, &iid_doc2, (void **)&d2);
    check("TOM: ITextDocument and EM_GETOLEINTERFACE's IRichEditOle give the same document",
          d1 == d && lr && ole && d2 == d && ole->lpVtbl->GetObjectCount(ole) == 0);
    if (d1) d1->lpVtbl->Release(d1);
    if (d2) d2->lpVtbl->Release(d2);
    if (ole) ole->lpVtbl->Release(ole);

    msg(WM_SETTEXT, 0, (LPARAM)L"Hello world");
    r = range(d, 0, tomForward);
    check("Range2(0, tomForward): the story and its final paragraph mark", r && ends_are(r, 0, 12));
    r->lpVtbl->GetStoryLength(r, &n);
    check("GetStoryLength", n == 12);
    check("GetText leaves out the final paragraph mark", range_text_is(r, L"Hello world"));
    r->lpVtbl->GetText2(r, tomAllowFinalEOP, &b);
    check("GetText2(tomAllowFinalEOP): plain text has no final mark (XAML's TextBox.Text)", bstr_is(b, L"Hello world"));
    SysFreeString(b);
    b = 0;
    host.bits |= TXTBIT_RICHTEXT;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
    r->lpVtbl->GetText2(r, tomAllowFinalEOP, &b);
    check("GetText2(tomAllowFinalEOP): rich text ends in its final mark", bstr_is(b, L"Hello world\r"));
    SysFreeString(b);
    b = 0;
    host.bits &= ~TXTBIT_RICHTEXT;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
    r->lpVtbl->Release(r);

    w = range(d, 7, 7);
    check("Expand(tomWord)", w->lpVtbl->Expand(w, tomWord, &delta) == S_OK && ends_are(w, 6, 11) && delta == 5);
    w->lpVtbl->GetChar(w, &n);
    check("GetChar", n == L'w');
    r = range(d, 0, 5);
    b = SysAllocString(L"Howdy");
    host.changes = 0;
    check("SetText replaces the range's text", r->lpVtbl->SetText(r, b) == S_OK && text_is(L"Howdy world")
          && ends_are(r, 0, 5) && host.changes == 1);
    SysFreeString(b);
    set_sel(0, 0);
    type(L"Oh ");
    check("ranges follow edits made elsewhere", range_text_is(w, L"world") && ends_are(w, 9, 14) && ends_are(r, 3, 8));
    r->lpVtbl->Release(r);

    /* the selection, as XAML's TextBoxBase drives it */
    d->lpVtbl->GetSelection2(d, &sel);
    d->lpVtbl->GetSelection(d, &sel2);
    check("GetSelection2: one selection object", sel && sel == sel2);
    if (sel2) sel2->lpVtbl->Release(sel2);
    if (!sel) { w->lpVtbl->Release(w); d->lpVtbl->Release(d); return; }
    {
        void *p1 = 0, *p2 = 0, *p3 = 0;
        check("QueryInterface: ITextRange2 on both, ITextSelection2 on the selection only",
              w->lpVtbl->QueryInterface(w, &iid_range2, &p1) == S_OK && p1 == w
              && w->lpVtbl->QueryInterface(w, &iid_sel2, &p2) == E_NOINTERFACE
              && sel->lpVtbl->QueryInterface(sel, &iid_sel2, &p3) == S_OK && p3 == sel);
        if (p1) w->lpVtbl->Release(w);
        if (p3) sel->lpVtbl->Release(sel);
    }
    host.selchanges = 0;
    sel->lpVtbl->SetRange(sel, 3, 8);
    check("selection SetRange moves the text services' selection", get_sel().cpMin == 3 && get_sel().cpMax == 8
          && host.selchanges > 0);
    sel->lpVtbl->GetFlags(sel, &n);
    check("GetFlags: the active end is the end", !(n & tomSelStartActive));
    sel->lpVtbl->SetFlags(sel, n | tomSelStartActive);
    sel->lpVtbl->GetFlags(sel, &n);
    check("SetFlags(tomSelStartActive)", (n & tomSelStartActive) && ends_are(sel, 3, 8));
    sel->lpVtbl->Expand(sel, tomStory, 0);
    check("select all (Expand(tomStory)): not the final paragraph mark", ends_are(sel, 0, 14) && get_sel().cpMax == 14);
    sel->lpVtbl->GetCch(sel, &n);
    check("GetCch", n == 14);
    sel->lpVtbl->Collapse(sel, tomFalse);
    sel->lpVtbl->GetType(sel, &n);
    check("Collapse(false): the caret at the end", ends_are(sel, 14, 14) && n == tomSelectionIP);
    sel->lpVtbl->MoveLeft(sel, tomWord, 1, tomMove, 0);
    check("MoveLeft(tomWord)", ends_are(sel, 9, 9));
    sel->lpVtbl->MoveRight(sel, tomCharacter, 2, tomExtend, &delta);
    check("MoveRight(tomCharacter, 2, tomExtend)", ends_are(sel, 9, 11) && delta == 2);
    sel->lpVtbl->HomeKey(sel, tomLine, tomMove, 0);
    check("HomeKey", ends_are(sel, 0, 0));
    sel->lpVtbl->EndKey(sel, tomLine, tomMove, 0);
    check("EndKey", ends_are(sel, 14, 14));
    b = SysAllocString(L"!");
    sel->lpVtbl->TypeText(sel, b);
    SysFreeString(b);
    check("TypeText", text_is(L"Oh Howdy world!") && ends_are(sel, 15, 15));

    /* units, finding, case, deleting */
    r = range(d, 0, 0);
    check("Move(tomWord, 2)", r->lpVtbl->Move(r, tomWord, 2, &delta) == S_OK && delta == 2 && ends_are(r, 9, 9));
    r->lpVtbl->MoveEnd(r, tomCharacter, 5, 0);
    check("MoveEnd", range_text_is(r, L"world"));
    r->lpVtbl->ChangeCase(r, tomUpperCase);
    check("ChangeCase(tomUpperCase)", text_is(L"Oh Howdy WORLD!"));
    r->lpVtbl->SetRange(r, 0, 0);
    b = SysAllocString(L"howdy");
    check("FindText ignores case unless asked", r->lpVtbl->FindText(r, b, tomForward, 0, &n) == S_OK && n == 5
          && ends_are(r, 3, 8) && r->lpVtbl->FindText(r, b, tomForward, tomMatchCase, &n) == S_FALSE);
    SysFreeString(b);
    r->lpVtbl->Delete(r, tomCharacter, 0, 0);
    check("Delete", text_is(L"Oh  WORLD!"));
    r->lpVtbl->Release(r);

    /* undo and redo, and suspending them as XAML does around its own changes */
    check("Undo(1)", d->lpVtbl->Undo(d, 1, &n) == S_OK && n == 1 && text_is(L"Oh Howdy WORLD!"));
    check("Redo(1)", d->lpVtbl->Redo(d, 1, &n) == S_OK && text_is(L"Oh  WORLD!"));
    msg(EM_EMPTYUNDOBUFFER, 0, 0);
    d->lpVtbl->Undo(d, tomSuspend, 0);
    r = range(d, 0, 2);
    b = SysAllocString(L"Ah");
    r->lpVtbl->SetText(r, b);
    SysFreeString(b);
    d->lpVtbl->Undo(d, tomResume, 0);
    check("Undo(tomSuspend): changes are not recorded", text_is(L"Ah  WORLD!") && msg(EM_CANUNDO, 0, 0) == 0);
    r->lpVtbl->Release(r);
    d->lpVtbl->Freeze(d, &n);
    check("Freeze and Unfreeze count", n == 1 && d->lpVtbl->Unfreeze(d, &n) == S_OK && n == 0);

    /* points: GetPoint as TextBoxView finds the caret, RangeFromPoint2 back */
    r = range(d, 4, 4);
    r->lpVtbl->GetPoint(r, tomStart | tomClientCoord | tomAllowOffClient, &x, &y);
    r->lpVtbl->GetPoint(r, tomStart | tomClientCoord | tomAllowOffClient | 8 /* TA_BOTTOM */, &x2, &y2);
    check("GetPoint: top and bottom of the line", x > 5 && y == 0 && y2 > 10 && x2 == x);
    r->lpVtbl->Release(r);
    r = 0;
    d->lpVtbl->RangeFromPoint2(d, x + 1, y + 2, tomClientCoord, &r);
    check("RangeFromPoint2 finds the same place", r && ends_are(r, 4, 4));
    if (r) r->lpVtbl->Release(r);

    /* the clipboard */
    r = range(d, 4, 9);
    r->lpVtbl->Copy(r, 0);
    check("Copy", clipboard_is(L"WORLD"));
    r->lpVtbl->Collapse(r, tomStart);
    r->lpVtbl->Paste(r, 0, 0);
    check("Paste", text_is(L"Ah  WORLDWORLD!"));
    msg(EM_SETREADONLY, TRUE, 0);
    b = SysAllocString(L"x");
    r->lpVtbl->CanEdit(r, &n);
    check("read-only: SetText refused, CanEdit false", r->lpVtbl->SetText(r, b) == E_ACCESSDENIED && n == tomFalse);
    SysFreeString(b);
    msg(EM_SETREADONLY, FALSE, 0);
    r->lpVtbl->Release(r);

    /* paragraphs and lines */
    host.bits |= TXTBIT_MULTILINE;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_MULTILINE, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"one\r\ntwo");
    r = range(d, 5, 5);
    r->lpVtbl->GetIndex(r, tomParagraph, &n);
    check("GetIndex(tomParagraph)", n == 2);
    r->lpVtbl->Expand(r, tomParagraph, 0);
    check("Expand(tomParagraph): the last takes in the final mark", ends_are(r, 4, 8));
    r->lpVtbl->SetRange(r, 0, 0);
    r->lpVtbl->Move(r, tomLine, 1, 0);
    check("Move(tomLine)", ends_are(r, 4, 4));
    r->lpVtbl->Release(r);
    host.bits &= ~TXTBIT_MULTILINE;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_MULTILINE, host.bits);

    kept = range(d, 0, 1);
    sel->lpVtbl->Release(sel);
    w->lpVtbl->Release(w);
    d->lpVtbl->Release(d);
}

/* ---- TxDrawD2D ------------------------------------------------------------ */
typedef struct { float r, g, b, a; } COLORF_;
typedef struct { UINT32 type, format, alpha; float dpix, dpiy; UINT32 usage, level; } RTPROPS_;
typedef HRESULT (WINAPI *PD2D1CREATEFACTORY)(UINT32, REFIID, const void *, void **);
#define SLOT(p, i, type) ((type)((*(void ***)(p))[i]))

static int count_near(DWORD rgb, int tol)
{
    int i, n = 0;
    for (i = 0; i < BW * BH; i++) {
        DWORD p = bits_of[i];
        int dr = (int)((p >> 16) & 0xff) - (int)((rgb >> 16) & 0xff);
        int dg = (int)((p >> 8) & 0xff) - (int)((rgb >> 8) & 0xff);
        int db = (int)(p & 0xff) - (int)(rgb & 0xff);
        n += dr * dr <= tol * tol && dg * dg <= tol * tol && db * db <= tol * tol;
    }
    return n;
}

static LRESULT set_back(WPARAM wp, LONG a, LONG b, DWORD effects, COLORREF c);
static HRESULT d2d_draw(void *rt, const COLORF_ *bg)
{
    RECTL rc = {0, 0, BW, BH};
    HRESULT hr;
    UINT64 t1, t2;
    SLOT(rt, 48, void (STDMETHODCALLTYPE *)(void *))(rt);                         /* BeginDraw */
    SLOT(rt, 47, void (STDMETHODCALLTYPE *)(void *, const COLORF_ *))(rt, bg);     /* Clear */
    hr = ts->lpVtbl->TxDrawD2D(ts, rt, &rc, 0, TXTVIEW_ACTIVE);
    SLOT(rt, 49, HRESULT (STDMETHODCALLTYPE *)(void *, UINT64 *, UINT64 *))(rt, &t1, &t2);   /* EndDraw */
    return hr;
}

static void drawd2d(HDC dc)
{
    static const IID iid_factory = {0x06152247, 0x6f50, 0x465a, {0x92, 0x45, 0x11, 0x8b, 0xfd, 0x3b, 0x60, 0x07}};
    HMODULE m = LoadLibraryA("d2d1.dll");
    PD2D1CREATEFACTORY fn = m ? (PD2D1CREATEFACTORY)GetProcAddress(m, "D2D1CreateFactory") : 0;
    void *f = 0, *rt = 0;
    RTPROPS_ props = {0, 87, 1, 0, 0, 0, 0};     /* B8G8R8A8, premultiplied */
    RECT rc = {0, 0, BW, BH};
    COLORF_ green = {0, 1, 0, 1};
    HRESULT hr;
    int dark, hl;
    if (fn) fn(0, &iid_factory, 0, &f);
    if (f) SLOT(f, 16, HRESULT (STDMETHODCALLTYPE *)(void *, const RTPROPS_ *, void **))(f, &props, &rt);   /* CreateDCRenderTarget */
    check("Direct2D: a DC render target", rt != 0);
    if (!rt) { if (f) ((IUnknown *)f)->lpVtbl->Release((IUnknown *)f); return; }
    SLOT(rt, 57, HRESULT (STDMETHODCALLTYPE *)(void *, HDC, const RECT *))(rt, dc, &rc);   /* BindDC */
    msg(WM_SETTEXT, 0, (LPARAM)L"Drawn text");
    set_sel(0, 5);
    hr = d2d_draw(rt, &green);
    dark = count_dark();
    hl = count_near(0x0078d7, 6);
    check("TxDrawD2D: the text and the selection's highlight", hr == S_OK && dark > 10 && hl > 50);
    check("TxDrawD2D opaque: the window colour over the background", count_near(0x00ff00, 8) == 0);
    host.back = TXTBACK_TRANSPARENT;
    hr = d2d_draw(rt, &green);
    check("TxDrawD2D transparent: the background stays", hr == S_OK && count_near(0x00ff00, 8) > BW * BH / 2);
    check("TxDrawD2D transparent: the text and highlight on it", count_dark() > 10 && count_near(0x0078d7, 6) > 50);
    set_back(SCF_DEFAULT, 0, 0, 0, RGB(255, 255, 0));
    set_sel(0, 0);
    hr = d2d_draw(rt, &green);
    check("TxDrawD2D transparent: a highlight (crBackColor) covers the background behind the text",
          hr == S_OK && count_near(0xffff00, 8) > 10 * 8 * 4 && count_dark() > 10);
    set_back(SCF_DEFAULT, 0, 0, CFE_AUTOBACKCOLOR, 0);
    host.back = TXTBACK_OPAQUE;
    set_sel(0, 0);
    ((IUnknown *)rt)->lpVtbl->Release((IUnknown *)rt);
    ((IUnknown *)f)->lpVtbl->Release((IUnknown *)f);
}

/* ---- the cut, copy and paste keys, offered to the host first ----------- */
static void ctrl_key(UINT vk)
{
    BYTE keys[256];
    GetKeyboardState(keys);
    keys[VK_CONTROL] = 0x80;
    SetKeyboardState(keys);
    key(vk);
    keys[VK_CONTROL] = 0;
    SetKeyboardState(keys);
}

static void requests(void)
{
    static const IID iid_doc2_ = NOVA_IID_ITextDocument2;
    ITextDocument2 *d = 0;
    ITextSelection2 *sel = 0;
    int p0 = host.requests[0], c0 = host.requests[1], x0 = host.requests[2];
    msg(WM_SETTEXT, 0, (LPARAM)L"one two");
    ctrl_key('A');
    check("Ctrl+A selects all", get_sel().cpMin == 0 && get_sel().cpMax == 7);
    set_sel(4, 7);
    ctrl_key('C');
    check("Ctrl+C: EN_COPYREQUESTED to the host, then the copy", host.requests[1] == c0 + 1 && clipboard_is(L"two"));
    set_sel(0, 4);
    ctrl_key('X');
    check("Ctrl+X: EN_CUTREQUESTED, then the cut", host.requests[2] == x0 + 1 && text_is(L"two") && clipboard_is(L"one "));
    set_sel(3, 3);
    ctrl_key('V');
    check("Ctrl+V: EN_PASTEREQUESTED, then the paste", host.requests[0] == p0 + 1 && text_is(L"twoone "));
    host.handle_requests = 1;
    ctrl_key('V');
    set_sel(0, 3);
    ctrl_key('X');
    check("a request the host handles is left to it", host.requests[0] == p0 + 2 && host.requests[2] == x0 + 2 && text_is(L"twoone "));
    /* (XAML's text boxes take the keys themselves and paste through the
     * TOM selection: the same requests) */
    ts->lpVtbl->QueryInterface(ts, &iid_doc2_, (void **)&d);
    if (d) d->lpVtbl->GetSelection2(d, &sel);
    if (sel) {
        sel->lpVtbl->Paste(sel, 0, 0);
        check("the selection's Paste: EN_PASTEREQUESTED, handled by the host", host.requests[0] == p0 + 3 && text_is(L"twoone "));
        host.handle_requests = 0;
        sel->lpVtbl->Copy(sel, 0);
        check("the selection's Copy: EN_COPYREQUESTED, then the copy", host.requests[1] == c0 + 2 && clipboard_is(L"two"));
        set_sel(0, 0);
        sel->lpVtbl->Paste(sel, 0, 0);
        check("the selection's Paste", host.requests[0] == p0 + 4 && text_is(L"twotwoone "));
        sel->lpVtbl->Release(sel);
    } else check("the TOM selection", 0);
    if (d) d->lpVtbl->Release(d);
    host.handle_requests = 0;
    msg(WM_PASTE, 0, 0);
    check("WM_PASTE is not a request", host.requests[0] == p0 + 4);
}

/* ---- the context menu: the host's OLE callback asked for it ------------- */
typedef struct { IRichEditOleCallback_ cb; LONG ref; int asked; WORD seltype; NOVA_GETCONTEXTMENUEX ex; } MENUCB;
static HRESULT STDMETHODCALLTYPE mcb_qi(IRichEditOleCallback_ *me, REFIID iid, void **out)
{
    static const IID iid_cb = NOVA_IID_IRichEditOleCallback;
    if (!memcmp(iid, &iid_unknown, sizeof(IID)) || !memcmp(iid, &iid_cb, sizeof(IID))) {
        *out = me;
        me->lpVtbl->AddRef(me);
        return S_OK;
    }
    *out = 0;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE mcb_addref(IRichEditOleCallback_ *me) { return (ULONG)++((MENUCB *)me)->ref; }
static ULONG STDMETHODCALLTYPE mcb_release(IRichEditOleCallback_ *me) { return (ULONG)--((MENUCB *)me)->ref; }
static HRESULT STDMETHODCALLTYPE mcb_menu(IRichEditOleCallback_ *me, WORD seltype, void *obj, CHARRANGE *chrg, HMENU *menu)
{
    MENUCB *m = (MENUCB *)me;
    (void)obj;
    m->asked++;
    m->seltype = seltype;
    if (seltype & GCM_MOUSEMENU) m->ex = *(NOVA_GETCONTEXTMENUEX *)chrg;
    else { memset(&m->ex, 0, sizeof m->ex); m->ex.chrg = *chrg; }
    *menu = 0;
    return S_OK;
}
/* (the text services ask only for the menu: the other slots are left empty) */
static const IRichEditOleCallback_Vtbl mcb_vtbl = {
    .QueryInterface = mcb_qi, .AddRef = mcb_addref, .Release = mcb_release, .GetContextMenu = mcb_menu };

static void context_menu(void)
{
    static MENUCB m = { { &mcb_vtbl }, 1 };
    NOVA_RE_MOUSEINPUT in;
    msg(WM_SETTEXT, 0, (LPARAM)L"one two");
    check("EM_SETOLECALLBACK", msg(EM_SETOLECALLBACK, 0, (LPARAM)&m.cb) == TRUE && m.ref == 2);
    /* (XAML's text boxes: the button's press, then its release, which
     * asks for the menu) */
    memset(&in, 0, sizeof in);
    in.msg = WM_RBUTTONDOWN;
    in.pt.x = 3;
    in.pt.y = 5;
    msg(NOVA_EM_MOUSEINPUT, 0, (LPARAM)&in);
    check("the right button's press moves the caret there", get_sel().cpMin == get_sel().cpMax);
    check("the press asks nothing", m.asked == 0);
    in.msg = WM_RBUTTONUP;
    check("its release asks the callback for the menu", msg_hr(NOVA_EM_MOUSEINPUT, 0, (LPARAM)&in) == S_OK && m.asked == 1);
    check("for the mouse, at its point, nothing selected", (m.seltype & GCM_MOUSEMENU) && (m.seltype & 0xFF) == SEL_EMPTY &&
          m.ex.pt.x == 3 && m.ex.pt.y == 5 && m.ex.chrg.cpMin == m.ex.chrg.cpMax);
    set_sel(4, 7);
    check("the menu key's release asks for it", msg_hr(WM_KEYUP, VK_APPS, 1) == S_OK && m.asked == 2);
    check("for the keyboard, with the selection", !(m.seltype & GCM_MOUSEMENU) && (m.seltype & 0xFF) == SEL_TEXT &&
          m.ex.chrg.cpMin == 4 && m.ex.chrg.cpMax == 7);
    check("another key's release is not handled", msg_hr(WM_KEYUP, 'A', 1) == S_FALSE && m.asked == 2);
    /* (a text box with a ContextFlyout turns Rich Edit's menu off) */
    msg(EM_SETTOUCHOPTIONS, RTO_DISABLECONTEXTMENU, TRUE);
    check("EM_SETTOUCHOPTIONS RTO_DISABLECONTEXTMENU", msg(EM_GETTOUCHOPTIONS, RTO_DISABLECONTEXTMENU, 0) == TRUE);
    check("then the menu key asks nothing", msg_hr(WM_KEYUP, VK_APPS, 1) == S_FALSE && m.asked == 2);
    msg(EM_SETTOUCHOPTIONS, RTO_DISABLECONTEXTMENU, FALSE);
    /* (what XAML's callback asks the document for its menu's items) */
    {
        static const IID iid_doc2_ = NOVA_IID_ITextDocument2;
        ITextDocument2 *d = 0;
        LONG copy = 0, undo = 0, redo = 1;
        ts->lpVtbl->QueryInterface(ts, &iid_doc2_, (void **)&d);
        if (d) {
            d->lpVtbl->GetProperty(d, 137, &copy);      /* tomCanCopy */
            d->lpVtbl->GetProperty(d, 139, &undo);      /* tomCanUndo */
            d->lpVtbl->GetProperty(d, 138, &redo);      /* tomCanRedo */
            d->lpVtbl->Release(d);
        }
        check("the document's tomCanCopy, tomCanUndo and tomCanRedo", copy == -1 && redo == 0 && (undo == -1 || undo == 0));
    }
    msg(EM_SETOLECALLBACK, 0, 0);
    check("EM_SETOLECALLBACK NULL lets the callback go", m.ref == 1);
    check("and nothing is asked", msg_hr(WM_KEYUP, VK_APPS, 1) == S_FALSE && m.asked == 2);
}

/* ---- the Windows Runtime document (a XAML RichEditBox's Document) -------- */
static HRESULT (WINAPI *p_hcreate)(const WCHAR *, UINT32, HSTRING *);
static const WCHAR *(WINAPI *p_hbuffer)(HSTRING, UINT32 *);
static HRESULT (WINAPI *p_hdelete)(HSTRING);

static int hstring_is(HSTRING h, const WCHAR *want)
{
    UINT32 n = 0;
    const WCHAR *p = h ? p_hbuffer(h, &n) : L"";
    int ok = n == wcslen(want) && !memcmp(p, want, n * sizeof(WCHAR));
    if (!ok) printf("  string is \"%.*ls\", want \"%ls\"\n", (int)n, p, want);
    if (h) p_hdelete(h);
    return ok;
}

/* (Microsoft.UI.Text's interfaces, by vtable slot: IInspectable's six, then theirs) */
#define WSLOT(p, i, type) SLOT(p, 6 + (i), type)
static void winrt(void)
{
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    static const IID iid_wsel = {0x8f5e6cb1, 0x2b04, 0x589f, {0xbd, 0x24, 0x54, 0xe5, 0xcd, 0x8d, 0xd3, 0x99}};
    static const IID iid_wrange = {0x06d4abcf, 0x0c06, 0x5d12, {0xa7, 0x43, 0x85, 0x53, 0x7e, 0xfd, 0x09, 0xea}};
    HMODULE ole = LoadLibraryW(L"ole32.dll");
    IUnknown *doc = 0, *r = 0, *sel = 0, *sel2 = 0, *selr = 0;
    HSTRING h = 0;
    INT32 n = 0, d = 0;
    BYTE b = 0;
    p_hcreate = (void *)GetProcAddress(ole, "WindowsCreateString");
    p_hbuffer = (void *)GetProcAddress(ole, "WindowsGetStringRawBuffer");
    p_hdelete = (void *)GetProcAddress(ole, "WindowsDeleteString");
    if (!p_hcreate || !p_hbuffer || !p_hdelete) { check("WinRT: ole32's strings", 0); return; }
    check("WinRT: QueryInterface(Microsoft.UI.Text.ITextDocument), as XAML's RichEditBox does",
          ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&doc) == S_OK && doc);
    if (!doc) return;
    msg(WM_SETTEXT, 0, (LPARAM)L"");
    p_hcreate(L"Rich text", 9, &h);
    check("ITextDocument.SetText", WSLOT(doc, 25, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, HSTRING))(doc, 0, h) == S_OK &&
          text_is(L"Rich text"));
    p_hdelete(h);
    h = 0;
    check("ITextDocument.GetText", WSLOT(doc, 19, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, HSTRING *))(doc, 0, &h) == S_OK &&
          hstring_is(h, L"Rich text"));
    check("ITextDocument.GetRange(0, 2)", WSLOT(doc, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32, void **))(doc, 0, 2, (void **)&r) == S_OK && r);
    if (r) {
        WSLOT(r, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(r, &n);                   /* get_StoryLength */
        check("ITextRange.StoryLength: the text and the final paragraph mark", n == 10);
        h = 0;
        WSLOT(r, 18, HRESULT (STDMETHODCALLTYPE *)(void *, HSTRING *))(r, &h);                 /* get_Text */
        check("ITextRange.Text", hstring_is(h, L"Ri"));
        WSLOT(r, 41, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32, INT32 *))(r, 1, 1, &d);   /* MoveEnd(Word, 1) */
        WSLOT(r, 10, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(r, &n);                   /* get_Length */
        check("ITextRange.MoveEnd(Word): TextRangeUnit is TOM's unit", d == 1 && n == 5);
        r->lpVtbl->Release(r);
    }
    check("ITextDocument.Selection", WSLOT(doc, 4, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(doc, (void **)&sel) == S_OK && sel);
    if (sel) {
        /* (Selection is an ITextSelection, whose range is its ITextRange) */
        sel->lpVtbl->QueryInterface(sel, &iid_wsel, (void **)&sel2);
        sel->lpVtbl->QueryInterface(sel, &iid_wrange, (void **)&selr);
        check("the selection: ITextSelection and ITextRange", sel2 == sel && selr != 0);
        if (selr) {
            WSLOT(selr, 48, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32))(selr, 0, 4);  /* SetRange */
            selr->lpVtbl->Release(selr);
        }
        check("ITextRange.SetRange on the selection selects", get_sel().cpMin == 0 && get_sel().cpMax == 4);
        WSLOT(doc, 7, HRESULT (STDMETHODCALLTYPE *)(void *, BYTE *))(doc, &b);
        check("ITextDocument.CanCopy with a selection", b == 1);
        if (sel2) {
            p_hcreate(L"Poor", 4, &h);
            WSLOT(sel2, 9, HRESULT (STDMETHODCALLTYPE *)(void *, HSTRING))(sel2, h);          /* TypeText */
            p_hdelete(h);
            check("ITextSelection.TypeText", text_is(L"Poor text"));
            sel2->lpVtbl->Release(sel2);
        }
        sel->lpVtbl->Release(sel);
    }
    WSLOT(doc, 10, HRESULT (STDMETHODCALLTYPE *)(void *, BYTE *))(doc, &b);
    check("ITextDocument.CanUndo", b == 1);
    WSLOT(doc, 26, HRESULT (STDMETHODCALLTYPE *)(void *))(doc);                               /* Undo */
    check("ITextDocument.Undo", text_is(L"Rich text"));
    doc->lpVtbl->Release(doc);
    msg(WM_SETTEXT, 0, (LPARAM)L"");
}

/* ---- rich text's character formats (a RichEditBox's) ------------------- */
static int count_red(void)
{
    int i, n = 0;
    for (i = 0; i < BW * BH; i++) {
        DWORD p = bits_of[i];
        n += ((p >> 16) & 0xff) > 150 && ((p >> 8) & 0xff) < 100 && (p & 0xff) < 100;
    }
    return n;
}
static DWORD sel_effects(LONG a, LONG b, DWORD *mask, COLORREF *color)
{
    CHARFORMAT2W cf;
    memset(&cf, 0, sizeof(cf));
    cf.cf.cbSize = sizeof(cf);
    set_sel(a, b);
    msg(EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    if (mask) *mask = cf.cf.dwMask;
    if (color) *color = cf.cf.crTextColor;
    return cf.cf.dwEffects;
}
static LRESULT set_format(LONG a, LONG b, DWORD mask, DWORD effects, COLORREF color)
{
    CHARFORMAT2W cf;
    memset(&cf, 0, sizeof(cf));
    cf.cf.cbSize = sizeof(cf);
    cf.cf.dwMask = mask;
    cf.cf.dwEffects = effects;
    cf.cf.crTextColor = color;
    set_sel(a, b);
    return msg(EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
}
#define FSLOT(p, i, type) SLOT(p, 7 + (i), type)  /* (ITextFont's methods after IDispatch's) */
static void formatting(HDC dc)
{
    static const IID iid_doc2_ = NOVA_IID_ITextDocument2;
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    ITextDocument2 *d = 0;
    ITextRange2 *r = 0;
    IUnknown *font = 0, *dup = 0, *doc = 0, *wr = 0, *wcf = 0;
    DWORD mask = 0, e;
    COLORREF c = 0;
    LONG v = 0;
    INT32 fx = -1;
    int dark, under;
    struct { BYTE A, R, G, B; } col;

    host.bits |= TXTBIT_RICHTEXT;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"plain bold red");
    set_sel(0, 0);
    draw(dc);
    dark = count_dark();
    check("rich text: no red before a colour is set", count_red() == 0);
    check("EM_SETCHARFORMAT(SCF_SELECTION) bold on \"bold\"", set_format(6, 10, CFM_BOLD, CFE_BOLD, 0) != 0);
    e = sel_effects(6, 10, &mask, 0);
    check("EM_GETCHARFORMAT(SCF_SELECTION): \"bold\" is bold", (mask & CFM_BOLD) && (e & CFE_BOLD));
    e = sel_effects(0, 5, &mask, 0);
    check("... and \"plain\" is not", (mask & CFM_BOLD) && !(e & CFE_BOLD));
    sel_effects(0, 10, &mask, 0);
    check("... a selection over both: bold undefined (CFM_BOLD clear)", !(mask & CFM_BOLD) && (mask & CFM_ITALIC));
    set_sel(0, 0);
    draw(dc);
    check("bold text is drawn heavier", count_dark() > dark);
    set_format(11, 14, CFM_COLOR, 0, RGB(255, 0, 0));
    set_sel(0, 0);
    draw(dc);
    check("a run's colour: \"red\" is drawn red", count_red() > 10);
    e = sel_effects(11, 14, &mask, &c);
    check("... and EM_GETCHARFORMAT gives it", (mask & CFM_COLOR) && !(e & CFE_AUTOCOLOR) && c == RGB(255, 0, 0));
    dark = count_dark();
    set_format(0, 5, CFM_UNDERLINE, CFE_UNDERLINE, 0);
    set_sel(0, 0);
    draw(dc);
    under = count_dark();
    check("an underline is drawn under \"plain\"", under > dark);
    set_format(0, 5, CFM_UNDERLINE | CFM_STRIKEOUT, CFE_STRIKEOUT, 0);
    set_sel(0, 0);
    draw(dc);
    check("strikethrough in place of the underline", (sel_effects(0, 5, 0, 0) & (CFE_UNDERLINE | CFE_STRIKEOUT)) == CFE_STRIKEOUT);
    /* typing takes the format of the character before it, or the caret's */
    set_sel(10, 10);
    type(L"X");
    check("typed after \"bold\": bold", text_is(L"plain boldX red") && (sel_effects(10, 11, 0, 0) & CFE_BOLD));
    set_format(0, 0, CFM_ITALIC, CFE_ITALIC, 0);
    type(L"I");
    check("the caret's format (EM_SETCHARFORMAT, no selection): the typed character is italic",
          text_is(L"Iplain boldX red") && (sel_effects(0, 1, 0, 0) & CFE_ITALIC) && !(sel_effects(1, 2, 0, 0) & CFE_ITALIC));
    /* the formatting keys */
    set_sel(1, 6);
    ctrl_key('B');
    check("Ctrl+B: bold", (sel_effects(1, 6, &mask, 0) & CFE_BOLD) && (mask & CFM_BOLD));
    set_sel(1, 6);
    ctrl_key('B');
    check("Ctrl+B again: not bold", !(sel_effects(1, 6, 0, 0) & CFE_BOLD));
    set_sel(1, 6);
    ctrl_key('U');
    check("Ctrl+U: underline", sel_effects(1, 6, 0, 0) & CFE_UNDERLINE);
    msg(NOVA_EM_SETFORMATACCELERATORS, 0, CFE_ITALIC | CFE_UNDERLINE);   /* (DisabledFormattingAccelerators.Bold) */
    set_sel(1, 6);
    ctrl_key('B');
    check("a formatting key turned off does nothing", !(sel_effects(1, 6, 0, 0) & CFE_BOLD));
    msg(NOVA_EM_SETFORMATACCELERATORS, 0, CFE_BOLD | CFE_ITALIC | CFE_UNDERLINE);
    ctrl_key('Z');
    check("Ctrl+Z undoes a format change", !(sel_effects(1, 6, 0, 0) & CFE_UNDERLINE) && text_is(L"Iplain boldX red"));
    /* the Text Object Model's font: live over its range */
    ts->lpVtbl->QueryInterface(ts, &iid_doc2_, (void **)&d);
    if (d) d->lpVtbl->Range2(d, 7, 11, &r);       /* "bold" */
    if (r) r->lpVtbl->GetFont(r, (void **)&font);
    check("ITextRange.GetFont", font != 0);
    if (font) {
        FSLOT(font, 13, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);          /* GetBold */
        check("ITextFont.GetBold: tomTrue", v == tomTrue);
        r->lpVtbl->SetStart(r, 0);
        FSLOT(font, 13, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);
        check("... live: the range moved over plain text too, tomUndefined", v == tomUndefined);
        FSLOT(font, 24, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(font, tomTrue);       /* SetItalic */
        check("ITextFont.SetItalic formats the range", (sel_effects(0, 11, &mask, 0) & CFE_ITALIC) && (mask & CFM_ITALIC));
        FSLOT(font, 0, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(font, (void **)&dup);   /* GetDuplicate */
        if (dup) {
            ITextRange2 *r2 = 0;
            FSLOT(dup, 18, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(dup, RGB(0, 0, 255));  /* SetForeColor */
            sel_effects(0, 11, 0, &c);
            check("a duplicate font is its own: the range keeps its colour", c != RGB(0, 0, 255));
            d->lpVtbl->Range2(d, 13, 16, &r2);
            if (r2) {
                r2->lpVtbl->SetFont(r2, dup);
                e = sel_effects(13, 16, &mask, &c);
                check("ITextRange.SetFont applies a duplicate's values", (e & CFE_ITALIC) && c == RGB(0, 0, 255));
                r2->lpVtbl->Release(r2);
            }
            dup->lpVtbl->Release(dup);
        } else check("ITextFont.GetDuplicate", 0);
        font->lpVtbl->Release(font);
    }
    if (r) r->lpVtbl->Release(r);
    if (d) d->lpVtbl->Release(d);
    /* the Windows Runtime's: a RichEditBox's Document.GetRange(..).CharacterFormat */
    ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&doc);
    if (doc) WSLOT(doc, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32, void **))(doc, 1, 6, (void **)&wr);
    if (wr) WSLOT(wr, 2, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(wr, (void **)&wcf);   /* get_CharacterFormat */
    check("ITextRange.CharacterFormat", wcf != 0);
    if (wcf) {
        WSLOT(wcf, 5, HRESULT (STDMETHODCALLTYPE *)(void *, INT32))(wcf, 1);                    /* put_Bold(On) */
        WSLOT(wcf, 4, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wcf, &fx);                /* get_Bold */
        check("ITextCharacterFormat.Bold = On formats the range", fx == 1 && (sel_effects(1, 6, 0, 0) & CFE_BOLD));
        col.A = 255; col.R = 0; col.G = 128; col.B = 0;
        WSLOT(wcf, 11, HRESULT (STDMETHODCALLTYPE *)(void *, typeof(col)))(wcf, col);         /* put_ForegroundColor */
        memset(&col, 0, sizeof(col));
        WSLOT(wcf, 10, HRESULT (STDMETHODCALLTYPE *)(void *, typeof(col) *))(wcf, &col);       /* get_ForegroundColor */
        sel_effects(1, 6, 0, &c);
        check("ITextCharacterFormat.ForegroundColor", col.A == 255 && col.G == 128 && c == RGB(0, 128, 0));
        WSLOT(wcf, 43, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wcf, &fx);               /* get_Underline */
        check("ITextCharacterFormat.Underline: None", fx == 1);
        wcf->lpVtbl->Release(wcf);
    }
    if (wr) wr->lpVtbl->Release(wr);
    if (doc) doc->lpVtbl->Release(doc);
    /* plain text has one format: the selection's change is the default's */
    host.bits &= ~TXTBIT_RICHTEXT;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"plain");
    set_format(0, 2, CFM_BOLD, CFE_BOLD, 0);
    check("plain text: a selection's format is the whole text's", sel_effects(3, 5, 0, 0) & CFE_BOLD);
    set_format(0, 5, CFM_BOLD, 0, 0);
    msg(WM_SETTEXT, 0, (LPARAM)L"");
}

/* ---- paragraphs' alignment (XAML text input, part 7) -------------------- */
static LRESULT set_align(WPARAM wp, WORD a)
{
    PARAFORMAT pf;
    memset(&pf, 0, sizeof(pf));
    pf.cbSize = sizeof(pf);
    pf.dwMask = PFM_ALIGNMENT;
    pf.wAlignment = a;
    return msg(EM_SETPARAFORMAT, wp, (LPARAM)&pf);
}
static WORD align_of(LONG a, LONG b, DWORD *mask)
{
    PARAFORMAT pf;
    memset(&pf, 0, sizeof(pf));
    pf.cbSize = sizeof(pf);
    set_sel(a, b);
    msg(EM_GETPARAFORMAT, 0, (LPARAM)&pf);
    if (mask) *mask = pf.dwMask;
    return pf.wAlignment;
}
static int leftmost_dark(int rows)                /* (in the first @rows rows; -1: none) */
{
    int x, y;
    for (x = 0; x < BW; x++)
        for (y = 0; y < rows && y < BH; y++) {
            DWORD p = bits_of[y * BW + x];
            if (((p >> 16) & 0xff) < 128 && ((p >> 8) & 0xff) < 128 && (p & 0xff) < 128) return x;
        }
    return -1;
}
#define PSLOT(p, i, type) SLOT(p, 7 + (i), type)  /* (ITextPara's methods after IDispatch's) */
static void alignment(HDC dc)
{
    static const IID iid_doc2_ = NOVA_IID_ITextDocument2;
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    DWORD bits = host.bits, mask = 0;
    ITextDocument2 *d = 0;
    ITextRange2 *r = 0, *r2 = 0;
    IUnknown *para = 0, *dup = 0, *doc = 0, *wr = 0, *wpf = 0;
    LONG v = -1;
    INT32 pa = -1;
    int x0, x1;

    host.bits |= TXTBIT_RICHTEXT | TXTBIT_MULTILINE;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"ab\r\ncd");
    set_sel(0, 0);
    draw(dc);
    x0 = leftmost_dark(12);
    check("paragraphs are left-aligned by default", align_of(0, 0, &mask) == PFA_LEFT && (mask & PFM_ALIGNMENT) && x0 >= 0 && x0 < 10);
    set_sel(1, 1);
    check("EM_SETPARAFORMAT(PFM_ALIGNMENT) centres the caret's paragraph", set_align(0, PFA_CENTER) != 0);
    set_sel(0, 0);
    draw(dc);
    x1 = leftmost_dark(12);
    check("... it is drawn centred", x1 > 80 && x1 < 140);
    check("... and the caret moves with it", host.caret.x > 80);
    check("EM_GETPARAFORMAT: the first paragraph centred, the second still left",
          align_of(1, 1, 0) == PFA_CENTER && align_of(4, 4, 0) == PFA_LEFT);
    align_of(0, 5, &mask);
    check("... over both: the alignment undefined (PFM_ALIGNMENT clear)", !(mask & PFM_ALIGNMENT));
    set_sel(2, 2);
    type(L"\r");
    check("Enter in a centred paragraph: both parts centred",
          align_of(0, 0, 0) == PFA_CENTER && align_of(3, 3, 0) == PFA_CENTER && align_of(5, 5, 0) == PFA_LEFT);
    ctrl_key('Z');
    set_sel(4, 4);
    ctrl_key('R');
    check("Ctrl+R right-aligns the last paragraph", align_of(4, 4, 0) == PFA_RIGHT && align_of(0, 0, 0) == PFA_CENTER);
    set_sel(4, 4);
    ctrl_key('L');
    check("Ctrl+L: left again", align_of(4, 4, 0) == PFA_LEFT);
    ctrl_key('Z');
    check("Ctrl+Z undoes an alignment", align_of(4, 4, 0) == PFA_RIGHT);
    /* the Text Object Model's paragraph: live over its range */
    ts->lpVtbl->QueryInterface(ts, &iid_doc2_, (void **)&d);
    if (d) d->lpVtbl->Range2(d, 0, 0, &r);
    if (r) r->lpVtbl->GetPara(r, (void **)&para);
    check("ITextRange.GetPara", para != 0);
    if (para) {
        PSLOT(para, 7, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(para, &v);           /* GetAlignment */
        check("ITextPara.GetAlignment: tomAlignCenter", v == 1);
        PSLOT(para, 0, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(para, (void **)&dup);   /* GetDuplicate */
        r->lpVtbl->SetEnd(r, 5);
        PSLOT(para, 7, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(para, &v);
        check("... live: the range moved over both paragraphs, tomUndefined", v == tomUndefined);
        PSLOT(para, 8, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(para, 3);              /* SetAlignment(tomAlignJustify) */
        check("ITextPara.SetAlignment aligns the range's paragraphs",
              align_of(0, 0, 0) == PFA_JUSTIFY && align_of(4, 4, 0) == PFA_JUSTIFY);
        if (dup && d) d->lpVtbl->Range2(d, 4, 4, &r2);
        if (r2) {
            r2->lpVtbl->SetPara(r2, dup);
            check("ITextRange.SetPara applies a duplicate (centred)", align_of(4, 4, 0) == PFA_CENTER && align_of(0, 0, 0) == PFA_JUSTIFY);
            r2->lpVtbl->Release(r2);
        } else check("ITextPara.GetDuplicate", 0);
        if (dup) dup->lpVtbl->Release(dup);
        para->lpVtbl->Release(para);
    }
    if (r) r->lpVtbl->Release(r);
    if (d) d->lpVtbl->Release(d);
    /* the Windows Runtime's: a RichEditBox's Document.GetRange(..).ParagraphFormat */
    ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&doc);
    if (doc) WSLOT(doc, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32, void **))(doc, 0, 1, (void **)&wr);
    if (wr) WSLOT(wr, 13, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(wr, (void **)&wpf);   /* get_ParagraphFormat */
    check("ITextRange.ParagraphFormat", wpf != 0);
    if (wpf) {
        WSLOT(wpf, 0, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wpf, &pa);              /* get_Alignment */
        check("ITextParagraphFormat.Alignment: Justify", pa == 4);
        WSLOT(wpf, 1, HRESULT (STDMETHODCALLTYPE *)(void *, INT32))(wpf, 3);                  /* put_Alignment(Right) */
        check("ITextParagraphFormat.Alignment = Right aligns the paragraph", align_of(0, 0, 0) == PFA_RIGHT);
        set_sel(0, 0);
        draw(dc);
        check("... drawn at the right", leftmost_dark(12) > 180);
        wpf->lpVtbl->Release(wpf);
    }
    if (wr) wr->lpVtbl->Release(wr);
    if (doc) doc->lpVtbl->Release(doc);
    /* plain text (a TextBox): one paragraph format; TextAlignment comes as
     * SPF_SETDEFAULT, or the host's TxGetParaFormat */
    host.bits &= ~(TXTBIT_RICHTEXT | TXTBIT_MULTILINE);
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"ab");
    set_align(SPF_SETDEFAULT, PFA_RIGHT);
    set_sel(0, 0);
    draw(dc);
    check("plain text: SPF_SETDEFAULT right-aligns it", align_of(0, 0, 0) == PFA_RIGHT && leftmost_dark(12) > 180);
    host.pf.dwMask = PFM_ALIGNMENT;
    host.pf.wAlignment = PFA_CENTER;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_PARAFORMATCHANGE, TXTBIT_PARAFORMATCHANGE);
    set_sel(0, 0);
    draw(dc);
    x1 = leftmost_dark(12);
    check("the host's TxGetParaFormat (TXTBIT_PARAFORMATCHANGE) centres it", align_of(0, 0, 0) == PFA_CENTER && x1 > 80 && x1 < 140);
    host.pf.wAlignment = PFA_LEFT;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_PARAFORMATCHANGE, TXTBIT_PARAFORMATCHANGE);
    host.pf.dwMask = 0;
    msg(WM_SETTEXT, 0, (LPARAM)L"");
    host.client.bottom = BH;
    host.bits = bits;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
}

/* ---- paragraph indents (XAML text input, part 8) ------------------------ */
static LRESULT set_indents(WPARAM wp, DWORD mask, LONG start, LONG right, LONG offset)
{
    PARAFORMAT pf;
    memset(&pf, 0, sizeof(pf));
    pf.cbSize = sizeof(pf);
    pf.dwMask = mask;
    pf.dxStartIndent = start;
    pf.dxRightIndent = right;
    pf.dxOffset = offset;
    return msg(EM_SETPARAFORMAT, wp, (LPARAM)&pf);
}
static PARAFORMAT para_of(LONG a, LONG b)
{
    PARAFORMAT pf;
    memset(&pf, 0, sizeof(pf));
    pf.cbSize = sizeof(pf);
    set_sel(a, b);
    msg(EM_GETPARAFORMAT, 0, (LPARAM)&pf);
    return pf;
}
static LONG x_at(LONG cp)
{
    POINTL pt = {-1, -1};
    msg(EM_POSFROMCHAR, (WPARAM)&pt, cp);
    return pt.x;
}
static void indents(HDC dc)
{
    static const IID iid_doc2_ = NOVA_IID_ITextDocument2;
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    static const WCHAR words[] = L"aaaa bbbb cccc dddd eeee ffff gggg hhhh iiii jjjj kkkk llll mmmm nnnn oooo pppp qqqq rrrr ssss tttt uuuu vvvv";
    DWORD bits = host.bits;
    ITextDocument2 *d = 0;
    ITextRange2 *r = 0;
    IUnknown *para = 0, *dup = 0, *doc = 0, *wr = 0, *wpf = 0;
    PARAFORMAT pf;
    float f1 = -1, f2 = -1, f3 = -1;
    LONG l1, x0, x1;
    int x;

    host.bits |= TXTBIT_RICHTEXT | TXTBIT_MULTILINE;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"ab\r\ncd");
    pf = para_of(0, 0);
    check("paragraphs have no indents by default", (pf.dwMask & (PFM_STARTINDENT | PFM_RIGHTINDENT | PFM_OFFSET)) ==
          (PFM_STARTINDENT | PFM_RIGHTINDENT | PFM_OFFSET) && !pf.dxStartIndent && !pf.dxRightIndent && !pf.dxOffset);
    set_sel(1, 1);
    check("EM_SETPARAFORMAT(PFM_STARTINDENT) indents the caret's paragraph", set_indents(0, PFM_STARTINDENT, 720, 0, 0) != 0);
    set_sel(0, 0);
    draw(dc);
    x = leftmost_dark(12);
    check("... half an inch: drawn 48 pixels right", x >= 48 && x < 58);
    check("... its characters and the caret move with it", x_at(0) == 48 && host.caret.x == 48);
    check("... the next paragraph's do not", x_at(3) == 0);
    pf = para_of(1, 1);
    check("EM_GETPARAFORMAT: its start indent", (pf.dwMask & PFM_STARTINDENT) && pf.dxStartIndent == 720);
    pf = para_of(0, 5);
    check("... over both: undefined (PFM_STARTINDENT clear), the right indent the same", !(pf.dwMask & PFM_STARTINDENT) && (pf.dwMask & PFM_RIGHTINDENT));
    set_sel(2, 2);
    type(L"\r");
    check("Enter in an indented paragraph: both parts indented",
          para_of(0, 0).dxStartIndent == 720 && para_of(3, 3).dxStartIndent == 720 && para_of(5, 5).dxStartIndent == 0);
    ctrl_key('Z');
    set_sel(4, 4);
    set_indents(0, PFM_OFFSETINDENT, 360, 0, 0);
    check("PFM_OFFSETINDENT moves the start indent", para_of(4, 4).dxStartIndent == 360 && x_at(3) == 24);
    ctrl_key('Z');
    check("Ctrl+Z undoes an indent", para_of(4, 4).dxStartIndent == 0 && x_at(3) == 0);
    /* a hanging indent and a right indent: the lines after the first start
     * dxOffset from it, and every line wraps before the right indent */
    host.bits |= TXTBIT_WORDWRAP;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_WORDWRAP, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)words);
    l1 = (LONG)msg(EM_LINEINDEX, 1, 0);
    set_sel(0, 0);
    set_indents(0, PFM_STARTINDENT | PFM_OFFSET, 0, 0, 720);
    check("a hanging indent: the first line at the left, the next 48 pixels in",
          x_at(0) == 0 && msg(EM_LINEINDEX, 1, 0) > 0 && x_at((LONG)msg(EM_LINEINDEX, 1, 0)) == 48);
    check("... the lines wrap sooner (narrower)", msg(EM_LINEINDEX, 2, 0) > 0 && msg(EM_LINEINDEX, 2, 0) < 2 * l1);
    x0 = x_at((LONG)msg(EM_LINEINDEX, 1, 0) - 1);
    set_indents(0, PFM_STARTINDENT | PFM_OFFSET | PFM_RIGHTINDENT, 0, 1440, 0);
    x1 = (LONG)msg(EM_LINEINDEX, 1, 0);
    check("a right indent: the first line wraps before it", x1 > 0 && x1 < l1 && x_at(x1 - 1) <= 240 - 96);
    (void)x0;
    set_indents(0, PFM_STARTINDENT | PFM_OFFSET | PFM_RIGHTINDENT, 0, 0, 0);
    host.bits &= ~TXTBIT_WORDWRAP;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_WORDWRAP, host.bits);
    /* the Text Object Model's paragraph: points, the left indent the lines
     * after the first's, the first line's from it */
    msg(WM_SETTEXT, 0, (LPARAM)L"ab\r\ncd");
    ts->lpVtbl->QueryInterface(ts, &iid_doc2_, (void **)&d);
    if (d) d->lpVtbl->Range2(d, 0, 0, &r);
    if (r) r->lpVtbl->GetPara(r, (void **)&para);
    if (para) {
        PSLOT(para, 35, HRESULT (STDMETHODCALLTYPE *)(void *, float, float, float))(para, 18.0f, 36.0f, 9.0f);   /* SetIndents */
        pf = para_of(0, 0);
        check("ITextPara.SetIndents(18, 36, 9): start 54 pt, offset -18 pt, right 9 pt",
              pf.dxStartIndent == 1080 && pf.dxOffset == -360 && pf.dxRightIndent == 180 && para_of(4, 4).dxStartIndent == 0);
        PSLOT(para, 11, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(para, &f1);   /* GetFirstLineIndent */
        PSLOT(para, 16, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(para, &f2);   /* GetLeftIndent */
        PSLOT(para, 33, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(para, &f3);   /* GetRightIndent */
        check("ITextPara.GetFirstLineIndent, GetLeftIndent, GetRightIndent", f1 == 18.0f && f2 == 36.0f && f3 == 9.0f);
        PSLOT(para, 0, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(para, (void **)&dup);   /* GetDuplicate */
        r->lpVtbl->SetEnd(r, 5);
        PSLOT(para, 16, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(para, &f2);
        check("... live: over both paragraphs the left indent is tomUndefined", f2 == (float)tomUndefined);
        PSLOT(para, 34, HRESULT (STDMETHODCALLTYPE *)(void *, float))(para, 4.5f);   /* SetRightIndent */
        check("ITextPara.SetRightIndent sets both", para_of(0, 0).dxRightIndent == 90 && para_of(4, 4).dxRightIndent == 90);
        r->lpVtbl->SetRange(r, 4, 4);
        if (dup) r->lpVtbl->SetPara(r, dup);
        pf = para_of(4, 4);
        check("ITextRange.SetPara applies a duplicate's indents", pf.dxStartIndent == 1080 && pf.dxOffset == -360 && pf.dxRightIndent == 180);
        if (dup) dup->lpVtbl->Release(dup);
        para->lpVtbl->Release(para);
    } else check("ITextRange.GetPara", 0);
    if (r) r->lpVtbl->Release(r);
    if (d) d->lpVtbl->Release(d);
    /* the Windows Runtime's: ParagraphFormat.SetIndents, LeftIndent */
    ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&doc);
    if (doc) WSLOT(doc, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32, void **))(doc, 0, 1, (void **)&wr);
    if (wr) WSLOT(wr, 13, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(wr, (void **)&wpf);   /* get_ParagraphFormat */
    if (wpf) {
        WSLOT(wpf, 46, HRESULT (STDMETHODCALLTYPE *)(void *, float, float, float))(wpf, 0.0f, 12.0f, 0.0f);   /* SetIndents */
        f2 = -1;
        WSLOT(wpf, 7, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(wpf, &f2);   /* get_LeftIndent */
        check("ITextParagraphFormat.SetIndents(0, 12, 0), LeftIndent 12", f2 == 12.0f && para_of(0, 0).dxStartIndent == 240 && x_at(0) == 16);
        wpf->lpVtbl->Release(wpf);
    } else check("ITextRange.ParagraphFormat", 0);
    if (wr) wr->lpVtbl->Release(wr);
    if (doc) doc->lpVtbl->Release(doc);
    set_sel(0, -1);
    set_indents(0, PFM_STARTINDENT | PFM_OFFSET | PFM_RIGHTINDENT, 0, 0, 0);
    /* plain text: one paragraph format; SPF_SETDEFAULT sets the default's */
    host.bits &= ~(TXTBIT_RICHTEXT | TXTBIT_MULTILINE);
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"ab");
    set_indents(SPF_SETDEFAULT, PFM_STARTINDENT, 300, 0, 0);
    check("plain text: SPF_SETDEFAULT's start indent", para_of(0, 0).dxStartIndent == 300 && x_at(0) == 20);
    set_indents(SPF_SETDEFAULT, PFM_STARTINDENT, 0, 0, 0);
    msg(WM_SETTEXT, 0, (LPARAM)L"");
    host.bits = bits;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE | TXTBIT_WORDWRAP, host.bits);
}

/* ---- paragraph spacing (XAML text input, part 10) ----------------------- */
static LRESULT set_spacing(WPARAM wp, DWORD mask, LONG before, LONG after, int rule, LONG line)
{
    PARAFORMAT2 pf;
    memset(&pf, 0, sizeof(pf));
    pf.pf.cbSize = sizeof(pf);
    pf.pf.dwMask = mask;
    pf.dySpaceBefore = before;
    pf.dySpaceAfter = after;
    pf.bLineSpacingRule = (BYTE)rule;
    pf.dyLineSpacing = line;
    return msg(EM_SETPARAFORMAT, wp, (LPARAM)&pf);
}
static PARAFORMAT2 para2_of(LONG a, LONG b)
{
    PARAFORMAT2 pf;
    memset(&pf, 0, sizeof(pf));
    pf.pf.cbSize = sizeof(pf);
    set_sel(a, b);
    msg(EM_GETPARAFORMAT, 0, (LPARAM)&pf);
    return pf;
}
static LONG y_at(LONG cp)
{
    POINTL pt = {-1, -1};
    msg(EM_POSFROMCHAR, (WPARAM)&pt, cp);
    return pt.y;
}
static LONG text_height(void)
{
    LONG w = BW, h = 0;
    ts->lpVtbl->TxGetNaturalSize(ts, DVASPECT_CONTENT, 0, 0, 0, TXTNS_FITTOCONTENT, 0, &w, &h);
    return h;
}
static int topmost_dark(void)                     /* (-1: none) */
{
    int x, y;
    for (y = 0; y < BH; y++)
        for (x = 0; x < BW; x++) {
            DWORD p = bits_of[y * BW + x];
            if (((p >> 16) & 0xff) < 128 && ((p >> 8) & 0xff) < 128 && (p & 0xff) < 128) return y;
        }
    return -1;
}
static void spacing(HDC dc)
{
    static const IID iid_doc2_ = NOVA_IID_ITextDocument2;
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    const DWORD all = PFM_SPACEBEFORE | PFM_SPACEAFTER | PFM_LINESPACING;
    DWORD bits = host.bits;
    ITextDocument2 *d = 0;
    ITextRange2 *r = 0;
    IUnknown *para = 0, *dup = 0, *doc = 0, *wr = 0, *wpf = 0;
    PARAFORMAT2 pf;
    float f1 = -1, f2 = -1;
    LONG lineh, v = -1;
    INT32 rule = -1;
    int top;

    host.client.bottom = 200;                     /* (room for the spaced lines: no scrolling) */
    host.bits |= TXTBIT_RICHTEXT | TXTBIT_MULTILINE;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"ab\r\ncd");
    lineh = y_at(3);
    pf = para2_of(0, 0);
    check("paragraphs have no spacing by default (PARAFORMAT2)", (pf.pf.dwMask & all) == all &&
          !pf.dySpaceBefore && !pf.dySpaceAfter && !pf.bLineSpacingRule && !pf.dyLineSpacing && lineh > 8);
    check("... and the text is two lines high", text_height() == 2 * lineh);
    set_sel(1, 1);
    check("EM_SETPARAFORMAT(PFM_SPACEAFTER) spaces after the caret's paragraph", set_spacing(0, PFM_SPACEAFTER, 0, 300, 0, 0) != 0);
    check("... 15 points: the next paragraph 20 pixels lower", y_at(0) == 0 && y_at(3) == lineh + 20);
    set_sel(4, 4);
    set_spacing(0, PFM_SPACEBEFORE, 150, 0, 0, 0);
    check("PFM_SPACEBEFORE: 10 pixels more above the next", y_at(3) == lineh + 30 && text_height() == 2 * lineh + 30);
    pf = para2_of(4, 4);
    check("EM_GETPARAFORMAT: its space before and after", (pf.pf.dwMask & all) == all && pf.dySpaceBefore == 150 && !pf.dySpaceAfter);
    pf = para2_of(0, 5);
    check("... over both: the spaces undefined, the line spacing the same",
          !(pf.pf.dwMask & (PFM_SPACEBEFORE | PFM_SPACEAFTER)) && (pf.pf.dwMask & PFM_LINESPACING));
    ctrl_key('Z');
    check("Ctrl+Z undoes it", y_at(3) == lineh + 20);
    set_sel(0, -1);
    set_spacing(0, all, 0, 0, 0, 0);
    check("... and spacing them both none", y_at(3) == lineh && text_height() == 2 * lineh);
    /* the line spacing: single, one and a half, double, at least, exactly
     * and multiple; what a line gains goes above it */
    set_sel(4, 4);
    set_spacing(0, PFM_LINESPACING, 0, 0, 2, 0);
    check("double line spacing: the line twice as high, its text at the bottom",
          y_at(3) == 2 * lineh && text_height() == 3 * lineh && para2_of(4, 4).bLineSpacingRule == 2);
    set_sel(4, 4);
    set_spacing(0, PFM_LINESPACING, 0, 0, 5, 30);
    check("multiple (dyLineSpacing 30: one and a half lines)", y_at(3) == lineh + (lineh * 30 + 10) / 20 - lineh);
    set_sel(0, 0);
    set_spacing(0, PFM_LINESPACING, 0, 0, 4, 600);
    check("exactly 30 points: the first line 40 pixels high", y_at(0) == 40 - lineh && y_at(4) >= 40);
    set_sel(0, 0);
    set_spacing(0, PFM_LINESPACING, 0, 0, 3, 15);
    check("at least 0.75 points: no lower than single", y_at(0) == 0);
    check("a rule past 5 is refused", set_spacing(0, PFM_LINESPACING, 0, 0, 6, 0) == 0);
    set_sel(0, -1);
    set_spacing(0, all, 0, 0, 0, 0);
    /* drawn: a space before moves the text down */
    set_sel(0, 0);
    set_spacing(0, PFM_SPACEBEFORE, 180, 0, 0, 0);
    set_sel(0, 0);
    draw(dc);
    top = topmost_dark();
    check("TxDraw: 9 points before the first paragraph, its text 12 pixels down", top >= 12 && top < BH);
    check("... the caret with it", host.caret.y == 12);
    set_sel(0, -1);
    set_spacing(0, all, 0, 0, 0, 0);
    /* the Text Object Model's: points, and TOM's line spacing rules */
    ts->lpVtbl->QueryInterface(ts, &iid_doc2_, (void **)&d);
    if (d) d->lpVtbl->Range2(d, 0, 0, &r);
    if (r) r->lpVtbl->GetPara(r, (void **)&para);
    if (para) {
        PSLOT(para, 40, HRESULT (STDMETHODCALLTYPE *)(void *, float))(para, 6.0f);   /* SetSpaceBefore */
        PSLOT(para, 38, HRESULT (STDMETHODCALLTYPE *)(void *, float))(para, 3.0f);   /* SetSpaceAfter */
        PSLOT(para, 36, HRESULT (STDMETHODCALLTYPE *)(void *, LONG, float))(para, 4, 24.0f);   /* SetLineSpacing(tomLineSpaceExactly, 24) */
        pf = para2_of(0, 0);
        check("ITextPara.SetSpaceBefore(6), SetSpaceAfter(3), SetLineSpacing(exactly, 24)",
              pf.dySpaceBefore == 120 && pf.dySpaceAfter == 60 && pf.bLineSpacingRule == 4 && pf.dyLineSpacing == 480 &&
              !para2_of(4, 4).dySpaceBefore);
        PSLOT(para, 39, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(para, &f1);   /* GetSpaceBefore */
        PSLOT(para, 37, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(para, &f2);   /* GetSpaceAfter */
        check("ITextPara.GetSpaceBefore, GetSpaceAfter", f1 == 6.0f && f2 == 3.0f);
        PSLOT(para, 18, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(para, &v);     /* GetLineSpacingRule */
        PSLOT(para, 17, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(para, &f1);   /* GetLineSpacing */
        check("ITextPara.GetLineSpacingRule, GetLineSpacing", v == 4 && f1 == 24.0f);
        PSLOT(para, 0, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(para, (void **)&dup);   /* GetDuplicate */
        r->lpVtbl->SetEnd(r, 5);
        PSLOT(para, 39, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(para, &f1);
        check("... live: over both paragraphs the space before is tomUndefined", f1 == (float)tomUndefined);
        PSLOT(para, 36, HRESULT (STDMETHODCALLTYPE *)(void *, LONG, float))(para, 6, 200.0f);   /* (tomLineSpacePercent) */
        check("SetLineSpacing(tomLineSpacePercent, 200): a multiple, both paragraphs",
              para2_of(0, 0).bLineSpacingRule == 5 && para2_of(0, 0).dyLineSpacing == 40 && para2_of(4, 4).dyLineSpacing == 40);
        r->lpVtbl->SetRange(r, 4, 4);
        if (dup) r->lpVtbl->SetPara(r, dup);
        pf = para2_of(4, 4);
        check("ITextRange.SetPara applies a duplicate's spacing", pf.dySpaceBefore == 120 && pf.bLineSpacingRule == 4 && pf.dyLineSpacing == 480);
        if (dup) dup->lpVtbl->Release(dup);
        para->lpVtbl->Release(para);
    } else check("ITextRange.GetPara", 0);
    if (r) r->lpVtbl->Release(r);
    if (d) d->lpVtbl->Release(d);
    set_sel(0, -1);
    set_spacing(0, all, 0, 0, 0, 0);
    /* the Windows Runtime's: ParagraphFormat.SetLineSpacing, SpaceAfter */
    ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&doc);
    if (doc) WSLOT(doc, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32, void **))(doc, 0, 1, (void **)&wr);
    if (wr) WSLOT(wr, 13, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(wr, (void **)&wpf);   /* get_ParagraphFormat */
    if (wpf) {
        WSLOT(wpf, 47, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, float))(wpf, 3, 0.0f);   /* SetLineSpacing(Double) */
        WSLOT(wpf, 33, HRESULT (STDMETHODCALLTYPE *)(void *, float))(wpf, 4.5f);              /* put_SpaceAfter */
        WSLOT(wpf, 9, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wpf, &rule);            /* get_LineSpacingRule */
        f1 = f2 = -1;
        WSLOT(wpf, 8, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(wpf, &f1);              /* get_LineSpacing */
        WSLOT(wpf, 32, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(wpf, &f2);             /* get_SpaceAfter */
        pf = para2_of(0, 0);
        check("ITextParagraphFormat.SetLineSpacing(Double), SpaceAfter 4.5",
              rule == 3 && f1 == 2.0f && f2 == 4.5f && pf.bLineSpacingRule == 2 && pf.dySpaceAfter == 90);
        wpf->lpVtbl->Release(wpf);
    } else check("ITextRange.ParagraphFormat", 0);
    if (wr) wr->lpVtbl->Release(wr);
    if (doc) doc->lpVtbl->Release(doc);
    set_sel(0, -1);
    set_spacing(0, all, 0, 0, 0, 0);
    /* plain text: the host's PARAFORMAT2 (XAML's TextBoxView answers one) */
    host.bits &= ~(TXTBIT_RICHTEXT | TXTBIT_MULTILINE);
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"ab");
    host.pf2.pf.cbSize = sizeof(PARAFORMAT2);
    host.pf2.pf.dwMask = PFM_SPACEBEFORE;
    host.pf2.dySpaceBefore = 150;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_PARAFORMATCHANGE, TXTBIT_PARAFORMATCHANGE);
    check("plain text: the host's TxGetParaFormat space before", y_at(0) == 10 && para2_of(0, 0).dySpaceBefore == 150);
    host.pf2.dySpaceBefore = 0;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_PARAFORMATCHANGE, TXTBIT_PARAFORMATCHANGE);
    host.pf2.pf.dwMask = 0;
    host.pf2.pf.cbSize = sizeof(PARAFORMAT);
    msg(WM_SETTEXT, 0, (LPARAM)L"");
    host.client.bottom = BH;
    host.bits = bits;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
}

/* ---- fonts of their own sizes and faces (XAML text input, part 9) ------- */
static CHARFORMAT2W format_of(LONG a, LONG b)
{
    CHARFORMAT2W cf;
    memset(&cf, 0, sizeof(cf));
    cf.cf.cbSize = sizeof(cf);
    set_sel(a, b);
    msg(EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    return cf;
}
static LRESULT set_font(LONG a, LONG b, DWORD mask, LONG twips, const WCHAR *face)
{
    CHARFORMAT2W cf;
    memset(&cf, 0, sizeof(cf));
    cf.cf.cbSize = sizeof(cf);
    cf.cf.dwMask = mask;
    cf.cf.yHeight = twips;
    if (face) wcscpy(cf.cf.szFaceName, face);
    set_sel(a, b);
    return msg(EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
}
static void fonts(HDC dc)
{
    static const IID iid_doc2_ = NOVA_IID_ITextDocument2;
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    DWORD bits = host.bits;
    ITextDocument2 *d = 0;
    ITextRange2 *r = 0;
    IUnknown *font = 0, *doc = 0, *wr = 0, *wcf = 0;
    CHARFORMAT2W cf;
    LONG y1, y2, w = 0, h = 0, h2 = 0, smallh, bigh;
    float sz = -1;
    BSTR name = 0;
    HSTRING hs = 0;
    int dark;

    host.client.bottom = 100;                     /* (room for both lines: no scrolling) */
    host.bits |= TXTBIT_RICHTEXT | TXTBIT_MULTILINE;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"ab\r\ncd");
    y1 = y_at(3);
    ts->lpVtbl->TxGetNaturalSize(ts, DVASPECT_CONTENT, 0, 0, 0, TXTNS_FITTOCONTENT, 0, &w, &h);
    check("two lines of the default font, one height", y1 > 8 && h == 2 * y1);
    set_sel(0, 0);
    draw(dc);
    dark = count_dark();
    cf = format_of(0, 2);
    check("EM_GETCHARFORMAT: the default's size and face", (cf.cf.dwMask & (CFM_SIZE | CFM_FACE)) == (CFM_SIZE | CFM_FACE)
          && cf.cf.yHeight == 180 && !wcscmp(cf.cf.szFaceName, L"Segoe UI"));
    check("EM_SETCHARFORMAT(CFM_SIZE) 18 points on \"ab\"", set_font(0, 2, CFM_SIZE, 360, 0) != 0);
    cf = format_of(0, 2);
    check("... EM_GETCHARFORMAT gives it", (cf.cf.dwMask & CFM_SIZE) && cf.cf.yHeight == 360);
    cf = format_of(3, 5);
    check("... \"cd\" keeps the default's", (cf.cf.dwMask & CFM_SIZE) && cf.cf.yHeight == 180);
    cf = format_of(0, 5);
    check("... over both: the size undefined (CFM_SIZE clear), the face the same", !(cf.cf.dwMask & CFM_SIZE) && (cf.cf.dwMask & CFM_FACE));
    y2 = y_at(3);
    check("the first line is as tall as its bigger font: the second moves down", y2 >= 2 * y1 - 4 && y2 <= 2 * y1 + 6);
    ts->lpVtbl->TxGetNaturalSize(ts, DVASPECT_CONTENT, 0, 0, 0, TXTNS_FITTOCONTENT, 0, &w, &h2);
    if (h2 != y2 + y1) printf("  natural height %ld\n", (long)h2);
    check("TxGetNaturalSize: the lines' heights added up", h2 == y2 + y1);
    set_sel(0, 0);
    draw(dc);
    check("the bigger characters are drawn bigger", count_dark() > dark + 20);
    msg(WM_SETFOCUS, 0, 0);
    set_sel(1, 1);
    bigh = host.careth;
    set_sel(4, 4);
    smallh = host.careth;
    if (bigh != y2 || smallh != y1 || host.caret.y != y2) printf("  carets %ld %ld at %ld\n", (long)bigh, (long)smallh, (long)host.caret.y);
    check("the caret is as tall as its line", bigh == y2 && smallh == y1 && host.caret.y == y2);
    msg(WM_KILLFOCUS, 0, 0);
    check("EM_CHARFROMPOS in the second line, below the first's height", msg(EM_CHARFROMPOS, 0, (LPARAM)&(POINTL){1, y2 + 2}) == 3);
    set_sel(2, 2);
    type(L"Z");
    check("typing after \"ab\": the bigger size", text_is(L"abZ\rcd") && format_of(2, 3).cf.yHeight == 360);
    ctrl_key('Z');
    check("Ctrl+Z", text_is(L"ab\rcd"));
    set_font(0, 2, CFM_SIZE, 180, 0);
    check("back to the default's size: one height again", y_at(3) == y1);
    check("EM_SETCHARFORMAT(CFM_FACE) on \"cd\"", set_font(3, 5, CFM_FACE, 0, L"Courier New") != 0);
    cf = format_of(3, 5);
    check("... EM_GETCHARFORMAT gives its face", (cf.cf.dwMask & CFM_FACE) && !wcscmp(cf.cf.szFaceName, L"Courier New"));
    cf = format_of(0, 5);
    check("... over both: the face undefined (CFM_FACE clear)", !(cf.cf.dwMask & CFM_FACE) && (cf.cf.dwMask & CFM_SIZE));
    ctrl_key('Z');
    check("Ctrl+Z undoes a face", !wcscmp(format_of(3, 5).cf.szFaceName, L"Segoe UI"));
    /* the Text Object Model's font: Get/SetSize in points, Get/SetName */
    ts->lpVtbl->QueryInterface(ts, &iid_doc2_, (void **)&d);
    if (d) d->lpVtbl->Range2(d, 3, 5, &r);
    if (r) r->lpVtbl->GetFont(r, (void **)&font);
    if (font) {
        FSLOT(font, 40, HRESULT (STDMETHODCALLTYPE *)(void *, float))(font, 24.0f);   /* SetSize */
        FSLOT(font, 39, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(font, &sz);   /* GetSize */
        check("ITextFont.SetSize(24), GetSize", sz == 24.0f && format_of(3, 5).cf.yHeight == 480 && format_of(0, 2).cf.yHeight == 180);
        check("... the first line keeps its height", y_at(3) == y1 && y_at(5) == y1);
        FSLOT(font, 30, HRESULT (STDMETHODCALLTYPE *)(void *, BSTR))(font, L"Consolas");   /* SetName */
        FSLOT(font, 29, HRESULT (STDMETHODCALLTYPE *)(void *, BSTR *))(font, &name);       /* GetName */
        check("ITextFont.SetName, GetName", name && !wcscmp(name, L"Consolas") && !wcscmp(format_of(3, 5).cf.szFaceName, L"Consolas"));
        SysFreeString(name);
        name = 0;
        r->lpVtbl->SetRange(r, 0, 5);
        sz = 0;
        FSLOT(font, 39, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(font, &sz);
        FSLOT(font, 29, HRESULT (STDMETHODCALLTYPE *)(void *, BSTR *))(font, &name);
        check("... live: over both lines the size is tomUndefined and the name empty", sz == (float)tomUndefined && name && !name[0]);
        SysFreeString(name);
        check("ITextFont.SetSize(0) is refused", FSLOT(font, 40, HRESULT (STDMETHODCALLTYPE *)(void *, float))(font, 0.0f) == E_INVALIDARG);
        font->lpVtbl->Release(font);
    } else check("ITextRange.GetFont", 0);
    if (r) r->lpVtbl->Release(r);
    if (d) d->lpVtbl->Release(d);
    /* the Windows Runtime's: ITextCharacterFormat.Size and Name */
    ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&doc);
    if (doc) WSLOT(doc, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32, void **))(doc, 0, 2, (void **)&wr);
    if (wr) WSLOT(wr, 2, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(wr, (void **)&wcf);   /* get_CharacterFormat */
    if (wcf && p_hcreate) {
        sz = 0;
        WSLOT(wcf, 30, HRESULT (STDMETHODCALLTYPE *)(void *, float))(wcf, 15.0f);               /* put_Size */
        WSLOT(wcf, 29, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(wcf, &sz);               /* get_Size */
        check("ITextCharacterFormat.Size = 15", sz == 15.0f && format_of(0, 2).cf.yHeight == 300);
        p_hcreate(L"Georgia", 7, &hs);
        WSLOT(wcf, 22, HRESULT (STDMETHODCALLTYPE *)(void *, HSTRING))(wcf, hs);                /* put_Name */
        p_hdelete(hs);
        hs = 0;
        WSLOT(wcf, 21, HRESULT (STDMETHODCALLTYPE *)(void *, HSTRING *))(wcf, &hs);             /* get_Name */
        check("ITextCharacterFormat.Name = Georgia", hs && !wcscmp(p_hbuffer(hs, 0), L"Georgia")
              && !wcscmp(format_of(0, 2).cf.szFaceName, L"Georgia"));
        if (hs) p_hdelete(hs);
        wcf->lpVtbl->Release(wcf);
    } else check("ITextRange.CharacterFormat", 0);
    if (wr) wr->lpVtbl->Release(wr);
    if (doc) doc->lpVtbl->Release(doc);
    /* plain text: one format, so a selection's size is the whole text's */
    host.bits &= ~TXTBIT_RICHTEXT;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"ab\r\ncd");
    set_font(0, 1, CFM_SIZE, 360, 0);
    check("plain text: a selection's size is every line's", format_of(4, 5).cf.yHeight == 360 && y_at(3) >= 2 * y1 - 4);
    set_font(0, 1, CFM_SIZE, 180, 0);
    check("... and back", y_at(3) == y1);
    msg(WM_SETTEXT, 0, (LPARAM)L"");
    host.client.bottom = BH;
    host.bits = bits;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
}

/* ---- the highlight behind the text (XAML text input, part 11) ---------- */
#define tomAutoColor_ (-9999997)
static LRESULT set_back(WPARAM wp, LONG a, LONG b, DWORD effects, COLORREF c)
{
    CHARFORMAT2W cf;
    memset(&cf, 0, sizeof(cf));
    cf.cf.cbSize = sizeof(cf);
    cf.cf.dwMask = CFM_BACKCOLOR;
    cf.cf.dwEffects = effects;
    cf.crBackColor = c;
    set_sel(a, b);
    return msg(EM_SETCHARFORMAT, wp, (LPARAM)&cf);
}
static void highlights(HDC dc)
{
    static const IID iid_doc2_ = NOVA_IID_ITextDocument2;
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    DWORD bits = host.bits;
    ITextDocument2 *d = 0;
    ITextRange2 *r = 0;
    IUnknown *font = 0, *doc = 0, *wr = 0, *wcf = 0;
    CHARFORMAT2W cf;
    CHARFORMATW small;
    LONG v = 0;
    int yellow;
    struct { BYTE A, R, G, B; } col;

    host.bits |= TXTBIT_RICHTEXT;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"plain marked plain");
    set_sel(0, 0);
    draw(dc);
    check("rich text: no highlight before one is set", count_pixels(0xffff00) == 0);
    cf = format_of(0, 5);
    check("EM_GETCHARFORMAT: no highlight (CFM_BACKCOLOR with CFE_AUTOBACKCOLOR)",
          (cf.cf.dwMask & CFM_BACKCOLOR) && (cf.cf.dwEffects & CFE_AUTOBACKCOLOR));
    check("EM_SETCHARFORMAT(SCF_SELECTION) crBackColor on \"marked\"", set_back(SCF_SELECTION, 6, 12, 0, RGB(255, 255, 0)) != 0);
    set_sel(0, 0);
    draw(dc);
    yellow = count_pixels(0xffff00);
    check("\"marked\" is drawn on yellow, the whole line tall", yellow > 6 * 8 * 4);
    check("... with its text over it", count_dark() > 10);
    cf = format_of(6, 12);
    check("EM_GETCHARFORMAT gives the highlight",
          (cf.cf.dwMask & CFM_BACKCOLOR) && !(cf.cf.dwEffects & CFE_AUTOBACKCOLOR) && cf.crBackColor == RGB(255, 255, 0));
    cf = format_of(0, 12);
    check("... over plain and marked text: undefined (CFM_BACKCOLOR clear)", !(cf.cf.dwMask & CFM_BACKCOLOR) && (cf.cf.dwMask & CFM_BOLD));
    memset(&small, 0, sizeof(small));             /* (a CHARFORMAT has no crBackColor) */
    small.cbSize = sizeof(small);
    small.dwMask = CFM_BACKCOLOR | CFM_BOLD;
    small.dwEffects = CFE_BOLD;
    set_sel(13, 18);
    msg(EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&small);
    cf = format_of(13, 18);
    check("a CHARFORMAT's CFM_BACKCOLOR is not read", (cf.cf.dwEffects & CFE_BOLD) && (cf.cf.dwEffects & CFE_AUTOBACKCOLOR));
    memset(&small, 0, sizeof(small));
    small.cbSize = sizeof(small);
    set_sel(6, 12);
    msg(EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&small);
    check("... nor given in one", !(small.dwMask & CFM_BACKCOLOR) && (small.dwMask & CFM_BOLD));
    ctrl_key('Z');
    ctrl_key('Z');
    set_sel(0, 0);
    draw(dc);
    check("Ctrl+Z undoes the highlight", count_pixels(0xffff00) == 0);
    ctrl_key('Y');
    set_sel(0, 0);
    draw(dc);
    check("Ctrl+Y puts it back", count_pixels(0xffff00) == yellow);
    set_sel(12, 12);
    type(L"!");
    check("typed after \"marked\": highlighted too", format_of(12, 13).crBackColor == RGB(255, 255, 0)
          && !(format_of(12, 13).cf.dwEffects & CFE_AUTOBACKCOLOR));
    /* the Text Object Model's ITextFont.Get/SetBackColor */
    ts->lpVtbl->QueryInterface(ts, &iid_doc2_, (void **)&d);
    if (d) d->lpVtbl->Range2(d, 0, 5, &r);        /* the first "plain" */
    if (r) r->lpVtbl->GetFont(r, (void **)&font);
    if (font) {
        FSLOT(font, 11, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);          /* GetBackColor */
        check("ITextFont.GetBackColor: tomAutoColor", v == tomAutoColor_);
        FSLOT(font, 12, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(font, RGB(0, 255, 255));   /* SetBackColor */
        FSLOT(font, 11, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);
        cf = format_of(0, 5);
        check("ITextFont.SetBackColor highlights the range", v == RGB(0, 255, 255) && cf.crBackColor == RGB(0, 255, 255)
              && !(cf.cf.dwEffects & CFE_AUTOBACKCOLOR));
        r->lpVtbl->SetEnd(r, 13);                 /* ("plain marked!") */
        FSLOT(font, 11, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);
        check("... live: over two highlights, tomUndefined", v == tomUndefined);
        FSLOT(font, 12, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(font, tomAutoColor_);
        set_sel(0, 0);
        draw(dc);
        check("SetBackColor(tomAutoColor) takes both away", count_pixels(0xffff00) == 0 && count_pixels(0x00ffff) == 0
              && (format_of(0, 13).cf.dwEffects & CFE_AUTOBACKCOLOR));
        font->lpVtbl->Release(font);
    } else check("ITextRange.GetFont", 0);
    if (r) r->lpVtbl->Release(r);
    if (d) d->lpVtbl->Release(d);
    /* the Windows Runtime's ITextCharacterFormat.BackgroundColor */
    ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&doc);
    if (doc) WSLOT(doc, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32, void **))(doc, 6, 12, (void **)&wr);
    if (wr) WSLOT(wr, 2, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(wr, (void **)&wcf);   /* get_CharacterFormat */
    if (wcf) {
        memset(&col, 0xcc, sizeof(col));
        WSLOT(wcf, 2, HRESULT (STDMETHODCALLTYPE *)(void *, typeof(col) *))(wcf, &col);         /* get_BackgroundColor */
        check("ITextCharacterFormat.BackgroundColor: transparent when none", col.A == 0);
        col.A = 255; col.R = 255; col.G = 255; col.B = 0;
        WSLOT(wcf, 3, HRESULT (STDMETHODCALLTYPE *)(void *, typeof(col)))(wcf, col);           /* put_BackgroundColor */
        memset(&col, 0, sizeof(col));
        WSLOT(wcf, 2, HRESULT (STDMETHODCALLTYPE *)(void *, typeof(col) *))(wcf, &col);
        set_sel(0, 0);
        draw(dc);
        check("ITextCharacterFormat.BackgroundColor = Yellow highlights the range",
              col.A == 255 && col.R == 255 && col.G == 255 && col.B == 0 && count_pixels(0xffff00) > 6 * 8 * 4);
        memset(&col, 0, sizeof(col));
        WSLOT(wcf, 3, HRESULT (STDMETHODCALLTYPE *)(void *, typeof(col)))(wcf, col);
        check("... and Transparent takes it away", format_of(6, 12).cf.dwEffects & CFE_AUTOBACKCOLOR);
        wcf->lpVtbl->Release(wcf);
    } else check("ITextRange.CharacterFormat", 0);
    if (wr) wr->lpVtbl->Release(wr);
    if (doc) doc->lpVtbl->Release(doc);
    /* the default format's (SCF_DEFAULT): all the text's, plain text's too */
    host.bits &= ~TXTBIT_RICHTEXT;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"plain");
    set_back(SCF_DEFAULT, 0, 0, 0, RGB(255, 255, 0));
    set_sel(0, 0);
    draw(dc);
    check("plain text: the default format's highlight", count_pixels(0xffff00) > 5 * 8 * 4);
    set_back(SCF_DEFAULT, 0, 0, CFE_AUTOBACKCOLOR, 0);
    set_sel(0, 0);
    draw(dc);
    check("... and none again", count_pixels(0xffff00) == 0);
    msg(WM_SETTEXT, 0, (LPARAM)L"");
    host.bits = bits;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
}

/* ---- superscript and subscript (XAML text input, part 16) -------------- */
static int dark_span(int x0, int x1, int *top, int *bottom)   /* (the first and last rows with a dark pixel in columns [x0, x1)) */
{
    int x, y, any = 0;
    *top = BH;
    *bottom = -1;
    for (y = 0; y < BH; y++)
        for (x = x0 < 0 ? 0 : x0; x < x1 && x < BW; x++) {
            DWORD p = bits_of[y * BW + x];
            if (((p >> 16) & 0xff) < 128 && ((p >> 8) & 0xff) < 128 && (p & 0xff) < 128) {
                if (y < *top) *top = y;
                if (y > *bottom) *bottom = y;
                any = 1;
            }
        }
    return any;
}
static void scripts(HDC dc)
{
    static const IID iid_doc2_ = NOVA_IID_ITextDocument2;
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    DWORD bits = host.bits;
    ITextDocument2 *d = 0;
    ITextRange2 *r = 0;
    IUnknown *font = 0, *doc = 0, *wr = 0, *wcf = 0;
    CHARFORMAT2W cf;
    LONG v = 0, w0, w1;
    INT32 sup = -1, sb = -1;
    int t0, b0, t1, b1;

    host.bits |= TXTBIT_RICHTEXT;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"xxx");
    set_font(0, 3, CFM_SIZE, 280, 0);              /* (14 points: room to see it move) */
    w0 = x_at(2) - x_at(1);
    cf = format_of(0, 3);
    check("EM_GETCHARFORMAT: neither (CFM_SUBSCRIPT, neither CFE_ bit)",
          (cf.cf.dwMask & CFM_SUBSCRIPT) == CFM_SUBSCRIPT && !(cf.cf.dwEffects & CFM_SUBSCRIPT));
    check("EM_SETCHARFORMAT(CFM_SUPERSCRIPT, CFE_SUPERSCRIPT) on the middle x",
          set_format(1, 2, CFM_SUPERSCRIPT, CFE_SUPERSCRIPT, 0) != 0);
    cf = format_of(1, 2);
    check("EM_GETCHARFORMAT gives it", (cf.cf.dwMask & CFM_SUBSCRIPT) == CFM_SUBSCRIPT &&
          (cf.cf.dwEffects & CFM_SUBSCRIPT) == CFE_SUPERSCRIPT && cf.cf.yHeight == 280);
    check("... undefined over text that differs", !(format_of(0, 3).cf.dwMask & CFM_SUBSCRIPT));
    w1 = x_at(2) - x_at(1);
    check("a superscript is narrower: two thirds the size", w1 > 0 && w1 < w0);
    set_sel(0, 0);
    draw(dc);
    if (dark_span(x_at(0), x_at(1), &t0, &b0) && dark_span(x_at(1), x_at(2), &t1, &b1))
        check("... drawn above the baseline, its top about the text's", b1 < b0 - 2 && t1 <= t0 + 1);
    else check("... drawn above the baseline, its top about the text's", 0);
    set_format(1, 2, CFM_SUBSCRIPT, CFE_SUBSCRIPT, 0);
    cf = format_of(1, 2);
    check("CFE_SUBSCRIPT: subscript, no longer superscript", (cf.cf.dwEffects & CFM_SUBSCRIPT) == CFE_SUBSCRIPT);
    set_sel(0, 0);
    draw(dc);
    if (dark_span(x_at(0), x_at(1), &t0, &b0) && dark_span(x_at(1), x_at(2), &t1, &b1))
        check("... drawn below the baseline", b1 > b0 + 1 && t1 > t0);
    else check("... drawn below the baseline", 0);
    ctrl_key('Z');
    check("Ctrl+Z undoes it: superscript again", (format_of(1, 2).cf.dwEffects & CFM_SUBSCRIPT) == CFE_SUPERSCRIPT);
    set_sel(2, 2);
    type(L"2");
    check("typing after it takes it", (format_of(2, 3).cf.dwEffects & CFM_SUBSCRIPT) == CFE_SUPERSCRIPT);
    ctrl_key('Z');
    set_format(1, 2, CFM_SUPERSCRIPT, 0, 0);
    check("CFM_SUPERSCRIPT with no effect: neither", !(format_of(0, 3).cf.dwEffects & CFM_SUBSCRIPT) &&
          x_at(2) - x_at(1) == w0);
    /* the Text Object Model's: ITextFont's Get/SetSuperscript and Get/SetSubscript */
    ts->lpVtbl->QueryInterface(ts, &iid_doc2_, (void **)&d);
    if (d) d->lpVtbl->Range2(d, 1, 2, &r);
    if (r) r->lpVtbl->GetFont(r, (void **)&font);
    if (font) {
        FSLOT(font, 50, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(font, tomTrue);    /* SetSuperscript */
        FSLOT(font, 49, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);       /* GetSuperscript */
        check("ITextFont.SetSuperscript, GetSuperscript", v == tomTrue && (format_of(1, 2).cf.dwEffects & CFE_SUPERSCRIPT));
        FSLOT(font, 48, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(font, tomTrue);    /* SetSubscript */
        v = 0;
        FSLOT(font, 49, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);
        check("... SetSubscript turns superscript off", v == tomFalse && (format_of(1, 2).cf.dwEffects & CFM_SUBSCRIPT) == CFE_SUBSCRIPT);
        FSLOT(font, 48, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(font, tomToggle);
        v = 0;
        FSLOT(font, 47, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);       /* GetSubscript */
        check("... tomToggle: off", v == tomFalse && !(format_of(1, 2).cf.dwEffects & CFM_SUBSCRIPT));
        r->lpVtbl->SetRange(r, 0, 2);
        FSLOT(font, 50, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(font, tomTrue);
        r->lpVtbl->SetRange(r, 1, 3);
        v = 0;
        FSLOT(font, 49, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);
        check("... live: over text that differs, tomUndefined", v == tomUndefined);
        font->lpVtbl->Release(font);
    } else check("ITextRange.GetFont", 0);
    if (r) r->lpVtbl->Release(r);
    if (d) d->lpVtbl->Release(d);
    /* the Windows Runtime's: CharacterFormat.Superscript and Subscript (FormatEffect) */
    set_format(0, 3, CFM_SUBSCRIPT, 0, 0);
    ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&doc);
    if (doc) WSLOT(doc, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32, void **))(doc, 1, 2, (void **)&wr);
    if (wr) WSLOT(wr, 2, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(wr, (void **)&wcf);   /* get_CharacterFormat */
    if (wcf) {
        WSLOT(wcf, 40, HRESULT (STDMETHODCALLTYPE *)(void *, INT32))(wcf, 1);        /* put_Superscript(On) */
        WSLOT(wcf, 39, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wcf, &sup);   /* get_Superscript */
        WSLOT(wcf, 37, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wcf, &sb);    /* get_Subscript */
        check("ITextCharacterFormat: Superscript On, Subscript Off", sup == 1 && sb == 0 &&
              (format_of(1, 2).cf.dwEffects & CFM_SUBSCRIPT) == CFE_SUPERSCRIPT);
        WSLOT(wcf, 38, HRESULT (STDMETHODCALLTYPE *)(void *, INT32))(wcf, 1);        /* put_Subscript(On) */
        WSLOT(wcf, 39, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wcf, &sup);
        WSLOT(wcf, 37, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wcf, &sb);
        check("... Subscript On turns Superscript Off", sup == 0 && sb == 1);
        WSLOT(wcf, 38, HRESULT (STDMETHODCALLTYPE *)(void *, INT32))(wcf, 0);        /* put_Subscript(Off) */
        check("... Subscript Off: neither", !(format_of(1, 2).cf.dwEffects & CFM_SUBSCRIPT));
        wcf->lpVtbl->Release(wcf);
    } else check("ITextRange.CharacterFormat", 0);
    if (wr) wr->lpVtbl->Release(wr);
    if (doc) doc->lpVtbl->Release(doc);
    msg(WM_SETTEXT, 0, (LPARAM)L"");
    host.bits = bits;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
}

/* ---- all caps and small caps (XAML text input, part 17) ----------------- */
static void ctrl_shift_key(UINT vk)
{
    BYTE keys[256];
    GetKeyboardState(keys);
    keys[VK_CONTROL] = keys[VK_SHIFT] = 0x80;
    SetKeyboardState(keys);
    key(vk);
    keys[VK_CONTROL] = keys[VK_SHIFT] = 0;
    SetKeyboardState(keys);
}
static void caps(HDC dc)
{
    static const IID iid_doc2_ = NOVA_IID_ITextDocument2;
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    DWORD bits = host.bits;
    ITextDocument2 *d = 0;
    ITextRange2 *r = 0;
    IUnknown *font = 0, *doc = 0, *wr = 0, *wcf = 0;
    CHARFORMAT2W cf;
    WCHAR buf[8];
    LONG v = 0, wx, wX, w1;
    INT32 ac = -1, sc = -1;
    int t0 = -1, b0, t1, b1, t2, b2;

    host.bits |= TXTBIT_RICHTEXT;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"xxX");
    set_font(0, 3, CFM_SIZE, 280, 0);              /* (14 points: room to tell them apart) */
    set_sel(0, 0);
    draw(dc);
    dark_span(x_at(1), x_at(2), &t0, &b0);        /* (the lowercase x's top: below the X's) */
    wx = x_at(2) - x_at(1);
    wX = x_at(3) - x_at(2);
    cf = format_of(0, 3);
    check("EM_GETCHARFORMAT: CFM_ALLCAPS and CFM_SMALLCAPS, neither on",
          (cf.cf.dwMask & (CFM_ALLCAPS | CFM_SMALLCAPS)) == (CFM_ALLCAPS | CFM_SMALLCAPS) && !(cf.cf.dwEffects & (CFE_ALLCAPS | CFE_SMALLCAPS)));
    check("EM_SETCHARFORMAT(CFM_ALLCAPS, CFE_ALLCAPS) on the middle x", set_format(1, 2, CFM_ALLCAPS, CFE_ALLCAPS, 0) != 0);
    cf = format_of(1, 2);
    check("EM_GETCHARFORMAT gives it", (cf.cf.dwMask & CFM_ALLCAPS) && (cf.cf.dwEffects & CFE_ALLCAPS));
    check("... undefined over text that differs", !(format_of(0, 3).cf.dwMask & CFM_ALLCAPS));
    w1 = x_at(2) - x_at(1);
    check("all caps: the x as wide as the capital X", w1 == wX);
    check("... the text keeps its case", msg(WM_GETTEXT, 8, (LPARAM)buf) == 3 && wcscmp(buf, L"xxX") == 0);
    set_sel(0, 0);
    draw(dc);
    if (dark_span(x_at(1), x_at(2), &t1, &b1) && dark_span(x_at(2), x_at(3), &t2, &b2))
        check("... drawn as the capital, taller than the x was", t1 == t2 && b1 == b2 && t1 < t0);
    else check("... drawn as the capital, taller than the x was", 0);
    set_format(1, 2, CFM_ALLCAPS | CFM_SMALLCAPS, CFE_SMALLCAPS, 0);
    cf = format_of(1, 2);
    check("CFE_SMALLCAPS: small caps, not all caps", (cf.cf.dwEffects & (CFE_ALLCAPS | CFE_SMALLCAPS)) == CFE_SMALLCAPS);
    w1 = x_at(2) - x_at(1);
    check("small caps: a capital narrower than the X (four fifths the size)", w1 > 0 && w1 < wX);
    set_sel(0, 0);
    draw(dc);
    if (dark_span(x_at(1), x_at(2), &t1, &b1) && dark_span(x_at(2), x_at(3), &t2, &b2))
        check("... drawn on the baseline, shorter than the X", b1 >= b2 - 1 && b1 <= b2 + 1 && t1 > t2);
    else check("... drawn on the baseline, shorter than the X", 0);
    set_format(2, 3, CFM_SMALLCAPS, CFE_SMALLCAPS, 0);
    check("... a capital in small caps stays full size", x_at(3) - x_at(2) == wX);
    set_format(1, 2, CFM_ALLCAPS, CFE_ALLCAPS, 0);
    check("all caps and small caps: all caps' full size", x_at(2) - x_at(1) == wX);
    ctrl_key('Z');
    check("Ctrl+Z undoes it: small caps alone", (format_of(1, 2).cf.dwEffects & (CFE_ALLCAPS | CFE_SMALLCAPS)) == CFE_SMALLCAPS);
    set_format(0, 3, CFM_ALLCAPS | CFM_SMALLCAPS, 0, 0);
    check("CFM_ALLCAPS | CFM_SMALLCAPS with no effects: as typed", x_at(2) - x_at(1) == wx && x_at(3) - x_at(2) == wX);
    set_sel(0, 2);
    ctrl_shift_key('A');
    check("Ctrl+Shift+A: all caps on the selection", (format_of(0, 2).cf.dwEffects & CFE_ALLCAPS) && get_sel().cpMin == 0 &&
          get_sel().cpMax == 2 && x_at(1) - x_at(0) == wX);
    ctrl_shift_key('A');
    check("... and off again", !(format_of(0, 2).cf.dwEffects & CFE_ALLCAPS) && x_at(1) - x_at(0) == wx);
    /* the Text Object Model's: ITextFont's Get/SetAllCaps and Get/SetSmallCaps */
    ts->lpVtbl->QueryInterface(ts, &iid_doc2_, (void **)&d);
    if (d) d->lpVtbl->Range2(d, 1, 2, &r);
    if (r) r->lpVtbl->GetFont(r, (void **)&font);
    if (font) {
        FSLOT(font, 8, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(font, tomTrue);     /* SetAllCaps */
        FSLOT(font, 7, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);        /* GetAllCaps */
        check("ITextFont.SetAllCaps, GetAllCaps", v == tomTrue && (format_of(1, 2).cf.dwEffects & CFE_ALLCAPS) && x_at(2) - x_at(1) == wX);
        FSLOT(font, 8, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(font, tomToggle);
        v = 0;
        FSLOT(font, 7, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);
        check("... tomToggle: off", v == tomFalse && !(format_of(1, 2).cf.dwEffects & CFE_ALLCAPS));
        FSLOT(font, 42, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(font, tomTrue);    /* SetSmallCaps */
        v = 0;
        FSLOT(font, 41, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);       /* GetSmallCaps */
        check("ITextFont.SetSmallCaps, GetSmallCaps", v == tomTrue && (format_of(1, 2).cf.dwEffects & CFE_SMALLCAPS));
        r->lpVtbl->SetRange(r, 0, 2);
        v = 0;
        FSLOT(font, 41, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);
        check("... live: over text that differs, tomUndefined", v == tomUndefined);
        font->lpVtbl->Release(font);
    } else check("ITextRange.GetFont", 0);
    if (r) r->lpVtbl->Release(r);
    if (d) d->lpVtbl->Release(d);
    /* the Windows Runtime's: CharacterFormat.AllCaps and SmallCaps (FormatEffect) */
    set_format(0, 3, CFM_ALLCAPS | CFM_SMALLCAPS, 0, 0);
    ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&doc);
    if (doc) WSLOT(doc, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32, void **))(doc, 1, 2, (void **)&wr);
    if (wr) WSLOT(wr, 2, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(wr, (void **)&wcf);   /* get_CharacterFormat */
    if (wcf) {
        WSLOT(wcf, 1, HRESULT (STDMETHODCALLTYPE *)(void *, INT32))(wcf, 1);         /* put_AllCaps(On) */
        WSLOT(wcf, 0, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wcf, &ac);     /* get_AllCaps */
        WSLOT(wcf, 31, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wcf, &sc);    /* get_SmallCaps */
        check("ITextCharacterFormat: AllCaps On, SmallCaps Off", ac == 1 && sc == 0 && (format_of(1, 2).cf.dwEffects & CFE_ALLCAPS));
        WSLOT(wcf, 1, HRESULT (STDMETHODCALLTYPE *)(void *, INT32))(wcf, 0);         /* put_AllCaps(Off) */
        WSLOT(wcf, 32, HRESULT (STDMETHODCALLTYPE *)(void *, INT32))(wcf, 1);        /* put_SmallCaps(On) */
        WSLOT(wcf, 0, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wcf, &ac);
        WSLOT(wcf, 31, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wcf, &sc);
        check("... AllCaps Off, SmallCaps On", ac == 0 && sc == 1 &&
              (format_of(1, 2).cf.dwEffects & (CFE_ALLCAPS | CFE_SMALLCAPS)) == CFE_SMALLCAPS);
        wcf->lpVtbl->Release(wcf);
    } else check("ITextRange.CharacterFormat", 0);
    if (wr) wr->lpVtbl->Release(wr);
    if (doc) doc->lpVtbl->Release(doc);
    msg(WM_SETTEXT, 0, (LPARAM)L"");
    host.bits = bits;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
}

/* ---- tab stops (XAML text input, part 12) ------------------------------- */
static LRESULT set_tabs(WPARAM wp, int n, LONG t0, LONG t1)
{
    PARAFORMAT pf;
    memset(&pf, 0, sizeof(pf));
    pf.cbSize = sizeof(pf);
    pf.dwMask = PFM_TABSTOPS;
    pf.cTabCount = (SHORT)n;
    pf.rgxTabs[0] = t0;
    pf.rgxTabs[1] = t1;
    return msg(EM_SETPARAFORMAT, wp, (LPARAM)&pf);
}
#define tomTabNext_ (-2)
static int dark_cols(int x0, int x1, int rows)    /* (columns in [x0, x1) with a dark pixel in the first @rows rows) */
{
    int x, y, n = 0;
    for (x = x0; x < x1 && x < BW; x++)
        for (y = 0; y < rows && y < BH; y++) {
            DWORD p = bits_of[y * BW + x];
            if (((p >> 16) & 0xff) < 128 && ((p >> 8) & 0xff) < 128 && (p & 0xff) < 128) { n++; break; }
        }
    return n;
}
static int dark_rows(int x)                       /* (rows dark at column @x) */
{
    int y, n = 0;
    for (y = 0; y < BH; y++) {
        DWORD p = bits_of[y * BW + x];
        n += ((p >> 16) & 0xff) < 128 && ((p >> 8) & 0xff) < 128 && (p & 0xff) < 128;
    }
    return n;
}
static void tabs(HDC dc)
{
    static const IID iid_doc2_ = NOVA_IID_ITextDocument2;
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    DWORD bits = host.bits;
    ITextDocument2 *d = 0;
    ITextRange2 *r = 0;
    IUnknown *para = 0, *doc = 0, *wr = 0, *wpf = 0;
    PARAFORMAT pf;
    LONG n = -1, al = -1, ld = -1;
    INT32 wn = -1, wal = -1, wld = -1;
    float pos = 0;
    int x;

    host.bits |= TXTBIT_RICHTEXT | TXTBIT_MULTILINE;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    /* the default stops: every half inch (48 pixels) */
    msg(WM_SETTEXT, 0, (LPARAM)L"\tb\r\na\tb\tc");
    check("a tab goes to the next default stop, half an inch in", x_at(1) == 48 && x_at(5) == 48 && x_at(7) == 96);
    set_sel(0, 0);
    draw(dc);
    x = leftmost_dark(12);
    check("... and what follows it is drawn there", x >= 48 && x < 58);
    pf = para_of(0, 0);
    check("EM_GETPARAFORMAT: no stops of its own (PFM_TABSTOPS, none)", (pf.dwMask & PFM_TABSTOPS) && pf.cTabCount == 0);
    /* a paragraph's own stops: 1 and 2 inches, then the default's past them */
    msg(WM_SETTEXT, 0, (LPARAM)L"\tb\tc\td\r\n\tb");
    set_sel(0, 0);
    check("EM_SETPARAFORMAT(PFM_TABSTOPS) sets the caret's paragraph's", set_tabs(0, 2, 1440, 2880) != 0);
    check("... its tabs go to 96 and 192 pixels, then the next default stop", x_at(1) == 96 && x_at(3) == 192 && x_at(5) == 240);
    check("... the next paragraph's do not", x_at(8) == 48);
    set_sel(0, 0);
    draw(dc);
    x = leftmost_dark(12);
    check("... drawn there", x >= 96 && x < 106);
    pf = para_of(1, 1);
    check("EM_GETPARAFORMAT: its stops", (pf.dwMask & PFM_TABSTOPS) && pf.cTabCount == 2 && pf.rgxTabs[0] == 1440 && pf.rgxTabs[1] == 2880);
    pf = para_of(0, 9);
    check("... over both paragraphs: undefined (PFM_TABSTOPS clear)", !(pf.dwMask & PFM_TABSTOPS));
    set_sel(2, 2);
    type(L"\r");
    check("Enter in a paragraph with stops: both parts keep them", para_of(0, 0).cTabCount == 2 && para_of(3, 3).cTabCount == 2 && x_at(4) == 96);
    ctrl_key('Z');
    set_sel(0, 0);
    set_tabs(0, 1, 720, 0);
    ctrl_key('Z');
    check("Ctrl+Z undoes setting them", para_of(0, 0).cTabCount == 2 && x_at(1) == 96);
    check("too many stops: refused", set_tabs(0, MAX_TAB_STOPS + 1, 720, 1440) == 0);
    /* centred, right and decimal stops (part 13): the text up to the next
     * tab centred on the stop, ending at it, or its decimal point at it */
    msg(WM_SETTEXT, 0, (LPARAM)L"\tabc\r\n\t12.5\r\n\tab");
    set_sel(0, 0);
    set_tabs(0, 1, 2880 | (2 << 24), 0);
    set_sel(6, 6);
    set_tabs(0, 1, 2880 | (3 << 24), 0);
    set_sel(12, 12);
    set_tabs(0, 1, 2880 | (1 << 24), 0);
    check("a right stop: the text after the tab ends at it", x_at(4) == 192 && x_at(1) > 150 && x_at(1) < 192);
    check("... placed so while the caret is inside it too", x_at(2) > x_at(1) && x_at(2) < x_at(4));
    check("a decimal stop: the point at it", x_at(8) == 192 && x_at(6) < 192);
    check("a centred stop: the text's middle at it", x_at(12) < 192 && x_at(14) > 192 && (x_at(12) + x_at(14)) / 2 >= 191 && (x_at(12) + x_at(14)) / 2 <= 193);
    pf = para_of(0, 0);
    check("EM_GETPARAFORMAT: a stop's alignment kept", pf.cTabCount == 1 && pf.rgxTabs[0] == (2880 | (2 << 24)));
    set_sel(0, 0);
    draw(dc);
    x = leftmost_dark(12);
    check("... and drawn there", x > 150 && x < 192);
    /* leaders and bar stops (part 14): drawn in the tab's gap, and a line
     * down the paragraph at a bar stop, which no tab goes to */
    msg(WM_SETTEXT, 0, (LPARAM)L"\tb");
    set_sel(0, 0);
    set_tabs(0, 1, 1440, 0);
    draw(dc);
    check("no leader: nothing drawn in the tab's gap", dark_cols(2, 90, BH) == 0);
    set_tabs(0, 1, 1440 | (1 << 28), 0);
    draw(dc);
    x = dark_cols(2, 90, BH);
    check("a dotted leader: dots across the tab's gap", x > 8 && x < 50 && x_at(1) == 96);
    set_tabs(0, 1, 1440 | (3 << 28), 0);
    draw(dc);
    check("a line leader: a line across it", dark_cols(2, 90, BH) > 70);
    pf = para_of(0, 0);
    check("EM_GETPARAFORMAT: a stop's leader kept", pf.cTabCount == 1 && pf.rgxTabs[0] == (1440 | (3 << 28)));
    set_tabs(0, 2, 720 | (4 << 24), 1440);
    check("a bar stop: the tab passes it for the next stop", x_at(1) == 96);
    draw(dc);
    check("... and a line is drawn down the line there", dark_rows(48) >= 12 && dark_cols(2, 46, BH) == 0);
    set_tabs(0, 0, 0, 0);
    set_sel(12, 12);
    set_tabs(0, 0, 0, 0);                         /* (the final paragraph's own stops outlive WM_SETTEXT) */
    msg(WM_SETTEXT, 0, (LPARAM)L"\tb\tc\td\r\n\tb");
    set_sel(0, 0);
    set_tabs(0, 2, 1440, 2880);
    /* an indented paragraph: its stops from the text's left, not the indent */
    set_indents(0, PFM_STARTINDENT, 720, 0, 0);
    check("an indented paragraph's tab goes to its stop from the left edge", x_at(0) == 48 && x_at(1) == 96);
    set_indents(0, PFM_STARTINDENT, 0, 0, 0);
    /* the Text Object Model's: points, an alignment and a leader */
    msg(WM_SETTEXT, 0, (LPARAM)L"\tb\r\n\tb");
    ts->lpVtbl->QueryInterface(ts, &iid_doc2_, (void **)&d);
    if (d) d->lpVtbl->Range2(d, 0, 0, &r);
    if (r) r->lpVtbl->GetPara(r, (void **)&para);
    if (para) {
        PSLOT(para, 44, HRESULT (STDMETHODCALLTYPE *)(void *, float, LONG, LONG))(para, 54.0f, 1, 1);   /* AddTab(54, tomAlignCenter, tomDots) */
        PSLOT(para, 44, HRESULT (STDMETHODCALLTYPE *)(void *, float, LONG, LONG))(para, 18.0f, 0, 0);
        PSLOT(para, 43, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(para, &n);   /* GetTabCount */
        check("ITextPara.AddTab twice: two stops, in order", n == 2 && x_at(1) == 24 && x_at(4) == 48);
        pos = 20.0f;
        PSLOT(para, 47, HRESULT (STDMETHODCALLTYPE *)(void *, LONG, float *, LONG *, LONG *))(para, tomTabNext_, &pos, &al, &ld);   /* GetTab */
        check("ITextPara.GetTab(tomTabNext): the stop after, its alignment and leader", pos == 54.0f && al == 1 && ld == 1);
        PSLOT(para, 46, HRESULT (STDMETHODCALLTYPE *)(void *, float))(para, 18.0f);   /* DeleteTab */
        check("ITextPara.DeleteTab", para_of(0, 0).cTabCount == 1 && x_at(1) < 72 && x_at(2) > 72 &&   /* (the 54-point stop left is centred) */
              (x_at(1) + x_at(2)) / 2 >= 71 && (x_at(1) + x_at(2)) / 2 <= 73);
        r->lpVtbl->SetEnd(r, 5);
        n = 0;
        PSLOT(para, 43, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(para, &n);
        check("... live: over both paragraphs the count is tomUndefined", n == tomUndefined);
        PSLOT(para, 45, HRESULT (STDMETHODCALLTYPE *)(void *))(para);   /* ClearAllTabs */
        check("ITextPara.ClearAllTabs: both back to the default stops", para_of(0, 0).cTabCount == 0 && x_at(1) == 48 && x_at(4) == 48);
        para->lpVtbl->Release(para);
    } else check("ITextRange.GetPara", 0);
    if (d) {
        d->lpVtbl->SetDefaultTabStop(d, 18.0f);
        check("ITextDocument.SetDefaultTabStop(18): the default stops every 24 pixels", x_at(1) == 24);
        d->lpVtbl->SetDefaultTabStop(d, 36.0f);
    }
    if (r) r->lpVtbl->Release(r);
    if (d) d->lpVtbl->Release(d);
    /* the Windows Runtime's: ParagraphFormat.AddTab, TabCount, GetTab */
    ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&doc);
    if (doc) WSLOT(doc, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32, void **))(doc, 0, 1, (void **)&wr);
    if (wr) WSLOT(wr, 13, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(wr, (void **)&wpf);   /* get_ParagraphFormat */
    if (wpf) {
        WSLOT(wpf, 39, HRESULT (STDMETHODCALLTYPE *)(void *, float, INT32, INT32))(wpf, 72.0f, 2, 0);   /* AddTab(72, Right, Spaces) */
        WSLOT(wpf, 38, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wpf, &wn);   /* get_TabCount */
        pos = 0;
        WSLOT(wpf, 43, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, float *, INT32 *, INT32 *))(wpf, 0, &pos, &wal, &wld);   /* GetTab */
        check("ITextParagraphFormat.AddTab(72), TabCount 1, GetTab(0)", wn == 1 && pos == 72.0f && wal == 2 && wld == 0 && x_at(1) < 96 && x_at(2) == 96);   /* (a right stop: the text ends at it) */
        WSLOT(wpf, 40, HRESULT (STDMETHODCALLTYPE *)(void *))(wpf);   /* ClearAllTabs */
        wn = -1;
        WSLOT(wpf, 38, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wpf, &wn);
        check("ITextParagraphFormat.ClearAllTabs", wn == 0 && x_at(1) == 48);
        wpf->lpVtbl->Release(wpf);
    } else check("ITextRange.ParagraphFormat", 0);
    if (wr) wr->lpVtbl->Release(wr);
    if (doc) doc->lpVtbl->Release(doc);
    /* plain text: one paragraph format; SPF_SETDEFAULT sets the default's */
    host.bits &= ~(TXTBIT_RICHTEXT | TXTBIT_MULTILINE);
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"a\tb");
    set_tabs(SPF_SETDEFAULT, 1, 1200, 0);
    check("plain text: SPF_SETDEFAULT's stop", para_of(0, 0).cTabCount == 1 && x_at(2) == 80);
    set_tabs(SPF_SETDEFAULT, 0, 0, 0);
    check("... cleared: the default stops again", x_at(2) == 48);
    msg(WM_SETTEXT, 0, (LPARAM)L"");
    host.bits = bits;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
}

/* ---- raised and lowered text, character spacing (XAML text input, part 18) */
static LRESULT set_offspace(LONG a, LONG b, DWORD mask, LONG offset, SHORT spacing, UINT size)
{
    CHARFORMAT2W cf;
    memset(&cf, 0, sizeof(cf));
    cf.cf.cbSize = size;
    cf.cf.dwMask = mask;
    cf.cf.yOffset = offset;
    cf.sSpacing = spacing;
    set_sel(a, b);
    return msg(EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
}
static void positions(HDC dc)
{
    static const IID iid_doc2_ = NOVA_IID_ITextDocument2;
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    DWORD bits = host.bits;
    ITextDocument2 *d = 0;
    ITextRange2 *r = 0;
    IUnknown *font = 0, *doc = 0, *wr = 0, *wcf = 0;
    CHARFORMAT2W cf;
    LONG w0, x2;
    float fv = 0, wp = 0, wsp = 0;
    int t0, b0, t1, b1;

    host.bits |= TXTBIT_RICHTEXT;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"xxx");
    set_font(0, 3, CFM_SIZE, 280, 0);              /* (14 points: room to see it move) */
    w0 = x_at(1) - x_at(0);
    x2 = x_at(2);
    cf = format_of(0, 3);
    check("EM_GETCHARFORMAT: CFM_OFFSET and CFM_SPACING, both 0",
          (cf.cf.dwMask & (CFM_OFFSET | CFM_SPACING)) == (CFM_OFFSET | CFM_SPACING) && cf.cf.yOffset == 0 && cf.sSpacing == 0);
    check("EM_SETCHARFORMAT(CFM_OFFSET, 3 points up) on the middle x",
          set_offspace(1, 2, CFM_OFFSET, 60, 0, sizeof(CHARFORMATW)) != 0);
    cf = format_of(1, 2);
    check("EM_GETCHARFORMAT gives its yOffset", (cf.cf.dwMask & CFM_OFFSET) && cf.cf.yOffset == 60);
    check("... undefined over text that differs", !(format_of(0, 3).cf.dwMask & CFM_OFFSET));
    check("... the same width", x_at(2) - x_at(1) == w0);
    set_sel(0, 0);
    draw(dc);
    if (dark_span(x_at(0), x_at(1), &t0, &b0) && dark_span(x_at(1), x_at(2), &t1, &b1))
        check("... drawn 4 pixels higher", t1 >= t0 - 5 && t1 <= t0 - 3 && b1 >= b0 - 5 && b1 <= b0 - 3);
    else check("... drawn 4 pixels higher", 0);
    set_offspace(1, 2, CFM_OFFSET, -60, 0, sizeof(CHARFORMATW));
    set_sel(0, 0);
    draw(dc);
    if (dark_span(x_at(0), x_at(1), &t0, &b0) && dark_span(x_at(1), x_at(2), &t1, &b1))
        check("a negative offset: drawn 4 pixels lower", t1 >= t0 + 3 && t1 <= t0 + 5 && b1 >= b0 + 3 && b1 <= b0 + 5);
    else check("a negative offset: drawn 4 pixels lower", 0);
    ctrl_key('Z');
    check("Ctrl+Z undoes it: 3 points up again", format_of(1, 2).cf.yOffset == 60);
    set_offspace(0, 3, CFM_OFFSET, 0, 0, sizeof(CHARFORMATW));
    check("EM_SETCHARFORMAT(CFM_SPACING, 7.5 points) after the first x",
          set_offspace(0, 1, CFM_SPACING, 0, 150, sizeof(CHARFORMAT2W)) != 0);
    cf = format_of(0, 1);
    check("EM_GETCHARFORMAT gives its sSpacing", (cf.cf.dwMask & CFM_SPACING) && cf.sSpacing == 150);
    check("... undefined over text that differs", !(format_of(0, 3).cf.dwMask & CFM_SPACING));
    check("... the next x 10 pixels further on, its own width the same",
          x_at(1) - x_at(0) == w0 + 10 && x_at(2) - x_at(1) == w0 && x_at(2) == x2 + 10);
    set_sel(0, 0);
    draw(dc);
    check("... drawn there: a gap after the first x, the second x at its place",
          dark_cols(x_at(1) - 8, x_at(1) - 1, BH) == 0 && dark_cols(x_at(1), x_at(2), BH) > 0);
    set_offspace(0, 1, CFM_SPACING, 0, -30, sizeof(CHARFORMAT2W));
    check("a negative spacing: 2 pixels closer", x_at(1) - x_at(0) == w0 - 2);
    set_offspace(0, 1, CFM_SPACING, 0, 300, sizeof(CHARFORMATW));
    check("... a CHARFORMAT's CFM_SPACING left alone", format_of(0, 1).sSpacing == -30);
    set_offspace(0, 3, CFM_SPACING, 0, 0, sizeof(CHARFORMAT2W));
    check("CFM_SPACING 0: as wide as before", x_at(2) == x2);
    /* the Text Object Model's: ITextFont's Get/SetPosition and Get/SetSpacing, in points */
    ts->lpVtbl->QueryInterface(ts, &iid_doc2_, (void **)&d);
    if (d) d->lpVtbl->Range2(d, 1, 2, &r);
    if (r) r->lpVtbl->GetFont(r, (void **)&font);
    if (font) {
        FSLOT(font, 34, HRESULT (STDMETHODCALLTYPE *)(void *, float))(font, 3.0f);     /* SetPosition */
        FSLOT(font, 33, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(font, &fv);    /* GetPosition */
        check("ITextFont.SetPosition, GetPosition", fv == 3.0f && format_of(1, 2).cf.yOffset == 60);
        FSLOT(font, 44, HRESULT (STDMETHODCALLTYPE *)(void *, float))(font, 7.5f);     /* SetSpacing */
        fv = 0;
        FSLOT(font, 43, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(font, &fv);    /* GetSpacing */
        check("ITextFont.SetSpacing, GetSpacing", fv == 7.5f && format_of(1, 2).sSpacing == 150 && x_at(2) - x_at(1) == w0 + 10);
        r->lpVtbl->SetRange(r, 0, 2);
        fv = 0;
        FSLOT(font, 33, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(font, &fv);
        check("... live: over text that differs, tomUndefined", fv == (float)tomUndefined);
        font->lpVtbl->Release(font);
    } else check("ITextRange.GetFont", 0);
    if (r) r->lpVtbl->Release(r);
    if (d) d->lpVtbl->Release(d);
    /* the Windows Runtime's: CharacterFormat.Position and Spacing, in points */
    set_offspace(0, 3, CFM_OFFSET | CFM_SPACING, 0, 0, sizeof(CHARFORMAT2W));
    ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&doc);
    if (doc) WSLOT(doc, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32, void **))(doc, 1, 2, (void **)&wr);
    if (wr) WSLOT(wr, 2, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(wr, (void **)&wcf);   /* get_CharacterFormat */
    if (wcf) {
        WSLOT(wcf, 26, HRESULT (STDMETHODCALLTYPE *)(void *, float))(wcf, -2.0f);    /* put_Position */
        WSLOT(wcf, 25, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(wcf, &wp);    /* get_Position */
        WSLOT(wcf, 34, HRESULT (STDMETHODCALLTYPE *)(void *, float))(wcf, 1.5f);     /* put_Spacing */
        WSLOT(wcf, 33, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(wcf, &wsp);   /* get_Spacing */
        cf = format_of(1, 2);
        check("ITextCharacterFormat: Position and Spacing", wp == -2.0f && wsp == 1.5f && cf.cf.yOffset == -40 && cf.sSpacing == 30);
        wcf->lpVtbl->Release(wcf);
    } else check("ITextRange.CharacterFormat", 0);
    if (wr) wr->lpVtbl->Release(wr);
    if (doc) doc->lpVtbl->Release(doc);
    msg(WM_SETTEXT, 0, (LPARAM)L"");
    host.bits = bits;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
}

/* ---- hidden text (XAML text input, part 19) ------------------------------ */
static void hiddentext(HDC dc)
{
    static const IID iid_doc2_ = NOVA_IID_ITextDocument2;
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    DWORD bits = host.bits;
    ITextDocument2 *d = 0;
    ITextRange2 *r = 0;
    IUnknown *font = 0, *doc = 0, *wr = 0, *wcf = 0;
    WCHAR buf[16];
    GETTEXTEX gt = {sizeof(buf), GT_NOHIDDENTEXT, 1200, 0, 0};
    LONG wx, end, v = 0;
    INT32 h = -1;

    host.bits |= TXTBIT_RICHTEXT;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"xmmmx");
    wx = x_at(1) - x_at(0);
    end = x_at(5);
    check("EM_GETCHARFORMAT: CFM_HIDDEN, shown", (format_of(0, 5).cf.dwMask & CFM_HIDDEN) && !(format_of(0, 5).cf.dwEffects & CFE_HIDDEN));
    check("EM_SETCHARFORMAT(CFM_HIDDEN) on the m's", set_format(1, 4, CFM_HIDDEN, CFE_HIDDEN, 0) != 0);
    check("EM_GETCHARFORMAT gives CFE_HIDDEN", (format_of(1, 4).cf.dwMask & CFM_HIDDEN) && (format_of(1, 4).cf.dwEffects & CFE_HIDDEN));
    check("... undefined over text that differs", !(format_of(0, 5).cf.dwMask & CFM_HIDDEN));
    check("... no width: the second x straight after the first",
          x_at(2) == x_at(1) && x_at(4) == x_at(1) && x_at(5) - x_at(4) == wx && x_at(5) < end);
    check("WM_GETTEXT still gives it", text_is(L"xmmmx"));
    check("EM_GETTEXTEX GT_NOHIDDENTEXT leaves it out", msg(EM_GETTEXTEX, (WPARAM)&gt, (LPARAM)buf) == 2 && wcscmp(buf, L"xx") == 0);
    set_sel(0, 0);
    draw(dc);
    check("... not drawn: the two x's, nothing after them",
          dark_cols(x_at(0), x_at(1), BH) > 0 && dark_cols(x_at(4), x_at(5), BH) > 0 && dark_cols(x_at(5) + 1, end + 8, BH) == 0);
    set_sel(1, 1);
    key(VK_RIGHT);
    check("Right from before it: past it and the x after it", get_sel().cpMin == 5 && get_sel().cpMax == 5);
    key(VK_LEFT);
    check("Left: back before it", get_sel().cpMin == 1 && get_sel().cpMax == 1);
    key(VK_LEFT);
    key(VK_RIGHT);
    check("Left, Right: before it again", get_sel().cpMin == 1);
    key(VK_DELETE);
    check("Delete: the x after it goes, it stays, the caret before it", text_is(L"xmmm") && get_sel().cpMin == 1 && get_sel().cpMax == 1);
    ctrl_key('Z');
    check("Ctrl+Z: the x back", text_is(L"xmmmx"));
    set_sel(1, 1);
    type(L"y");
    check("typing before it: shown", text_is(L"xymmmx") && !(format_of(1, 2).cf.dwEffects & CFE_HIDDEN) && x_at(2) > x_at(1));
    ctrl_key('Z');
    /* the Text Object Model's: ITextFont's Get/SetHidden */
    ts->lpVtbl->QueryInterface(ts, &iid_doc2_, (void **)&d);
    if (d) d->lpVtbl->Range2(d, 1, 4, &r);
    if (r) r->lpVtbl->GetFont(r, (void **)&font);
    if (font) {
        FSLOT(font, 19, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);      /* GetHidden */
        check("ITextFont.GetHidden: tomTrue", v == tomTrue);
        FSLOT(font, 20, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(font, tomFalse);   /* SetHidden */
        check("ITextFont.SetHidden(tomFalse): shown again", x_at(4) > x_at(1) && x_at(5) == end);
        FSLOT(font, 20, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(font, tomToggle);
        FSLOT(font, 19, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);
        check("... tomToggle: hidden again", v == tomTrue && x_at(4) == x_at(1));
        r->lpVtbl->SetRange(r, 0, 4);
        FSLOT(font, 19, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(font, &v);
        check("... live: over text that differs, tomUndefined", v == tomUndefined);
        font->lpVtbl->Release(font);
    } else check("ITextRange.GetFont", 0);
    if (r) r->lpVtbl->Release(r);
    if (d) d->lpVtbl->Release(d);
    /* the Windows Runtime's: CharacterFormat.Hidden */
    ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&doc);
    if (doc) WSLOT(doc, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32, void **))(doc, 1, 4, (void **)&wr);
    if (wr) WSLOT(wr, 2, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(wr, (void **)&wcf);   /* get_CharacterFormat */
    if (wcf) {
        WSLOT(wcf, 12, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wcf, &h);     /* get_Hidden */
        check("ITextCharacterFormat.Hidden: On", h == 1);
        WSLOT(wcf, 13, HRESULT (STDMETHODCALLTYPE *)(void *, INT32))(wcf, 0);        /* put_Hidden(Off) */
        WSLOT(wcf, 12, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wcf, &h);
        check("... Off: shown", h == 0 && x_at(5) == end);
        wcf->lpVtbl->Release(wcf);
    } else check("ITextRange.CharacterFormat", 0);
    if (wr) wr->lpVtbl->Release(wr);
    if (doc) doc->lpVtbl->Release(doc);
    set_format(1, 4, CFM_HIDDEN, CFE_HIDDEN, 0);
    host.bits = bits;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT, host.bits);
    check("plain text: none hidden", x_at(5) == end);
    msg(WM_SETTEXT, 0, (LPARAM)L"");
}

/* ---- reading RTF (XAML text input, part 20) ----------------------------- */
typedef struct { const char *s; LONG at, n, piece; DWORD fail; } STREAM;
static DWORD CALLBACK stream_cb(DWORD_PTR cookie, LPBYTE buf, LONG cb, LONG *done)
{
    STREAM *st = (STREAM *)cookie;
    LONG k = st->n - st->at;
    if (st->fail && st->at) return st->fail;     /* (an error after the first piece) */
    if (k > cb) k = cb;
    if (k > st->piece) k = st->piece;
    memcpy(buf, st->s + st->at, k);
    st->at += k;
    *done = k;
    return 0;
}
static LRESULT stream_in(WPARAM fmt, const char *s, LONG len, LONG piece, DWORD fail, EDITSTREAM *es)
{
    static STREAM st;
    st.s = s;
    st.at = 0;
    st.n = len >= 0 ? len : (LONG)strlen(s);
    st.piece = piece;
    st.fail = fail;
    es->dwCookie = (DWORD_PTR)&st;
    es->dwError = 0;
    es->pfnCallback = stream_cb;
    return msg(EM_STREAMIN, fmt, (LPARAM)es);
}
/* as WordPad writes it, with a list as Rich Edit writes one */
static const char wordpad_rtf[] =
    "{\\rtf1\\ansi\\ansicpg1252\\deff0{\\fonttbl{\\f0\\fswiss\\fcharset0 Arial;}{\\f1\\fmodern Courier New;}}\r\n"
    "{\\colortbl ;\\red255\\green0\\blue0;\\red0\\green0\\blue255;}\r\n"
    "{\\*\\generator Riched20 10.0.19041}\\viewkind4\\uc1 \r\n"
    "\\pard\\f0\\fs20 Plain \\b bold\\b0  \\i italic\\i0  \\ul under\\ulnone  \\cf1 red\\cf0  {\\f1\\fs28 mono}\\par\r\n"
    "\\pard\\qc\\li720\\ri360\\sb120\\sa240 Caf\\'e9 \\u8364? \\{x\\}\\par\r\n"
    "\\pard\\tx1440\\tqr\\tx4320 a\\tab b\\par\r\n"
    "\\pard{\\pntext\\f0 3.\\tab}{\\*\\pn\\pnlvlbody\\pnf0\\pnindent0\\pnstart3\\pndec{\\pntxta.}}\\fi-360\\li720 item\\par\r\n"
    "\\pard\\super 2\\nosupersub  \\strike gone\\strike0  {\\v hid} {\\*\\unknown skip}{\\pict\\wmetafile8 0102}\\highlight2 hl\\highlight0\\par\r\n}\r\n";
static void rtf(void)
{
    static const WCHAR want[] = L"Plain bold italic under red mono\rCaf\x00e9 \x20ac {x}\ra\tb\ritem\r2 gone hid hl";
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    DWORD bits = host.bits;
    EDITSTREAM es;
    LRESULT n;
    CHARFORMAT2W cf;
    PARAFORMAT2 pf;
    SETTEXTEX st = {ST_DEFAULT, 1252};
    IUnknown *wdoc = 0;
    HSTRING h = 0;
    LONG p2 = 33, p3 = 44, p4 = 48, p5 = 53;       /* (where the paragraphs start) */

    host.bits |= TXTBIT_RICHTEXT | TXTBIT_MULTILINE;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"old");
    msg(EM_EMPTYUNDOBUFFER, 0, 0);
    n = stream_in(SF_RTF, wordpad_rtf, -1, 7, 0, &es);
    check("EM_STREAMIN(SF_RTF), seven bytes at a time: the RTF's text, its final \\par the text's own", text_is(want));
    check("... answers the characters read; the caret at the start", n == (LRESULT)wcslen(want) && get_sel().cpMin == 0 && get_sel().cpMax == 0);
    check("... all the text replaced: no undo step", !msg(EM_CANUNDO, 0, 0));
    cf = format_of(0, 5);
    check("\"Plain\": \\deff0's face (Arial), \\fs20's size (10 points), not bold",
          !wcscmp(cf.cf.szFaceName, L"Arial") && cf.cf.yHeight == 200 && (cf.cf.dwMask & CFM_BOLD) && !(cf.cf.dwEffects & CFE_BOLD));
    check("\\b: bold", (format_of(6, 10).cf.dwEffects & CFE_BOLD) && !(format_of(6, 10).cf.dwEffects & CFE_ITALIC));
    check("\\i: italic", format_of(11, 17).cf.dwEffects & CFE_ITALIC);
    check("\\ul: underlined", format_of(18, 23).cf.dwEffects & CFE_UNDERLINE);
    cf = format_of(24, 27);
    check("\\cf1: the colour table's red", cf.cf.crTextColor == RGB(255, 0, 0) && !(cf.cf.dwEffects & CFE_AUTOCOLOR));
    check("... \\cf0 after it: automatic", format_of(27, 28).cf.dwEffects & CFE_AUTOCOLOR);
    cf = format_of(28, 32);
    check("{\\f1\\fs28 mono}: Courier New, 14 points", !wcscmp(cf.cf.szFaceName, L"Courier New") && cf.cf.yHeight == 280);
    check("... the group's end: back to Arial", !wcscmp(format_of(p2, p2 + 1).cf.szFaceName, L"Arial"));
    pf = para2_of(0, 1);
    check("the first paragraph: the default's", pf.pf.wAlignment != PFA_CENTER && pf.pf.dxStartIndent == 0 && pf.pf.wNumbering == 0);
    pf = para2_of(p2, p2);
    check("\\qc\\li720\\ri360\\sb120\\sa240: centred, indented, spaced",
          pf.pf.wAlignment == PFA_CENTER && pf.pf.dxStartIndent == 720 && pf.pf.dxRightIndent == 360
          && pf.dySpaceBefore == 120 && pf.dySpaceAfter == 240);
    check("\\'e9 (Windows-1252) and \\u8364 (its ? passed over)", text_is(want));
    pf = para2_of(p3, p3);
    check("\\tx1440\\tqr\\tx4320: a left tab stop and a right one",
          (pf.pf.dwMask & PFM_TABSTOPS) && pf.pf.cTabCount == 2 && pf.pf.rgxTabs[0] == 1440 && pf.pf.rgxTabs[1] == (4320 | (2 << 24)));
    check("... \\pard after it: no tab stops of its own", para2_of(p4, p4).pf.cTabCount == 0);
    pf = para2_of(p4, p4);
    check("\\pn: a numbered list from 3, \"3.\"; \\fi-360\\li720: hanging",
          pf.pf.wNumbering == PFN_ARABIC && pf.wNumberingStart == 3 && pf.wNumberingStyle == PFNS_PERIOD
          && pf.pf.dxStartIndent == 360 && pf.pf.dxOffset == 360);
    check("\\super: superscript", format_of(p5, p5 + 1).cf.dwEffects & CFE_SUPERSCRIPT);
    check("\\strike: struck through", format_of(p5 + 2, p5 + 6).cf.dwEffects & CFE_STRIKEOUT);
    check("\\v: hidden", (format_of(p5 + 7, p5 + 10).cf.dwEffects & CFE_HIDDEN) && !(format_of(p5 + 10, p5 + 11).cf.dwEffects & CFE_HIDDEN));
    cf = format_of(p5 + 11, p5 + 13);
    check("\\highlight2: the colour table's blue behind it", cf.crBackColor == RGB(0, 0, 255) && !(cf.cf.dwEffects & CFE_AUTOBACKCOLOR));
    check("the final paragraph: \\pard's, the default's", para2_of(p5, p5).pf.wAlignment != PFA_CENTER && para2_of(p5, p5).pf.wNumbering == 0);

    /* into the selection: one undo step */
    msg(WM_SETTEXT, 0, (LPARAM)L"AB");
    set_sel(1, 1);
    n = stream_in(SF_RTF | SFF_SELECTION, "{\\rtf1 \\b x\\b0}", -1, 4096, 0, &es);
    check("EM_STREAMIN(SFF_SELECTION): put in at the caret, the caret after it",
          n == 1 && text_is(L"AxB") && get_sel().cpMin == 2 && (format_of(1, 2).cf.dwEffects & CFE_BOLD) && !(format_of(2, 3).cf.dwEffects & CFE_BOLD));
    msg(EM_UNDO, 0, 0);
    check("... EM_UNDO: gone in one step", text_is(L"AB"));
    n = stream_in(SF_TEXT, "{\\rtf1 x}", -1, 4096, 0, &es);
    check("EM_STREAMIN(SF_TEXT): RTF kept as text", n == 9 && text_is(L"{\\rtf1 x}"));
    n = stream_in(SF_TEXT | SF_UNICODE, "h\0i\0", 4, 4096, 0, &es);
    check("EM_STREAMIN(SF_TEXT | SF_UNICODE): UTF-16", n == 2 && text_is(L"hi"));
    n = stream_in(SF_TEXT, "one two", -1, 4, 0xbad, &es);
    check("a callback's error: the reading stops there, dwError has it", es.dwError == 0xbad && text_is(L"one "));
    /* WM_SETTEXT and EM_SETTEXTEX read RTF too */
    msg(WM_SETTEXT, 0, (LPARAM)L"{\\rtf1{\\i y}z}");
    check("WM_SETTEXT(\"{\\rtf...\"): its text, its formats", text_is(L"yz") && (format_of(0, 1).cf.dwEffects & CFE_ITALIC)
          && !(format_of(1, 2).cf.dwEffects & CFE_ITALIC));
    msg(EM_SETTEXTEX, (WPARAM)&st, (LPARAM)"{\\rtf1\\ansi caf\\'e9}");
    check("EM_SETTEXTEX(Windows-1252 bytes): \\'e9 an e acute", text_is(L"caf\x00e9"));
    st.flags = ST_SELECTION;
    set_sel(0, 0);
    msg(EM_SETTEXTEX, (WPARAM)&st, (LPARAM)"{\\rtf1 \\ul n}");
    check("... ST_SELECTION: at the caret", text_is(L"ncaf\x00e9") && (format_of(0, 1).cf.dwEffects & CFE_UNDERLINE));
    /* Microsoft.UI.Text's SetText(TextSetOptions.FormatRtf) */
    ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&wdoc);
    if (wdoc && p_hcreate) {
        p_hcreate(L"{\\rtf1 \\b w\\b0 v}", 17, &h);
        check("ITextDocument.SetText(FormatRtf): the RTF read",
              WSLOT(wdoc, 25, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, HSTRING))(wdoc, 0x2000, h) == S_OK
              && text_is(L"wv") && (format_of(0, 1).cf.dwEffects & CFE_BOLD) && !(format_of(1, 2).cf.dwEffects & CFE_BOLD));
        p_hdelete(h);
        wdoc->lpVtbl->Release(wdoc);
    } else check("Microsoft.UI.Text's ITextDocument", 0);
    /* plain text: the text, the default format kept */
    host.bits = bits;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"{\\rtf1 \\b q}");
    check("plain text: the RTF's text, the default format not changed", text_is(L"q") && !(format_of(0, 1).cf.dwEffects & CFE_BOLD));
    msg(WM_SETTEXT, 0, (LPARAM)L"");
}

/* ---- writing RTF (XAML text input, part 21) ----------------------------- */
typedef struct { char buf[8192]; LONG n, piece; DWORD fail; int calls; } SINK;
static DWORD CALLBACK sink_cb(DWORD_PTR cookie, LPBYTE buf, LONG cb, LONG *done)
{
    SINK *k = (SINK *)cookie;
    LONG m = cb < k->piece ? cb : k->piece;
    k->calls++;
    if (k->fail) return k->fail;
    if (m > (LONG)sizeof(k->buf) - 2 - k->n) m = (LONG)sizeof(k->buf) - 2 - k->n;
    memcpy(k->buf + k->n, buf, m);
    k->n += m;
    k->buf[k->n] = k->buf[k->n + 1] = 0;
    *done = m;
    return 0;
}
static LRESULT stream_out(WPARAM fmt, SINK *k, LONG piece, DWORD fail, EDITSTREAM *es)
{
    memset(k, 0, sizeof(*k));
    k->piece = piece;
    k->fail = fail;
    es->dwCookie = (DWORD_PTR)k;
    es->dwError = 0;
    es->pfnCallback = sink_cb;
    return msg(EM_STREAMOUT, fmt, (LPARAM)es);
}
static int has(const char *s, const char *part)
{
    size_t n = strlen(part);
    for (; *s; s++) if (!memcmp(s, part, n)) return 1;
    return 0;
}
static void rtf_out(void)
{
    static SINK k, k2;
    static const WCHAR want[] = L"Plain bold italic under red mono\rCaf\x00e9 \x20ac {x}\ra\tb\ritem\r2 gone hid hl";
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    DWORD bits = host.bits;
    EDITSTREAM es;
    LRESULT n;
    CHARFORMAT2W cf;
    PARAFORMAT2 pf;
    IUnknown *wdoc = 0;
    HSTRING h = 0;
    LONG p2 = 33, p3 = 44, p4 = 48, p5 = 53;

    host.bits |= TXTBIT_RICHTEXT | TXTBIT_MULTILINE;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    stream_in(SF_RTF, wordpad_rtf, -1, 4096, 0, &es);
    n = stream_out(SF_RTF, &k, 5, 0, &es);
    check("EM_STREAMOUT(SF_RTF), five bytes at a time: RTF, all of it handed out",
          k.n > 200 && n == k.n && k.calls > 40 && !memcmp(k.buf, "{\\rtf1", 6) && !es.dwError);
    check("... a font table with the faces used", has(k.buf, "{\\fonttbl") && has(k.buf, " Arial;}") && has(k.buf, " Courier New;}"));
    check("... a colour table with the colours used", has(k.buf, "{\\colortbl ;\\red255\\green0\\blue0;\\red0\\green0\\blue255;}"));
    check("... bold, italic, underlined, red, Courier New at 14 points",
          has(k.buf, "\\b bold") && has(k.buf, "\\i italic") && has(k.buf, "\\ul under") && has(k.buf, "\\cf1 red")
          && has(k.buf, "\\f2\\fs28 mono"));
    check("... a centred, indented and spaced paragraph; characters past ASCII as \\u; braces escaped",
          has(k.buf, "\\pard\\qc\\li720\\ri360\\sb120\\sa240") && has(k.buf, "Caf\\u233? \\u8364? \\{x\\}\\par"));
    check("... tab stops, a tab", has(k.buf, "\\pard\\tx1440\\tqr\\tx4320 a\\tab b\\par"));
    check("... a numbered list from 3 with its hanging indent",
          has(k.buf, "\\li720\\fi-360{\\*\\pn\\pnlvlbody\\pndec\\pnstart3") && has(k.buf, "{\\pntxta .}}item\\par"));
    check("... superscript, struck through, hidden, highlighted",
          has(k.buf, "\\super 2") && has(k.buf, "\\strike gone") && has(k.buf, "\\v hid") && has(k.buf, "\\highlight2 hl}"));
    /* read back: the same text and formats, written again the same */
    msg(WM_SETTEXT, 0, (LPARAM)L"");
    stream_in(SF_RTF, k.buf, k.n, 4096, 0, &es);
    check("read back: the same text", text_is(want));
    cf = format_of(28, 32);
    check("... the same formats", (format_of(6, 10).cf.dwEffects & CFE_BOLD) && !(format_of(11, 17).cf.dwEffects & CFE_BOLD)
          && !wcscmp(cf.cf.szFaceName, L"Courier New") && cf.cf.yHeight == 280
          && format_of(24, 27).cf.crTextColor == RGB(255, 0, 0) && (format_of(p5 + 7, p5 + 10).cf.dwEffects & CFE_HIDDEN)
          && format_of(p5 + 11, p5 + 13).crBackColor == RGB(0, 0, 255));
    pf = para2_of(p4, p4);
    check("... the same paragraphs", para2_of(p2, p2).pf.wAlignment == PFA_CENTER && para2_of(p2, p2).dySpaceAfter == 240
          && para2_of(p3, p3).pf.cTabCount == 2 && para2_of(p3, p3).pf.rgxTabs[1] == (4320 | (2 << 24))
          && pf.pf.wNumbering == PFN_ARABIC && pf.wNumberingStart == 3 && pf.wNumberingStyle == PFNS_PERIOD
          && pf.pf.dxStartIndent == 360 && pf.pf.dxOffset == 360);
    stream_out(SF_RTF, &k2, 4096, 0, &es);
    check("... and written again, the same RTF", k2.n == k.n && !memcmp(k.buf, k2.buf, k.n));
    /* the selection, plain text, UTF-16, a callback's error */
    set_sel(6, 12);
    stream_out(SF_RTF | SFF_SELECTION, &k, 4096, 0, &es);
    check("EM_STREAMOUT(SF_RTF | SFF_SELECTION): only the selection", has(k.buf, "\\b bold") && has(k.buf, " i}") && !has(k.buf, "Plain"));
    n = stream_out(SF_TEXT | SF_USECODEPAGE | (1252 << 16), &k, 4096, 0, &es);   /* (NovaOS's ANSI code page is UTF-8) */
    check("EM_STREAMOUT(SF_TEXT | SF_USECODEPAGE): the text, paragraphs ending CR LF, in code page 1252",
          n == k.n && n == 70 && !memcmp(k.buf, "Plain bold italic under red mono\r\nCaf\xe9 ", 39) && has(k.buf, "a\tb\r\nitem\r\n2 gone hid hl"));
    n = stream_out(SF_TEXT | SF_UNICODE, &k, 4096, 0, &es);
    check("EM_STREAMOUT(SF_TEXT | SF_UNICODE): UTF-16, its characters answered", n == 70 && k.n == 140
          && !memcmp(k.buf, "P\0l\0a\0i\0n\0", 10) && !memcmp(k.buf + 2 * 32, "\r\0\n\0", 4) && !memcmp(k.buf + 2 * 39, "\xac\x20", 2));
    n = stream_out(SF_RTF, &k, 4096, 0x77, &es);
    check("a callback's error: the writing stops, dwError has it", es.dwError == 0x77 && n == 0 && k.calls == 1);
    /* Microsoft.UI.Text's GetText(TextGetOptions.FormatRtf) */
    msg(WM_SETTEXT, 0, (LPARAM)L"{\\rtf1 \\b w\\b0 v}");
    ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&wdoc);
    if (wdoc && p_hbuffer) {
        UINT32 len = 0;
        const WCHAR *w;
        h = 0;
        check("ITextDocument.GetText(FormatRtf)",
              WSLOT(wdoc, 19, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, HSTRING *))(wdoc, 0x2000, &h) == S_OK);
        w = p_hbuffer(h, &len);
        check("... RTF: its text and formats", len > 20 && w && !wcsncmp(w, L"{\\rtf1", 6) && wcsstr(w, L"\\b w\\plain") != 0);
        p_hdelete(h);
        wdoc->lpVtbl->Release(wdoc);
    } else check("Microsoft.UI.Text's ITextDocument", 0);
    /* plain text: its text, the one format */
    host.bits = bits;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"q{");
    stream_out(SF_RTF, &k, 4096, 0, &es);
    check("plain text: RTF of its text", has(k.buf, " q\\{}") && !has(k.buf, "\\b "));
    msg(WM_SETTEXT, 0, (LPARAM)L"");
}

/* ---- lists (XAML text input, part 15) ----------------------------------- */
#define LISTALL (PFM_NUMBERING | PFM_NUMBERINGSTART | PFM_NUMBERINGSTYLE | PFM_NUMBERINGTAB)
static LRESULT set_list(WPARAM wp, DWORD mask, WORD type, WORD start, WORD style, WORD tab)
{
    PARAFORMAT2 pf;
    memset(&pf, 0, sizeof(pf));
    pf.pf.cbSize = sizeof(pf);
    pf.pf.dwMask = mask;
    pf.pf.wNumbering = type;
    pf.wNumberingStart = start;
    pf.wNumberingStyle = style;
    pf.wNumberingTab = tab;
    return msg(EM_SETPARAFORMAT, wp, (LPARAM)&pf);
}
static void draw_from(HDC dc, LONG top)           /* (drawn with the text @top pixels down at the bitmap's top) */
{
    RECTL rc = {0, -top, BW, BH};                 /* (the whole bitmap painted: the clip and background) */
    ts->lpVtbl->TxDraw(ts, DVASPECT_CONTENT, 0, 0, 0, dc, 0, &rc, 0, 0, 0, 0, TXTVIEW_ACTIVE);
    GdiFlush();
}
static int rightmost_dark(int x0, int x1, int rows)   /* (in columns [x0, x1) of the first @rows rows; -1: none) */
{
    int x, y;
    for (x = (x1 < BW ? x1 : BW) - 1; x >= x0; x--)
        for (y = 0; y < rows && y < BH; y++) {
            DWORD p = bits_of[y * BW + x];
            if (((p >> 16) & 0xff) < 128 && ((p >> 8) & 0xff) < 128 && (p & 0xff) < 128) return x;
        }
    return -1;
}
static int marker_at(HDC dc, LONG cp, int rows)   /* (the right end of the marker drawn before paragraph @cp) */
{
    draw_from(dc, y_at(cp));
    return rightmost_dark(0, 46, rows);
}
static void lists(HDC dc)
{
    static const IID iid_doc2_ = NOVA_IID_ITextDocument2;
    static const IID iid_wdoc = {0x1149d57d, 0x86a6, 0x59dd, {0x88, 0xd9, 0x19, 0x6f, 0x27, 0xbc, 0x5c, 0x85}};
    DWORD bits = host.bits;
    ITextDocument2 *d = 0;
    ITextRange2 *r = 0;
    IUnknown *para = 0, *doc = 0, *wr = 0, *wpf = 0;
    PARAFORMAT2 pf;
    LONG v = -1, oldbottom = host.client.bottom;
    INT32 wv = -1;
    float f = -1;
    int m1, m2, m3, rows;

    host.bits |= TXTBIT_RICHTEXT | TXTBIT_MULTILINE;
    host.client.bottom = 200;                     /* (room for the lines: no scrolling) */
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"a\r\nb\r\nc\r\nd");   /* (a 0, b 2, c 4, d 6: 7 long) */
    rows = (int)(y_at(2) - y_at(0));
    check("no list: the text at the left edge", x_at(0) == 0 && x_at(6) == 0);
    pf = para2_of(0, 0);
    check("EM_GETPARAFORMAT: no list (PFM_NUMBERING, 0)", (pf.pf.dwMask & PFM_NUMBERING) && pf.pf.wNumbering == 0);
    /* a numbered list: I), II), III), each paragraph's text after its
     * number's room (its wNumberingTab, 720 twips: 48 pixels) */
    set_sel(0, 7);
    check("EM_SETPARAFORMAT(PFM_NUMBERING ..) numbers the paragraphs", set_list(0, LISTALL, PFN_UCROMAN, 1, PFNS_PAREN, 720) != 0);
    check("... each one's text after its number's room", x_at(0) == 48 && x_at(2) == 48 && x_at(4) == 48 && x_at(6) == 48);
    pf = para2_of(2, 2);
    check("EM_GETPARAFORMAT: its list", (pf.pf.dwMask & LISTALL) == LISTALL && pf.pf.wNumbering == PFN_UCROMAN &&
          pf.wNumberingStart == 1 && pf.wNumberingStyle == PFNS_PAREN && pf.wNumberingTab == 720);
    m1 = marker_at(dc, 0, rows);
    m2 = marker_at(dc, 2, rows);
    m3 = marker_at(dc, 4, rows);
    check("... drawn I), II), III): each number after the one before", m1 > 4 && m2 > m1 && m3 > m2 && m3 < 46);
    set_sel(4, 4);
    set_list(0, PFM_NUMBERINGSTYLE, 0, 0, PFNS_PAREN | PFNS_NEWNUMBER, 0);
    check("PFNS_NEWNUMBER: the paragraph starts again from the start", marker_at(dc, 4, rows) == m1);
    check("... and the next goes on from it", marker_at(dc, 6, rows) == m2);
    set_sel(2, 2);
    set_list(0, PFM_NUMBERINGSTYLE, 0, 0, PFNS_NONUMBER, 0);
    check("PFNS_NONUMBER: no number shown, the text where it was", marker_at(dc, 2, rows) < 0 && x_at(2) == 48);
    ctrl_key('Z');
    check("Ctrl+Z undoes it", para2_of(2, 2).wNumberingStyle == PFNS_PAREN && marker_at(dc, 2, rows) == m2);
    set_sel(0, 0);
    set_list(0, PFM_NUMBERINGSTART, 0, 3, 0, 0);
    check("PFM_NUMBERINGSTART: the list numbered from it", marker_at(dc, 0, rows) == m3);
    set_sel(0, 7);
    set_list(0, PFM_NUMBERING, PFN_BULLET, 0, 0, 0);
    m1 = marker_at(dc, 0, rows);
    check("a bulleted list: a bullet before each paragraph", m1 > 0 && m1 < 46 && marker_at(dc, 4, rows) == m1 && x_at(4) == 48);
    set_sel(1, 1);
    type(L"\r");
    check("Enter in a list paragraph: the new one is in the list", para2_of(2, 2).pf.wNumbering == PFN_BULLET && x_at(2) == 48);
    ctrl_key('Z');
    set_sel(0, 7);
    set_list(0, PFM_NUMBERINGTAB, 0, 0, 0, 0);
    check("no wNumberingTab: a quarter inch at least, or the marker's width", x_at(0) >= 24 && x_at(0) < 48);
    check("a list type past PFN_UCROMAN: refused", set_list(0, PFM_NUMBERING, 7, 0, 0, 0) == 0);
    set_list(0, PFM_NUMBERING, 0, 0, 0, 0);
    check("PFM_NUMBERING 0: no list again", x_at(0) == 0 && x_at(6) == 0);
    /* the Text Object Model's: the type with its style, the start, the tab in points */
    msg(WM_SETTEXT, 0, (LPARAM)L"a\r\nb");
    ts->lpVtbl->QueryInterface(ts, &iid_doc2_, (void **)&d);
    if (d) d->lpVtbl->Range2(d, 0, 0, &r);
    if (r) r->lpVtbl->GetPara(r, (void **)&para);
    if (para) {
        PSLOT(para, 28, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(para, 2 | 0x20000);   /* SetListType(tomListNumberAsArabic | tomListPeriod) */
        PSLOT(para, 24, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(para, 5);             /* SetListStart */
        PSLOT(para, 26, HRESULT (STDMETHODCALLTYPE *)(void *, float))(para, 36.0f);        /* SetListTab */
        PSLOT(para, 27, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(para, &v);           /* GetListType */
        pf = para2_of(0, 0);
        check("ITextPara.SetListType, SetListStart, SetListTab", v == (2 | 0x20000) && pf.pf.wNumbering == PFN_ARABIC &&
              pf.wNumberingStyle == PFNS_PERIOD && pf.wNumberingStart == 5 && pf.wNumberingTab == 720 && x_at(0) == 48);
        v = -1;
        PSLOT(para, 23, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(para, &v);           /* GetListStart */
        PSLOT(para, 25, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(para, &f);          /* GetListTab */
        check("ITextPara.GetListStart, GetListTab", v == 5 && f == 36.0f);
        r->lpVtbl->SetEnd(r, 3);
        v = 0;
        PSLOT(para, 27, HRESULT (STDMETHODCALLTYPE *)(void *, LONG *))(para, &v);
        check("... live: over a list and a paragraph not in one, tomUndefined", v == tomUndefined);
        check("ITextPara.SetListType: a type past tomListNumberAsUCRoman refused",
              PSLOT(para, 28, HRESULT (STDMETHODCALLTYPE *)(void *, LONG))(para, 7) == E_INVALIDARG);
        para->lpVtbl->Release(para);
    } else check("ITextRange.GetPara", 0);
    if (r) r->lpVtbl->Release(r);
    if (d) d->lpVtbl->Release(d);
    /* the Windows Runtime's: ListType (a MarkerType), ListStyle (a MarkerStyle), ListStart, ListTab */
    ts->lpVtbl->QueryInterface(ts, &iid_wdoc, (void **)&doc);
    if (doc) WSLOT(doc, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32, INT32, void **))(doc, 0, 1, (void **)&wr);
    if (wr) WSLOT(wr, 13, HRESULT (STDMETHODCALLTYPE *)(void *, void **))(wr, (void **)&wpf);   /* get_ParagraphFormat */
    if (wpf) {
        INT32 ws = -1, wst = -1;
        WSLOT(wpf, 20, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wpf, &wv);   /* get_ListType */
        WSLOT(wpf, 16, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wpf, &ws);   /* get_ListStyle */
        WSLOT(wpf, 14, HRESULT (STDMETHODCALLTYPE *)(void *, INT32 *))(wpf, &wst);  /* get_ListStart */
        f = -1;
        WSLOT(wpf, 18, HRESULT (STDMETHODCALLTYPE *)(void *, float *))(wpf, &f);    /* get_ListTab */
        check("ITextParagraphFormat: ListType Arabic, ListStyle Period, ListStart, ListTab", wv == 3 && ws == 3 && wst == 5 && f == 36.0f);
        WSLOT(wpf, 21, HRESULT (STDMETHODCALLTYPE *)(void *, INT32))(wpf, 5);       /* put_ListType(UppercaseEnglishLetter) */
        pf = para2_of(0, 0);
        check("... put_ListType: the type set, the style kept", pf.pf.wNumbering == PFN_UCLETTER && pf.wNumberingStyle == PFNS_PERIOD);
        WSLOT(wpf, 17, HRESULT (STDMETHODCALLTYPE *)(void *, INT32))(wpf, 2);       /* put_ListStyle(Parentheses) */
        pf = para2_of(0, 0);
        check("... put_ListStyle: the style set, the type kept", pf.pf.wNumbering == PFN_UCLETTER && pf.wNumberingStyle == PFNS_PARENS);
        WSLOT(wpf, 21, HRESULT (STDMETHODCALLTYPE *)(void *, INT32))(wpf, 1);       /* put_ListType(None) */
        check("... put_ListType(None): no list", para2_of(0, 0).pf.wNumbering == 0 && x_at(0) == 0);
        wpf->lpVtbl->Release(wpf);
    } else check("ITextRange.ParagraphFormat", 0);
    if (wr) wr->lpVtbl->Release(wr);
    if (doc) doc->lpVtbl->Release(doc);
    set_sel(0, 3);
    set_list(0, LISTALL, 0, 0, 0, 0);             /* (the final paragraph's own list outlives WM_SETTEXT) */
    /* plain text: one paragraph format; SPF_SETDEFAULT sets the default's */
    host.bits &= ~(TXTBIT_RICHTEXT | TXTBIT_MULTILINE);
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
    msg(WM_SETTEXT, 0, (LPARAM)L"ab");
    set_list(SPF_SETDEFAULT, PFM_NUMBERING | PFM_NUMBERINGTAB, PFN_BULLET, 0, 0, 720);
    check("plain text: SPF_SETDEFAULT's bullet", para2_of(0, 0).pf.wNumbering == PFN_BULLET && x_at(0) == 48);
    set_list(SPF_SETDEFAULT, LISTALL, 0, 0, 0, 0);
    check("... cleared: no list again", x_at(0) == 0);
    msg(WM_SETTEXT, 0, (LPARAM)L"");
    host.bits = bits;
    host.client.bottom = oldbottom;
    ts->lpVtbl->OnTxPropertyBitsChange(ts, TXTBIT_RICHTEXT | TXTBIT_MULTILINE, host.bits);
}

int main(void)
{
    HMODULE m = LoadLibraryW(L"WinUIEdit.dll");
    PCREATETEXTSERVICES create_fn;
    PSHUTDOWNTEXTSERVICES shutdown_fn;
    IUnknown *unk = 0, *unk2 = 0;
    ITextServices2 *ts1 = 0;
    HDC dc = CreateCompatibleDC(0);
    HBITMAP bmp = make_bitmap(dc), oldbmp;

    printf("textservtest: the windowless Rich Edit (%d-bit)\n", (int)sizeof(void *) * 8);
    check("WinUIEdit.dll loads", m != 0);
    if (!m) goto done;
    exports(m, "WinUIEdit.dll");
    create_fn = (PCREATETEXTSERVICES)GetProcAddress(m, "CreateTextServices");
    shutdown_fn = (PSHUTDOWNTEXTSERVICES)GetProcAddress(m, "ShutdownTextServices");
    if (!create_fn || !shutdown_fn || !bmp) goto done;
    oldbmp = SelectObject(dc, bmp);

    host_init(&host, 0, BW, dc);
    ts = create(create_fn, &host, &unk);
    check("CreateTextServices, then ITextServices2", ts != 0);
    if (!ts) goto done;
    check("CreateTextServices does not AddRef the host", host.ref == 1);
    ts->lpVtbl->QueryInterface(ts, &iid_unknown, (void **)&unk2);
    ts->lpVtbl->QueryInterface(ts, &iid_ts, (void **)&ts1);
    check("QueryInterface: IUnknown and ITextServices", unk2 == unk && ts1 == ts);
    if (unk2) unk2->lpVtbl->Release(unk2);
    if (ts1) ts1->lpVtbl->Release(ts1);
    ts->lpVtbl->OnTxInPlaceActivate(ts, &host.client);

    typing();
    selection_and_clipboard();
    limits();
    mouse();
    multiline();
    drawing(dc);
    password(dc);
    tom(m);
    requests();
    context_menu();
    winrt();
    formatting(dc);
    alignment(dc);
    indents(dc);
    spacing(dc);
    fonts(dc);
    highlights(dc);
    tabs(dc);
    lists(dc);
    scripts(dc);
    caps(dc);
    positions(dc);
    hiddentext(dc);
    rtf();
    rtf_out();
    drawd2d(dc);
    others();

    check("ShutdownTextServices", shutdown_fn(unk) == S_OK);
    ts->lpVtbl->Release(ts);
    check("the last Release", unk->lpVtbl->Release(unk) == 0);
    if (kept) {
        LONG cp = 0;
        check("a range kept after the text services: CO_E_RELEASED", kept->lpVtbl->GetStart(kept, &cp) == (HRESULT)0x800401ff);
        kept->lpVtbl->Release(kept);
    }
    check("the host was never AddRef'd for good", host.ref == 1);
    SelectObject(dc, oldbmp);
done:
    printf("textservtest: %d passed, %d failed\n", pass, fail);
    return fail != 0;
}
