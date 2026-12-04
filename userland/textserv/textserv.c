/*
 * textserv.c — the windowless Rich Edit: CreateTextServices and its
 * ITextServices2 object, built into WinUIEdit.dll (which XAML's TextBox,
 * PasswordBox and RichEditBox load), msftedit.dll and riched20.dll.
 *
 * The program hosting the text implements ITextHost (novatextserv.h): it
 * owns the window, the caret, the clipboard's owner window, the colours
 * and the default character format, and draws when the text services ask.
 * The text services keep the text (paragraphs end in '\r', as Rich Edit's
 * do), the selection, undo and redo, and answer the Rich Edit messages
 * the host passes on with TxSendMessage: typing (WM_CHAR), the editing
 * keys (WM_KEYDOWN: arrows, Home, End, Delete, with Shift extending the
 * selection and Ctrl moving by words; Ctrl+A, C, X, V, Z and Y), the mouse
 * (click, Shift+click, drag and double-click to select a word), the
 * clipboard (WM_COPY, WM_CUT, WM_PASTE, WM_CLEAR; a password box refuses
 * to copy or cut), and the text and selection messages (WM_SETTEXT,
 * WM_GETTEXT, EM_GETTEXTEX, EM_SETTEXTEX, EM_EXSETSEL, EM_REPLACESEL,
 * EM_GETTEXTRANGE, EM_POSFROMCHAR, EM_CHARFROMPOS, line messages, limits,
 * read-only, the event mask, modify flag and undo).  Changes are reported
 * to the host by TxNotify (EN_CHANGE, EN_SELCHANGE, EN_MAXTEXT) as its
 * event mask asks, and a cut, copy or paste key is offered to the host
 * first (WinUIEdit's EN_CUTREQUESTED, EN_COPYREQUESTED, EN_PASTEREQUESTED,
 * which XAML's text boxes answer with their clipboard events), and drawn by TxDraw on the host's device context in
 * the host's character format: the text, or the password character for
 * each character, with the selection highlighted, single-line text
 * scrolled to keep the caret in view and multi-line text word-wrapped.
 *
 * TxDrawD2D draws the same onto a Direct2D render target (XAML's text
 * boxes draw that way): with DirectWrite glyph runs in the face the host's
 * IProvideFontInfo names, when it has one (XAML's TextServicesHost:
 * dwtext.c), else through a bitmap.  XAML's pointer input arrives as
 * EM_MOUSEINPUT.  The Text Object Model over the same text
 * (ITextDocument2 by QueryInterface, IRichEditOle by EM_GETOLEINTERFACE,
 * its ranges and selection) is tom.c, its format objects tomfmt.c, and
 * its Windows Runtime face (Microsoft.UI.Text's ITextDocument, a XAML
 * RichEditBox's Document) winrtdoc.c.  Plain
 * text in one character format.  Written from the Rich Edit and text
 * services documentation.
 */
#include "tsint.h"

int _fltused = 0x9875;                            /* floating point in use (Direct2D's rectangles, the tab stop) */

GDIAPI BOOL GetTextExtentExPointW(HDC dc, LPCWSTR s, int n, int max, LPINT fit, LPINT dx, LPSIZE size);

/* the IIDs the three DLLs export as data (XAML checks them by GetProcAddress) */
__declspec(dllexport) const IID IID_ITextServices  = NOVA_IID_ITextServices;
__declspec(dllexport) const IID IID_ITextServices2 = NOVA_IID_ITextServices2;
__declspec(dllexport) const IID IID_ITextHost      = NOVA_IID_ITextHost;
__declspec(dllexport) const IID IID_ITextHost2     = NOVA_IID_ITextHost2;
__declspec(dllexport) const IID IID_ITextDocument2 = NOVA_IID_ITextDocument2;
__declspec(dllexport) const IID IID_IRicheditWindowlessAccessibility = NOVA_IID_IRicheditWindowlessAccessibility;
__declspec(dllexport) const IID IID_IRichEditOle   = NOVA_IID_IRichEditOle;
__declspec(dllexport) const IID IID_IRichEditOleCallback = NOVA_IID_IRichEditOleCallback;
static const IID iid_unknown = {0x00000000, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

/* ---- memory ------------------------------------------------------------- */
void *alloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1); }
void release(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

static BOOL reserve(TS *t, LONG n)
{
    WCHAR *b;
    LONG cap;
    if (n + 1 <= t->cap) return TRUE;
    cap = t->cap ? t->cap : 64;
    while (cap < n + 1) cap *= 2;
    if (!(b = alloc(cap * sizeof(WCHAR)))) return FALSE;
    if (!fmt_reserve(t, cap)) { release(b); return FALSE; }
    if (t->text) { memcpy(b, t->text, t->len * sizeof(WCHAR)); release(t->text); }
    t->text = b;
    t->cap = cap;
    return TRUE;
}

/* ---- the host ----------------------------------------------------------- */

static void notify(TS *t, DWORD code, void *data)
{
    if (t->host) HOST(t)->TxNotify(t->host, code, data);
}

/* ---- links (EM_AUTOURLDETECT; the Rich Edit window, part 2) -------------
 * With automatic URL detection on, text that starts with a scheme
 * (http://, https://, ftp://, mailto:, file:, news:, telnet:) or www. at
 * a word's start, up to the next space, is a link: drawn underlined in the
 * link colour, the hand cursor over it, and EN_LINK to the host for the
 * mouse's messages there (ENM_LINK).  A trailing full stop, comma, colon,
 * semicolon, quote, ! or ? is not part of it, nor a closing bracket it did
 * not open. */
static BOOL url_space(WCHAR c) { return c <= L' ' || c == 0xa0 || c == L'<' || c == L'>' || c == L'"' || c == 0xfffc; }
static BOOL url_trail(WCHAR c) { return c == L'.' || c == L',' || c == L':' || c == L';' || c == L'!' || c == L'?' || c == L'\''; }
static BOOL url_word(WCHAR c) { return IsCharAlphaNumericW(c) || c == L'_' || c == L'@' || c == L'/' || c == L'.'; }

static LONG url_scheme(const WCHAR *s, LONG n)
{
    static const WCHAR *const schemes[] = { L"http://", L"https://", L"ftp://", L"mailto:", L"file:", L"news:", L"telnet:", L"www." };
    int k;
    for (k = 0; k < (int)(sizeof(schemes) / sizeof(schemes[0])); k++) {
        const WCHAR *p = schemes[k];
        LONG i = 0;
        while (p[i] && i < n && (WCHAR)(UINT_PTR)CharLowerW((LPWSTR)(UINT_PTR)s[i]) == p[i]) i++;
        if (!p[i]) return i;
    }
    return 0;
}

static void find_links(TS *t)
{
    LONG i = 0;
    t->nlinks = 0;
    if (!t->urls) return;
    while (i < t->len) {
        LONG k, e, open = 0;
        if ((i && url_word(t->text[i - 1])) || !(k = url_scheme(t->text + i, t->len - i))) { i++; continue; }
        for (e = i + k; e < t->len && !url_space(t->text[e]); e++) {
            if (t->text[e] == L'(') open++;
            else if (t->text[e] == L')') { if (!open) break; open--; }
        }
        while (e > i + k && url_trail(t->text[e - 1])) e--;
        if (e > i + k) {
            if (t->nlinks + 2 > t->linkcap) {
                int cap = t->linkcap ? t->linkcap * 2 : 16;
                LONG *l = alloc((SIZE_T)cap * sizeof(LONG));
                if (!l) return;
                if (t->links) { memcpy(l, t->links, (SIZE_T)t->nlinks * sizeof(LONG)); release(t->links); }
                t->links = l;
                t->linkcap = cap;
            }
            t->links[t->nlinks++] = i;
            t->links[t->nlinks++] = e;
        }
        i = e > i ? e : i + 1;
    }
}

/* the link character position @cp is in, as @cr (FALSE: none) */
static BOOL link_at(TS *t, LONG cp, CHARRANGE *cr)
{
    int lo = 0, hi = t->nlinks / 2;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (cp < t->links[mid * 2]) hi = mid;
        else if (cp >= t->links[mid * 2 + 1]) lo = mid + 1;
        else {
            if (cr) { cr->cpMin = t->links[mid * 2]; cr->cpMax = t->links[mid * 2 + 1]; }
            return TRUE;
        }
    }
    return FALSE;
}

static void refresh_bits(TS *t)
{
    DWORD b = 0, max = 0;
    WCHAR ch = L'*';
    if (!t->host) return;
    if (HOST(t)->TxGetPropertyBits(t->host, 0xffffffff, &b) == S_OK) t->bits = b;
    if (HOST(t)->TxGetMaxLength(t->host, &max) == S_OK && max) t->maxlen = max;
    if ((t->bits & TXTBIT_USEPASSWORD) && HOST(t)->TxGetPasswordChar(t->host, &ch) == S_OK && ch) t->pwch = ch;
    t->dirty = TRUE;
}

static COLORREF syscolor(TS *t, int index)
{
    return t->host ? HOST(t)->TxGetSysColor(t->host, index) : GetSysColor(index);
}

/* The default character format: the host's, until EM_SETCHARFORMAT changes it */
static void refresh_format(TS *t)
{
    const CHARFORMATW *cf = 0;
    LOGFONTW lf;
    if (t->host && HOST(t)->TxGetCharFormat(t->host, &cf) == S_OK && cf) {
        UINT n = cf->cbSize < sizeof(t->cf) ? cf->cbSize : sizeof(t->cf);
        memset(&t->cf, 0, sizeof(t->cf));
        memcpy(&t->cf, cf, n >= sizeof(CHARFORMATW) ? n : sizeof(CHARFORMATW));
        if (n < sizeof(CHARFORMAT2W)) t->cf.cf.dwMask &= ~CFM_BACKCOLOR;   /* (a CHARFORMAT's: no highlight) */
    }
    t->cf.cf.cbSize = sizeof(t->cf);
    if (!t->cf.cf.szFaceName[0]) memcpy(t->cf.cf.szFaceName, L"Segoe UI", 9 * sizeof(WCHAR));
    if (!t->cf.cf.yHeight) t->cf.cf.yHeight = 180;          /* 9 points */
    memset(&lf, 0, sizeof(lf));
    lf.lfHeight = -(t->cf.cf.yHeight * 96 + 720) / 1440;   /* twips at 96 dpi */
    lf.lfWeight = (t->cf.cf.dwEffects & CFE_BOLD) ? FW_BOLD : FW_NORMAL;
    if (t->cf.wWeight && t->cf.cf.cbSize >= sizeof(CHARFORMAT2W)) lf.lfWeight = t->cf.wWeight;
    lf.lfItalic = (t->cf.cf.dwEffects & CFE_ITALIC) != 0;
    lf.lfCharSet = DEFAULT_CHARSET;
    memcpy(lf.lfFaceName, t->cf.cf.szFaceName, sizeof(lf.lfFaceName));
    lf.lfFaceName[31] = 0;
    if (t->font) DeleteObject(t->font);
    t->font = CreateFontIndirectW(&lf);
    fmt_free_fonts(t);                            /* (the formats' fonts are the default's face and size) */
    t->lineh = 0;
    t->dirty = TRUE;
    dw_refresh(t);                                /* (the host's DirectWrite face, when it gives one) */
}

/* EM_SETCHARFORMAT's change of the default format (and plain text's) */
void set_default_format(TS *t, const CHARFORMATW *cf)
{
    static const DWORD effects[] = { CFM_BOLD, CFM_ITALIC, CFM_UNDERLINE, CFM_STRIKEOUT, CFE_SUBSCRIPT, CFE_SUPERSCRIPT, CFE_SMALLCAPS, CFE_ALLCAPS, CFE_HIDDEN };
    int i;
    if (cf->dwMask & CFM_FACE) memcpy(t->cf.cf.szFaceName, cf->szFaceName, sizeof(cf->szFaceName));
    if (cf->dwMask & CFM_SIZE) t->cf.cf.yHeight = cf->yHeight;
    if (cf->dwMask & CFM_COLOR) {
        t->cf.cf.crTextColor = cf->crTextColor;
        t->cf.cf.dwEffects = (t->cf.cf.dwEffects & ~CFE_AUTOCOLOR) | (cf->dwEffects & CFE_AUTOCOLOR);
    }
    for (i = 0; i < 9; i++)                       /* (the CFE_ bit is the CFM_ one) */
        if (cf->dwMask & effects[i]) t->cf.cf.dwEffects = (t->cf.cf.dwEffects & ~effects[i]) | (cf->dwEffects & effects[i]);
    if (cf->dwMask & CFM_BOLD) t->cf.wWeight = 0;
    if (cf->dwMask & CFM_OFFSET) t->cf.cf.yOffset = cf->yOffset;   /* (part 18) */
    if (CF_MASK(cf) & CFM_SPACING) t->cf.sSpacing = ((const CHARFORMAT2W *)cf)->sSpacing;
    if (CF_MASK(cf) & CFM_BACKCOLOR) {            /* (the highlight: a CHARFORMAT2's) */
        t->cf.crBackColor = ((const CHARFORMAT2W *)cf)->crBackColor;
        t->cf.cf.dwEffects = (t->cf.cf.dwEffects & ~CFE_AUTOBACKCOLOR) | (cf->dwEffects & CFE_AUTOBACKCOLOR);
    }
    t->cf.cf.dwMask |= cf->dwMask & (CF_MASK(cf) | ~FMT_MASK);
    {   /* (the font, without reading the host's format again) */
        ITextHost *h = t->host;
        t->host = 0;
        refresh_format(t);
        t->host = h;
    }
    redraw(t);
}

/* A device context to measure with: TxDraw's, the host's, or our own */
static HDC get_dc(TS *t, BOOL *host)
{
    HDC dc = 0;
    *host = FALSE;
    if (t->drawdc) dc = t->drawdc;
    else if (t->host && (dc = HOST(t)->TxGetDC(t->host))) *host = TRUE;
    else {
        if (!t->memdc) t->memdc = CreateCompatibleDC(0);
        dc = t->memdc;
    }
    return dc;
}

static void put_dc(TS *t, HDC dc, BOOL host)
{
    if (host) HOST(t)->TxReleaseDC(t->host, dc);
}

/* ---- layout ------------------------------------------------------------- */
/* the widths of @n characters @s in font @key, cumulative, into dx */
static void measure_part(TS *t, HDC dc, int key, const WCHAR *s, LONG n, int *dx, SIZE *sz)
{
    HGDIOBJ old;
    LONG i;
    if (dw_measure(t, key, s, n, dx, sz)) return; /* (the host's DirectWrite faces: dwtext.c) */
    if (!dc) return;
    old = SelectObject(dc, fmt_font(t, key));
    if (!GetTextExtentExPointW(dc, s, (int)n, 0, 0, dx, sz)) {
        int x = 0;                                /* (fallback: one at a time) */
        for (i = 0; i < n; i++) { SIZE c; GetTextExtentPoint32W(dc, s + i, 1, &c); x += c.cx; if (dx) dx[i] = x; }
        sz->cx = x;
    }
    SelectObject(dc, old);
}

/* the room the list marker of the paragraph holding @start takes before
 * its text (part 15): the paragraph being laid out's, else its lines' */
static LONG list_room(TS *t, LONG start)
{
    LONG p = start;
    int l;
    while (p > 0 && t->text[p - 1] != L'\r') p--;
    if (p == t->leadp) return t->leadx;
    if (t->nlines <= 0) return 0;
    l = line_of(t, start);
    return l >= 0 && t->lines[l].start <= start ? t->lines[l].list : 0;
}

/* where a line starting at @start begins, in pixels from its paragraph's
 * left: its paragraph's first line's indent, or (a wrapped line) the
 * others', and (part 15) its list marker's room after it */
static LONG line_origin(TS *t, LONG start)
{
    LONG v[NPARA], x;
    para_indents(t, start, v);
    x = (start == 0 || t->text[start - 1] == L'\r') ? v[IND_START] : v[IND_START] + v[IND_OFFSET];
    return (x > 0 ? x / 15 : 0) + list_room(t, start);
}

/* the widths of [start, start+n) as shown, cumulative, into dx: each run
 * of characters in one font (rich text's bold and italic) measured in it,
 * and each tab as wide as takes it to its paragraph's next tab stop (part
 * 12; @start is where a line starts): a left stop's start, or (part 13)
 * a centred stop's middle, a right stop's end or a decimal stop's point
 * of the text up to the next tab, measured past @n where it goes on */
void measure(TS *t, HDC dc, LONG start, LONG n, int *dx, SIZE *sz)
{
    WCHAR stackbuf[256], *s = stackbuf;
    LONG i, j, k, m = n;
    SIZE dummy;
    int base = 0, *w = dx;
    BOOL tabs = FALSE;
    TABS ts;
    if (!sz) sz = &dummy;
    sz->cx = sz->cy = 0;
    if (n <= 0) return;
    for (i = 0; i < n && shown(t, start + i) != L'\t'; i++) ;
    if (i < n) {
        tabs = TRUE;
        para_tabs(t, start, &ts);
        for (k = 0; k < ts.n; k++) {              /* (an aligned stop: the text after the last tab, whole) */
            int a = (ts.pos[k] >> 24) & 0xf;
            if (a >= 1 && a <= 3) break;
        }
        if (k < ts.n)
            while (start + m < t->len && t->text[start + m] != L'\t' && t->text[start + m] != L'\r') m++;
    }
    if ((m > n || !dx) && !(w = alloc(m * sizeof(int)))) return;   /* (widths always: the spacing after each character needs them) */
    if (m > 256 && !(s = alloc(m * sizeof(WCHAR)))) { if (w != dx) release(w); return; }
    for (i = 0; i < m; i++) {
        s[i] = shown(t, start + i);
        if (s[i] == L'\t') s[i] = L' ';
    }
    for (i = 0; i < m; i = j) {
        int key = char_key(t, start + i);         /* (part 17: a small capital's own) */
        SIZE part = {0, 0};
        for (j = i + 1; j < m && char_key(t, start + j) == key; j++) ;
        measure_part(t, dc, key, s + i, j - i, w + i, &part);
        {                                         /* (part 18: each character's spacing after it, none taking it back past its start) */
            LONG extra = 0, last = 0;
            for (k = i; k < j; k++) {
                LONG nat = w[k], gap = fmt_gap(t, fmt_at(t, start + k));
                if (gap < last - nat || hidden(t, start + k)) gap = last - nat;   /* (hidden text: no width, part 19) */
                last = nat;
                extra += gap;
                w[k] += base + extra;
            }
            part.cx += extra;
        }
        base += part.cx;
        if (i < n && part.cy > sz->cy) sz->cy = part.cy;
    }
    if (tabs) {                                   /* (each tab widened to its stop, what follows moved with it) */
        LONG org = line_origin(t, start), grow = 0;
        for (i = 0; i < m; i++) {
            LONG raw = w[i], left, stop, end, wide, point, d;
            int a;
            w[i] += grow;
            if (shown(t, start + i) != L'\t' || hidden(t, start + i)) continue;
            left = i ? w[i - 1] : 0;
            stop = tab_next(t, &ts, org + left, &a, 0) - org;
            for (j = i + 1; j < m && shown(t, start + j) != L'\t'; j++) ;
            wide = j > i + 1 ? w[j - 1] - raw : 0;   /* (the text up to the next tab, not yet moved) */
            for (d = i + 1; d < j && t->text[start + d] != L'.'; d++) ;
            point = d > i + 1 ? w[d - 1] - raw : 0;
            end = a == 1 ? stop - wide / 2 : a == 2 ? stop - wide : a == 3 ? stop - (d < j ? point : wide) : stop;
            if (end < left) end = left;           /* (no room: the text goes on from the tab) */
            grow = end - raw;
            w[i] = end;
        }
        sz->cx = w[n - 1];
    } else sz->cx = base;
    if (dx && dx != w) memcpy(dx, w, n * sizeof(int));
    if (w != dx) release(w);
    if (s != stackbuf) release(s);
}

/* (the shift of a line of width @lw in @w: its paragraph's alignment, @align) */
static LONG align_shift(int align, LONG lw, LONG w)
{
    LONG d = w - lw;
    if (w <= 0 || d <= 0) return 0;
    return align == PFA_CENTER ? d / 2 : align == PFA_RIGHT ? d - 1 : 0;
}

static void add_line(TS *t, LONG start, LONG len, LONG width)
{
    if (t->nlines == t->linecap) {
        int cap = t->linecap ? t->linecap * 2 : 16;
        LINE *l = alloc(cap * sizeof(LINE));
        if (!l) return;
        if (t->lines) { memcpy(l, t->lines, t->nlines * sizeof(LINE)); release(t->lines); }
        t->lines = l;
        t->linecap = cap;
    }
    t->lines[t->nlines].start = start;
    t->lines[t->nlines].len = len;
    t->lines[t->nlines].width = width;
    t->lines[t->nlines].shift = 0;
    t->lines[t->nlines].pad = 0;
    t->lines[t->nlines].y = t->lines[t->nlines].h = t->lines[t->nlines].asc = 0;
    t->lines[t->nlines].lead = t->lines[t->nlines].trail = 0;
    t->lines[t->nlines].list = t->lines[t->nlines].mark = 0;
    t->nlines++;
}

/* a line's height and baseline: its tallest font's ascent over its
 * deepest's descent, its characters' and (the paragraph's last line) its
 * mark's; an empty final paragraph's from the mark before it (rich text:
 * plain text's lines are all the default font's) */
static void line_metrics(TS *t, HDC dc, LINE *ln)
{
    LONG i, end = ln->start + ln->len, asc = 0, desc = 0, h, a;
    int prev = -1;
    if (!RICH(t)) { ln->h = t->lineh; ln->asc = t->ascent; return; }
    if (end < t->len && t->text[end] == L'\r') end++;
    i = ln->start;
    if (i == end && i > 0) i--;                   /* (the empty final paragraph) */
    if (i == end) { ln->h = t->lineh; ln->asc = t->ascent; return; }
    for (; i < end; i++) {
        int f = fmt_at(t, i), k;
        if (f == prev) continue;
        prev = f;
        k = fmt_key(t, f);
        fmt_metrics(t, dc, k, &h, &a);
        a += fmt_lift(t, f);                      /* (a superscript's top higher, a subscript's bottom lower, part 16; and offset text's, part 18) */
        if (a > asc) asc = a;
        if (h - a > desc) desc = h - a;
    }
    ln->asc = asc;
    ln->h = asc + desc > 0 ? asc + desc : 1;
}

/* the line at @y from the text's top (the first above it, the last below):
 * its own space above and below it with it */
int line_at_y(TS *t, LONG y)
{
    int i;
    for (i = 0; i + 1 < t->nlines; i++)
        if (y < t->lines[i].y + t->lines[i].h + t->lines[i].trail) return i;
    return t->nlines > 0 ? t->nlines - 1 : 0;
}

/* a line @h high's pitch by its paragraph's line spacing (XAML text input,
 * part 10; PARAFORMAT2's rules): single, one and a half, double, at least
 * and exactly dyLineSpacing twips, and dyLineSpacing / 20 lines */
static LONG line_pitch(LONG h, const LONG v[NPARA])
{
    LONG x = v[IND_LINE];
    switch (v[IND_RULE]) {
    case 1: return h * 3 / 2;
    case 2: return h * 2;
    case 3: return x / 15 > h ? x / 15 : h;
    case 4: return x > 0 ? (x / 15 > 0 ? x / 15 : 1) : h;
    case 5: return x > 0 ? (h * x + 10) / 20 : h;
    default: return h;
    }
}

/* the room a list paragraph's marker @buf (@k characters, in format @f)
 * takes before its text (part 15): the marker and a space, and at least
 * its wNumberingTab (or, with none, a quarter of an inch) */
static LONG marker_room(TS *t, HDC dc, const LISTFMT *lf, const WCHAR *buf, int k, int f)
{
    WCHAR m[20];
    SIZE sz = {0, 0};
    LONG least = lf->tab > 0 ? lf->tab / 15 : 24;
    memcpy(m, buf, k * sizeof(WCHAR));
    m[k] = L' ';
    measure_part(t, dc, fmt_key(t, f), m, k + 1, 0, &sz);
    return sz.cx > least ? sz.cx : least;
}

/* (the format a paragraph's marker is drawn in: its first character's, or
 * an empty one's mark's) */
static int marker_fmt(TS *t, LONG p)
{
    if (!t->len) return 0;
    return fmt_at(t, p < t->len ? p : t->len - 1);
}

int line_marker(TS *t, int l, WCHAR *buf, int *fmt)
{
    LISTFMT lf;
    LINE *ln;
    if (l < 0 || l >= t->nlines || !(ln = &t->lines[l])->mark) return 0;
    para_list(t, ln->start, &lf);
    *fmt = marker_fmt(t, ln->start);
    return list_text(&lf, ln->mark - 1, buf);
}

/* Breaks the text into lines: at each '\r', and (word wrap) where a line
 * would pass @width, after the last space that fits.  A list paragraph's
 * lines (part 15) leave room before their text for its marker, which its
 * first line shows: a bullet, or its number, the one after the paragraph
 * before's when that is a list of the same type (and the paragraph does
 * not start a new number, PFNS_NEWNUMBER), else wNumberingStart; a
 * PFNS_NONUMBER paragraph shows none and keeps the number before it. */
static void layout(TS *t, HDC dc, LONG width)
{
    LONG p = 0, prevn = 0;
    int prevtype = 0;
    HGDIOBJ old = SelectObject(dc, t->font);
    find_links(t);                                /* (the text changed: its links with it) */
    BOOL wrap = (t->bits & (TXTBIT_MULTILINE | TXTBIT_WORDWRAP)) == (TXTBIT_MULTILINE | TXTBIT_WORDWRAP) && width > 0;
    if (!t->lineh) {
        TEXTMETRICW tm;
        memset(&tm, 0, sizeof(tm));
        GetTextMetricsW(dc, &tm);
        t->lineh = tm.tmHeight > 0 ? tm.tmHeight : 16;
        t->ascent = tm.tmAscent > 0 ? tm.tmAscent : 12;
    }
    t->nlines = 0;
    t->aligned = FALSE;
    t->texth = 0;
    t->leadp = -1;
    for (;;) {
        LONG e = p, n, first, rest, right, v[NPARA], lead = 0, num = 0;
        int firstline = t->nlines, align, i;
        BOOL mark = FALSE;
        LISTFMT lf;
        para_indents(t, p, v);
        first = v[IND_START] > 0 ? v[IND_START] / 15 : 0;   /* (its indents, in pixels: 1440 twips an inch, 96 pixels) */
        rest = v[IND_START] + v[IND_OFFSET] > 0 ? (v[IND_START] + v[IND_OFFSET]) / 15 : 0;
        right = v[IND_RIGHT] > 0 ? v[IND_RIGHT] / 15 : 0;
        para_list(t, p, &lf);
        if (lf.type) {                            /* (a list paragraph: its number and its marker's room) */
            WCHAR buf[16];
            int k;
            BOOL cont = lf.type == prevtype && !(lf.style & PFNS_NEWNUMBER);
            mark = (lf.style & 0x0f00) != PFNS_NONUMBER;
            num = lf.type == PFN_BULLET ? 0 : mark ? (cont ? prevn + 1 : lf.start) : (cont ? prevn : lf.start - 1);
            k = list_text(&lf, num, buf);
            if (!mark) k = list_text(&lf, num + 1, buf);   /* (room as the next number's) */
            lead = marker_room(t, dc, &lf, buf, k, marker_fmt(t, p));
            first += lead;
            rest += lead;
            prevn = num;
        }
        prevtype = lf.type;
        t->leadp = p;
        t->leadx = lead;
        while (e < t->len && t->text[e] != L'\r') e++;
        n = e - p;
        if (n == 0) add_line(t, p, 0, 0);
        else {
            int *dx = alloc(n * sizeof(int));
            LONG s = p, k;
            BOOL tabbed = FALSE;
            SIZE sz;
            if (!dx) break;
            for (k = p; k < e && !tabbed; k++) tabbed = t->text[k] == L'\t';
            measure(t, dc, p, n, dx, &sz);
            while (s < e) {
                LONG base, brk = -1;
                if (tabbed && wrap && s > p) {    /* (a wrapped line's tabs go to the stops from its own start) */
                    LONG b0 = dx[s - p - 1];
                    measure(t, dc, s, e - s, dx + (s - p), 0);
                    for (k = s - p; k < n; k++) dx[k] += b0;
                }
                base = s > p ? dx[s - p - 1] : 0;
                k = s;
                LONG room = width - (s > p ? rest : first) - right;   /* (the line's width inside its indents) */
                if (room < 1) room = 1;
                if (!wrap) { add_line(t, s, e - s, dx[n - 1] - base); break; }
                while (k < e && dx[k - p] - base <= room) {
                    if (t->text[k] == L' ') brk = k + 1;
                    k++;
                }
                if (k == e) { add_line(t, s, e - s, dx[n - 1] - base); break; }
                if (brk <= s) brk = k > s ? k : s + 1;   /* no space: break the word */
                add_line(t, s, brk - s, dx[brk - p - 1] - base);
                s = brk;
            }
            release(dx);
        }
        /* the paragraph's lines move right by their indent and as its
         * alignment says, in the width inside its indents */
        align = para_align(t, p);
        if (align == PFA_CENTER || align == PFA_RIGHT || first || rest || right) {
            t->aligned = TRUE;
            for (i = firstline; i < t->nlines; i++) {
                LONG ind = i == firstline ? first : rest, room = width - ind - right;
                t->lines[i].pad = ind + right;
                t->lines[i].shift = ind + ((align == PFA_CENTER || align == PFA_RIGHT) ? align_shift(align, t->lines[i].width, room) : 0);
            }
        }
        for (i = firstline; i < t->nlines; i++) t->lines[i].list = lead;
        if (lf.type && mark && firstline < t->nlines) t->lines[firstline].mark = num + 1;
        /* each line's height, baseline and top: the paragraph's space
         * before above its first, its space after below its last, and its
         * line spacing's beyond a line's height above the line (an exact
         * spacing below the height overlaps the next) */
        for (i = firstline; i < t->nlines; i++) {
            LINE *ln = &t->lines[i];
            LONG pitch, extra;
            line_metrics(t, dc, ln);
            pitch = line_pitch(ln->h, v);
            extra = pitch - ln->h;
            ln->lead = (i == firstline && v[IND_BEFORE] > 0 ? v[IND_BEFORE] / 15 : 0) + (extra > 0 ? extra : 0);
            ln->trail = i + 1 == t->nlines && v[IND_AFTER] > 0 ? v[IND_AFTER] / 15 : 0;
            ln->y = t->texth + ln->lead;
            t->texth = ln->y + (extra > 0 ? ln->h : pitch) + ln->trail;
        }
        if (e >= t->len) break;
        p = e + 1;
    }
    t->leadp = -1;
    t->alignw = width;
    SelectObject(dc, old);
    t->layoutw = wrap ? width : 0;
    t->dirty = FALSE;
}

/* the lines must be laid out again for width @w */
static BOOL stale(TS *t, LONG w)
{
    return t->dirty || !t->nlines || ((t->bits & TXTBIT_WORDWRAP) && (t->bits & TXTBIT_MULTILINE) && w != t->layoutw)
        || (t->aligned && w != t->alignw);
}

void client_rect(TS *t, RECT *rc)
{
    RECT inset;
    if (t->host && HOST(t)->TxGetClientRect(t->host, rc) == S_OK) t->client = *rc;
    else *rc = t->client;
    if (t->host && HOST(t)->TxGetViewInset(t->host, &inset) == S_OK) {   /* (HIMETRIC) */
        rc->left += inset.left * 96 / 2540;
        rc->top += inset.top * 96 / 2540;
        rc->right -= inset.right * 96 / 2540;
        rc->bottom -= inset.bottom * 96 / 2540;
    }
}

void ensure_layout(TS *t)
{
    RECT rc;
    LONG w;
    client_rect(t, &rc);
    w = rc.right - rc.left;
    if (stale(t, w)) {
        BOOL host;
        HDC dc = get_dc(t, &host);
        layout(t, dc, w);
        put_dc(t, dc, host);
    }
}

int line_of(TS *t, LONG cp)
{
    int i;
    for (i = 0; i + 1 < t->nlines; i++)
        if (cp < t->lines[i + 1].start) return i;
    return t->nlines - 1;
}

/* x of character position @cp within its line (from the line's start, as
 * aligned) */
LONG x_of(TS *t, LONG cp)
{
    int l = line_of(t, cp);
    LONG n = cp - t->lines[l].start, x = t->lines[l].shift;
    if (n > 0) {
        BOOL host;
        HDC dc = get_dc(t, &host);
        HGDIOBJ old = SelectObject(dc, t->font);
        SIZE sz;
        measure(t, dc, t->lines[l].start, n, 0, &sz);
        x += sz.cx;
        SelectObject(dc, old);
        put_dc(t, dc, host);
    }
    return x;
}

/* the character position on line @l nearest x (from the line's start, as
 * aligned) */
LONG cp_at_x(TS *t, int l, LONG x)
{
    LINE *ln = &t->lines[l];
    LONG i, cp = ln->start + ln->len;
    BOOL host;
    HDC dc;
    HGDIOBJ old;
    int *dx;
    x -= ln->shift;
    if (x <= 0 || !ln->len) return ln->start;
    if (!(dx = alloc(ln->len * sizeof(int)))) return ln->start;
    dc = get_dc(t, &host);
    old = SelectObject(dc, t->font);
    measure(t, dc, ln->start, ln->len, dx, 0);
    SelectObject(dc, old);
    put_dc(t, dc, host);
    for (i = 0; i < ln->len; i++) {
        LONG left = i ? dx[i - 1] : 0;
        if (x < (left + dx[i]) / 2) { cp = ln->start + i; break; }
    }
    release(dx);
    /* a wrapped line's last position is the next line's first: stay on this one */
    if (cp == ln->start + ln->len && l + 1 < t->nlines && t->lines[l + 1].start == cp && cp > ln->start
        && t->text[cp - 1] == L' ')
        cp--;
    return cp;
}

/* the character position at client point (x, y) */
LONG hit(TS *t, LONG x, LONG y)
{
    RECT rc;
    int l;
    ensure_layout(t);
    client_rect(t, &rc);
    l = line_at_y(t, y - rc.top + t->scrolly);
    return cp_at_x(t, l, x - rc.left + t->scrollx);
}

/* ---- the caret and the view --------------------------------------------- */
static void caret_point(TS *t, POINT *pt)
{
    RECT rc;
    ensure_layout(t);
    client_rect(t, &rc);
    pt->x = rc.left + x_of(t, t->active) - t->scrollx;
    pt->y = rc.top + t->lines[line_of(t, t->active)].y - t->scrolly;
}

/* scrolls so character position @cp is inside the client area */
void scroll_to(TS *t, LONG cp)
{
    RECT rc;
    LONG x, y, w, h, lh, lead;
    ensure_layout(t);
    client_rect(t, &rc);
    w = rc.right - rc.left;
    h = rc.bottom - rc.top;
    x = x_of(t, cp);
    y = t->lines[line_of(t, cp)].y;
    lh = t->lines[line_of(t, cp)].h;
    lead = t->lines[line_of(t, cp)].lead;
    if (!(t->bits & TXTBIT_MULTILINE) || !(t->bits & TXTBIT_WORDWRAP)) {
        if (x - t->scrollx > w - 1) t->scrollx = x - w + 1;
        if (x < t->scrollx) t->scrollx = x;
    } else t->scrollx = 0;
    if (y + lh - t->scrolly > h) t->scrolly = y + lh - h;
    if (y < t->scrolly) t->scrolly = y;
    if (t->scrolly > y - lead) {                  /* (the space above it too, as far as the line still fits) */
        LONG s = y + lh - h;
        t->scrolly = s > y - lead ? s : y - lead;
    }
    if (t->scrollx < 0) t->scrollx = 0;
    if (t->scrolly < 0) t->scrolly = 0;
}

static void scroll_to_caret(TS *t) { scroll_to(t, t->active); }

static void update_caret(TS *t)
{
    POINT pt;
    LONG h;
    if (!t->host || !t->focus) return;
    caret_point(t, &pt);
    h = t->lines[line_of(t, t->active)].h;       /* (as tall as its line) */
    if (!t->caret || h != t->careth) {
        HOST(t)->TxCreateCaret(t->host, 0, 1, h);
        t->caret = TRUE;
        t->careth = h;
    }
    HOST(t)->TxSetCaretPos(t->host, pt.x, pt.y);
    HOST(t)->TxShowCaret(t->host, TRUE);
}

void redraw(TS *t)
{
    if (!t->host || t->frozen) return;            /* (ITextDocument::Freeze) */
    HOST(t)->TxInvalidateRect(t->host, 0, FALSE);
    HOST(t)->TxViewChange(t->host, TRUE);
}

void selection_changed(TS *t)
{
    scroll_to_caret(t);
    update_caret(t);
    redraw(t);
    if (t->mask & ENM_SELCHANGE) {
        SELCHANGE sc;
        memset(&sc, 0, sizeof(sc));
        sc.nmhdr.code = EN_SELCHANGE;
        sc.chrg.cpMin = selmin(t);
        sc.chrg.cpMax = selmax(t);
        sc.seltyp = sc.chrg.cpMin == sc.chrg.cpMax ? SEL_EMPTY : SEL_TEXT;
        notify(t, EN_SELCHANGE, &sc);
    }
}

/* ---- finding text (EM_FINDTEXT and its kin) ------------------------------ */
static BOOL same_ch(WCHAR a, WCHAR b, BOOL exact)
{
    if (a == b) return TRUE;
    if (exact) return FALSE;
    return CharLowerW((LPWSTR)(ULONG_PTR)a) == CharLowerW((LPWSTR)(ULONG_PTR)b);
}

static BOOL word_ch(WCHAR c) { return IsCharAlphaNumericW(c) || c == L'_'; }

/* the first match of @what from @a to @b (FR_DOWN), or the last from @a
 * back to @b; @b -1: the text's end (or start); -1: none */
static LONG find_text(TS *t, DWORD flags, LONG a, LONG b, const WCHAR *what, CHARRANGE *found)
{
    LONG wl = 0, lo, hi, i, k, r = -1;
    BOOL fwd = (flags & FR_DOWN_) != 0;
    while (what[wl]) wl++;
    if (fwd) { lo = a; hi = b < 0 ? t->len : b; }
    else { hi = a < 0 ? t->len : a; lo = b < 0 ? 0 : b; }
    if (lo < 0) lo = 0;
    if (hi > t->len) hi = t->len;
    for (i = fwd ? lo : hi - wl; wl && (fwd ? i + wl <= hi : i >= lo); i += fwd ? 1 : -1) {
        for (k = 0; k < wl; k++) if (!same_ch(t->text[i + k], what[k], (flags & FR_MATCHCASE_) != 0)) break;
        if (k < wl) continue;
        if ((flags & FR_WHOLEWORD_) && ((i > 0 && word_ch(t->text[i - 1])) || (i + wl < t->len && word_ch(t->text[i + wl])))) continue;
        r = i;
        break;
    }
    if (found) { found->cpMin = r; found->cpMax = r < 0 ? -1 : r + wl; }
    return r;
}

/* ---- scrolling (the Rich Edit window, part 1) ---------------------------- */
/* The view moves over the text by its scroll bars, the wheel and the
 * scrolling messages; TxGetVScroll and TxGetHScroll tell a host where it
 * is, for its scroll bars.  Positions are pixels from the text's top left */
static void view_size(TS *t, LONG *w, LONG *h)
{
    RECT rc;
    client_rect(t, &rc);
    *w = rc.right - rc.left;
    *h = rc.bottom - rc.top;
}

static LONG text_w(TS *t)                         /* the widest line's width */
{
    LONG m = 0;
    int i;
    ensure_layout(t);
    for (i = 0; i < t->nlines; i++) if (t->lines[i].width + t->lines[i].pad > m) m = t->lines[i].width + t->lines[i].pad;
    return m;
}

static LONG text_h(TS *t) { ensure_layout(t); return t->nlines ? t->texth : t->lineh; }
static BOOL wraps(TS *t) { return (t->bits & TXTBIT_MULTILINE) && (t->bits & TXTBIT_WORDWRAP); }

/* moves the view to (x, y), kept on the text; scrolled: TRUE */
static BOOL scroll_view(TS *t, LONG x, LONG y)
{
    LONG w, h, mx, my;
    BOOL v, hz;
    ensure_layout(t);
    view_size(t, &w, &h);
    my = text_h(t) - h;
    mx = wraps(t) ? 0 : text_w(t) - w + 1;        /* (room for the caret after the last character) */
    if (y > my) y = my;
    if (x > mx) x = mx;
    if (y < 0) y = 0;
    if (x < 0) x = 0;
    v = y != t->scrolly;
    hz = x != t->scrollx;
    if (!v && !hz) return FALSE;
    t->scrollx = x;
    t->scrolly = y;
    update_caret(t);
    redraw(t);
    if (v && (t->mask & ENM_SCROLL_)) notify(t, EN_VSCROLL, 0);
    if (hz && (t->mask & ENM_SCROLL_)) notify(t, EN_HSCROLL, 0);
    return TRUE;
}

static LONG line_top(TS *t, int l) { return t->lines[l].y - t->lines[l].lead; }

/* the view's top @n lines down (up when negative) from @y */
static LONG lines_from(TS *t, LONG y, LONG n)
{
    int l;
    ensure_layout(t);
    if (!t->nlines) return y;
    l = line_at_y(t, y);
    if (n < 0 && y > line_top(t, l)) { y = line_top(t, l); n++; }
    l += n;
    if (l < 0) l = 0;
    if (l >= t->nlines) return text_h(t);
    return line_top(t, l);
}

/* the scroll bar's SB_ codes: where the view goes */
static LONG bar_pos(TS *t, int code, LONG thumb, BOOL vert)
{
    LONG w, h, pos = vert ? t->scrolly : t->scrollx, page, line;
    view_size(t, &w, &h);
    page = vert ? h : w;
    line = t->lineh > 0 ? t->lineh : 16;
    switch (code) {
    case SB_LINEUP: return vert ? lines_from(t, pos, -1) : pos - line;
    case SB_LINEDOWN: return vert ? lines_from(t, pos, 1) : pos + line;
    case SB_PAGEUP: return pos - (page > line ? page - (vert ? 0 : line) : line);
    case SB_PAGEDOWN: return pos + (page > line ? page - (vert ? 0 : line) : line);
    case SB_THUMBTRACK: case SB_THUMBPOSITION: return thumb;
    case SB_TOP: return 0;
    case SB_BOTTOM: return vert ? text_h(t) : text_w(t);
    }
    return pos;
}

static void get_scroll(TS *t, BOOL vert, LONG *min, LONG *max, LONG *pos, LONG *page, BOOL *enabled)
{
    LONG w, h, ext;
    view_size(t, &w, &h);
    ext = vert ? text_h(t) : (wraps(t) ? 0 : text_w(t));
    if (min) *min = 0;
    if (max) *max = ext;
    if (pos) *pos = vert ? t->scrolly : t->scrollx;
    if (page) *page = vert ? h : w;
    if (enabled) *enabled = ext > (vert ? h : w);
}

/* Page Up and Page Down: the caret a view's height up or down, the view
 * with it */
static void page_key(TS *t, BOOL down_, BOOL shift)
{
    LONG w, h, y0 = t->scrolly, cp;
    POINT pt;
    RECT rc;
    view_size(t, &w, &h);
    ensure_layout(t);
    client_rect(t, &rc);
    if (t->targetx < 0) t->targetx = x_of(t, t->active);
    pt.y = t->lines[line_of(t, t->active)].y - t->scrolly;
    scroll_view(t, t->scrollx, t->scrolly + (down_ ? h : -h));
    if (t->scrolly == y0) cp = down_ ? t->len : 0;   /* (at the end already: the caret goes all the way) */
    else cp = cp_at_x(t, line_at_y(t, pt.y + t->scrolly), t->targetx);
    w = t->targetx;
    set_sel(t, shift ? t->anchor : cp, cp);
    t->targetx = w;
    (void)rc;
}

void set_sel(TS *t, LONG anchor, LONG active)
{
    if (anchor < 0) anchor = 0;
    if (active < 0) active = 0;
    if (anchor > t->len) anchor = t->len;
    if (active > t->len) active = t->len;
    if (anchor == t->anchor && active == t->active) return;
    t->anchor = anchor;
    t->active = active;
    t->typing = FALSE;
    t->insfmt = -1;                               /* (the caret moved: the caret's format goes) */
    selection_changed(t);
}

/* ---- undo --------------------------------------------------------------- */
static void snap_free(SNAP *s) { release(s->text); release(s->fmt); s->text = 0; s->fmt = 0; }

static BOOL snap_take(TS *t, SNAP *s)
{
    s->text = alloc((t->len + 1) * sizeof(WCHAR));
    s->fmt = alloc(t->len + 1);
    if (!s->text || !s->fmt) { snap_free(s); return FALSE; }
    memcpy(s->text, t->text, t->len * sizeof(WCHAR));
    if (t->fmt) memcpy(s->fmt, t->fmt, t->len);
    s->len = t->len;
    s->lastalign = t->lastalign;
    s->lastind = t->lastind;
    s->lasttabs = t->lasttabs;
    s->lastlist = t->lastlist;
    s->anchor = t->anchor;
    s->active = t->active;
    return TRUE;
}

static void push(SNAP *stack, int *n, int limit, SNAP *s)
{
    if (limit <= 0) { snap_free(s); return; }
    if (*n >= limit) {
        snap_free(&stack[0]);
        memmove(stack, stack + 1, (*n - 1) * sizeof(SNAP));
        (*n)--;
    }
    stack[(*n)++] = *s;
}

static void clear_stack(SNAP *stack, int *n)
{
    while (*n) snap_free(&stack[--(*n)]);
}

void save_undo(TS *t)
{
    SNAP s;
    if (t->typing) return;                        /* (typing groups into one step) */
    if (t->undooff || t->undosuspend) return;     /* (ITextDocument::Undo(tomFalse or tomSuspend)) */
    if (!snap_take(t, &s)) return;
    push(t->undo, &t->nundo, t->undolimit, &s);
    clear_stack(t->redo, &t->nredo);
}

void clear_undo(TS *t)
{
    clear_stack(t->undo, &t->nundo);
    clear_stack(t->redo, &t->nredo);
}

static void restore(TS *t, SNAP *s)
{
    if (reserve(t, s->len)) {
        memcpy(t->text, s->text, s->len * sizeof(WCHAR));
        memcpy(t->fmt, s->fmt, s->len);
        t->len = s->len;
    }
    t->lastalign = s->lastalign;
    t->lastind = s->lastind;
    t->lasttabs = s->lasttabs;
    t->lastlist = s->lastlist;
    t->anchor = s->anchor;
    t->active = s->active;
    snap_free(s);
    tom_clamp(t);
}

void changed(TS *t)
{
    t->dirty = TRUE;
    t->modified = TRUE;
    selection_changed(t);
    if (t->mask & ENM_CHANGE) {
        /* (a windowless host's EN_CHANGE carries what changed: XAML's text
         * boxes read it) */
        CHANGENOTIFY cn = { CN_TEXTCHANGED, 0 };
        notify(t, EN_CHANGE, &cn);
    }
}

BOOL undo_redo(TS *t, BOOL redo)
{
    SNAP cur, *from = redo ? t->redo : t->undo, *to = redo ? t->undo : t->redo;
    int *nfrom = redo ? &t->nredo : &t->nundo, *nto = redo ? &t->nundo : &t->nredo;
    if (!*nfrom || !snap_take(t, &cur)) return FALSE;
    push(to, nto, t->undolimit, &cur);
    restore(t, &from[--(*nfrom)]);
    t->typing = FALSE;
    changed(t);
    return TRUE;
}

/* ---- editing ------------------------------------------------------------ */
/* the text as stored: "\r\n" and "\n" become '\r'; one line keeps its first paragraph */
static LONG normalise(TS *t, const WCHAR *s, LONG n, WCHAR *out)
{
    LONG i, k = 0;
    for (i = 0; i < n; i++) {
        WCHAR c = s[i];
        if (c == L'\r' && i + 1 < n && s[i + 1] == L'\n') i++;
        if (c == L'\n') c = L'\r';
        if (c == L'\r' && !(t->bits & TXTBIT_MULTILINE)) break;
        if (out) out[k] = c;
        k++;
    }
    return k;
}

/* Protected text (CFE_PROTECTED): one of the user's edits (TS.emsg) that
 * changes it, or puts text inside it, is first offered to the host as
 * EN_PROTECTED (ENPROTECTED: the message and the range) when the event
 * mask has ENM_PROTECTED; a nonzero answer keeps it from happening, as in
 * Windows' Rich Edit.  Delphi's TRichEdit refuses so unless the program's
 * OnProtectChange allows it */
typedef struct { NMHDR nmhdr; UINT msg; WPARAM wParam; LPARAM lParam; CHARRANGE chrg; } ENPROTECTED_;
static BOOL prot_at(TS *t, LONG cp) { return cp >= 0 && cp < t->len && (fmt_effects(t, fmt_at(t, cp)) & CFE_PROTECTED_); }
static BOOL edit_allowed(TS *t, LONG a, LONG b)
{
    ENPROTECTED_ ep;
    BOOL hit = FALSE;
    LONG i;
    if (!t->emsg || !(t->mask & ENM_PROTECTED_) || !t->host || !RICH(t)) return TRUE;
    for (i = a; i < b && !hit; i++) hit = prot_at(t, i);
    if (a == b) hit = prot_at(t, a - 1) && prot_at(t, a);   /* (typed in the middle of it) */
    if (!hit) return TRUE;
    memset(&ep, 0, sizeof(ep));
    ep.nmhdr.code = EN_PROTECTED_;
    ep.msg = t->emsg;
    ep.wParam = t->ewp;
    ep.lParam = t->elp;
    ep.chrg.cpMin = a;
    ep.chrg.cpMax = b;
    return HOST(t)->TxNotify(t->host, EN_PROTECTED_, &ep) != S_FALSE;
}

/* Replaces [a, b) with @s (n characters, or to its end when n < 0), as far
 * as the limit lets it: the one place the text changes, so the Text Object
 * Model's ranges and the selection follow it.  Returns the number inserted,
 * or -1 when nothing changed */
LONG splice(TS *t, LONG a, LONG b, const WCHAR *s, LONG n, BOOL undoable, BOOL typed)
{
    LONG k, room, i;
    WCHAR *norm;
    int f, fr;
    if (a < 0) a = 0;
    if (b > t->len) b = t->len;
    if (a > b) a = b;
    if (n < 0) { n = 0; while (s && s[n]) n++; }
    if (!(norm = alloc((n + 1) * sizeof(WCHAR)))) return -1;
    k = normalise(t, s, n, norm);
    /* (the limit is a DWORD: a host with no limit, XAML's text boxes,
     * answers TxGetMaxLength INFINITE) */
    room = t->maxlen > 0x7fffffff ? 0x7fffffff - (t->len - (b - a)) : (LONG)t->maxlen - (t->len - (b - a));
    if (room < 0) room = 0;
    if (k > room) { k = room; notify(t, EN_MAXTEXT, 0); }
    if (k == 0 && a == b) { release(norm); return -1; }
    if (!edit_allowed(t, a, b)) { release(norm); return -1; }
    if (!typed) t->typing = FALSE;
    if (undoable) save_undo(t);
    else if (!typed) { clear_stack(t->undo, &t->nundo); clear_stack(t->redo, &t->nredo); }
    if (!reserve(t, t->len - (b - a) + k)) { release(norm); return -1; }
    f = fmt_insertion(t, a, b);                   /* (rich text's: runs.c) */
    /* (a paragraph mark put in splits the paragraph the text goes into:
     * both parts keep its alignment and indents) */
    fr = RICH(t) ? fmt_with_para(t, f, b) : f;
    memmove(t->text + a + k, t->text + b, (t->len - b) * sizeof(WCHAR));
    memcpy(t->text + a, norm, k * sizeof(WCHAR));
    memmove(t->fmt + a + k, t->fmt + b, t->len - b);
    memset(t->fmt + a, f, k);
    for (i = 0; i < k; i++) if (norm[i] == L'\r') t->fmt[a + i] = (BYTE)fr;
    if (k) t->insfmt = -1;
    t->len += k - (b - a);
    t->typing = typed;
    release(norm);
    tom_edited(t, a, b, k);
    t->dirty = TRUE;
    t->targetx = -1;
    return k;
}

/* Replaces the selection with @s; the caret goes after it.  Returns the
 * number inserted */
LONG replace_sel(TS *t, const WCHAR *s, LONG n, BOOL undoable, BOOL typed)
{
    LONG a = selmin(t), k = splice(t, a, selmax(t), s, n, undoable, typed);
    if (k < 0) return 0;
    t->anchor = t->active = a + k;
    changed(t);
    t->targetx = -1;
    return k;
}

void set_text(TS *t, const WCHAR *s, LONG n)
{
    t->anchor = 0;
    t->active = t->len;
    t->typing = FALSE;
    clear_stack(t->undo, &t->nundo);
    clear_stack(t->redo, &t->nredo);
    t->insfmt = 0;                                /* (new text: the default format) */
    replace_sel(t, s ? s : L"", s ? n : 0, FALSE, FALSE);
    t->anchor = t->active = 0;                     /* (the caret goes to the start, as Rich Edit's) */
    tom_clamp(t);
    t->scrollx = t->scrolly = 0;
    t->modified = FALSE;
    selection_changed(t);
}

BOOL is_word(WCHAR c) { return c != L' ' && c != L'\t' && c != L'\r'; }

static LONG word_left(TS *t, LONG cp)
{
    while (cp > 0 && !is_word(t->text[cp - 1])) cp--;
    while (cp > 0 && is_word(t->text[cp - 1])) cp--;
    return cp;
}

static LONG word_right(TS *t, LONG cp)
{
    while (cp < t->len && is_word(t->text[cp])) cp++;
    while (cp < t->len && !is_word(t->text[cp])) cp++;
    return cp;
}

/* ---- the clipboard ------------------------------------------------------ */
HWND host_window(TS *t)
{
    ITextHost2 *h2 = 0;
    HWND w = 0;
    static const IID iid_host2 = NOVA_IID_ITextHost2;
    if (t->host && HOST(t)->QueryInterface(t->host, &iid_host2, (void **)&h2) == S_OK && h2) {
        h2->lpVtbl->TxGetWindow(h2, &w);
        h2->lpVtbl->Release(h2);
    }
    return w;
}

BOOL copy_range(TS *t, LONG a, LONG b)
{
    LONG i, k = 0;
    HGLOBAL mem;
    WCHAR *p;
    if (a == b || (t->bits & TXTBIT_USEPASSWORD)) return FALSE;   /* (a password is never copied) */
    for (i = a; i < b; i++) k += t->text[i] == L'\r' ? 2 : 1;
    if (!(mem = GlobalAlloc(GMEM_MOVEABLE, (k + 1) * sizeof(WCHAR)))) return FALSE;
    p = GlobalLock(mem);
    for (i = a, k = 0; i < b; i++) {
        p[k++] = t->text[i];
        if (t->text[i] == L'\r') p[k++] = L'\n';
    }
    p[k] = 0;
    GlobalUnlock(mem);
    if (!OpenClipboard(host_window(t))) { GlobalFree(mem); return FALSE; }
    EmptyClipboard();
    if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
    CloseClipboard();
    return TRUE;
}

static BOOL copy_sel(TS *t) { return copy_range(t, selmin(t), selmax(t)); }

/* a cut, copy or paste the user asked for (keys), offered to the host
 * first: WinUIEdit's EN_CUTREQUESTED, EN_COPYREQUESTED, EN_PASTEREQUESTED,
 * whose data is a bool the host sets when it handled it (XAML's text
 * boxes raise their Cutting/CopyingToClipboard and Paste events, and an app
 * that handles one does it its own way); FALSE: go ahead */
BOOL host_handles(TS *t, DWORD code)
{
    unsigned char handled = 0;                    /* (C++'s bool) */
    notify(t, code, &handled);
    return handled != 0;
}

static void key_copy(TS *t) { if (!host_handles(t, EN_COPYREQUESTED_)) copy_sel(t); }
static void key_cut(TS *t)
{
    if ((t->bits & TXTBIT_READONLY) || host_handles(t, EN_CUTREQUESTED_)) return;
    if (copy_sel(t)) replace_sel(t, L"", 0, TRUE, FALSE);
}
static void paste(TS *t);
static void key_paste(TS *t) { if (!(t->bits & TXTBIT_READONLY) && !host_handles(t, EN_PASTEREQUESTED_)) paste(t); }

BOOL can_paste(TS *t)
{
    (void)t;
    return IsClipboardFormatAvailable(CF_UNICODETEXT);
}

/* the clipboard's text (to release), or NULL */
WCHAR *clipboard_text(TS *t)
{
    HGLOBAL mem;
    WCHAR *out = 0;
    if (!OpenClipboard(host_window(t))) return 0;
    if ((mem = GetClipboardData(CF_UNICODETEXT))) {
        const WCHAR *p = GlobalLock(mem);
        if (p) {
            SIZE_T n = 0;
            while (p[n]) n++;
            if ((out = alloc((n + 1) * sizeof(WCHAR)))) memcpy(out, p, (n + 1) * sizeof(WCHAR));
            GlobalUnlock(mem);
        }
    }
    CloseClipboard();
    return out;
}

static void paste(TS *t)
{
    WCHAR *p;
    if (t->bits & TXTBIT_READONLY) return;
    if ((p = clipboard_text(t))) { replace_sel(t, p, -1, TRUE, FALSE); release(p); }
}

/* ---- keys --------------------------------------------------------------- */
static BOOL down(int vk) { return GetKeyState(vk) < 0; }

static HRESULT on_char(TS *t, WCHAR c)
{
    if (c == 8) {                                 /* Backspace */
        if (t->bits & TXTBIT_READONLY) return S_OK;
        if (selmin(t) == selmax(t)) {
            if (!t->active) return S_OK;
            t->anchor = t->active - 1;
        }
        replace_sel(t, L"", 0, TRUE, FALSE);
        return S_OK;
    }
    if (c == L'\r' || c == L'\n') {
        if (!(t->bits & TXTBIT_MULTILINE)) return S_FALSE;   /* (the host's: a default button) */
        c = L'\r';
    } else if (c < 0x20 && c != L'\t') return S_FALSE;        /* Ctrl+letter: WM_KEYDOWN's */
    else if (c == 0x7f) return S_FALSE;
    if (t->bits & TXTBIT_READONLY) return S_OK;
    replace_sel(t, &c, 1, TRUE, TRUE);
    return S_OK;
}

static HRESULT on_key(TS *t, UINT vk)
{
    BOOL shift = down(VK_SHIFT), ctrl = down(VK_CONTROL);
    LONG cp = t->active, a;
    int l;
    ensure_layout(t);
    switch (vk) {
    case VK_LEFT:
        if (!shift && selmin(t) != selmax(t) && !ctrl) cp = selmin(t);
        else {
            cp = ctrl ? word_left(t, cp) : (cp > 0 ? cp - 1 : 0);
            while (cp > 0 && hidden(t, cp - 1)) cp--;   /* (hidden text: passed, the caret before it, part 19) */
        }
        break;
    case VK_RIGHT:
        if (!shift && selmin(t) != selmax(t) && !ctrl) cp = selmax(t);
        else if (ctrl) cp = word_right(t, cp);
        else {                                    /* (hidden text: passed with the next character, part 19) */
            while (cp < t->len && hidden(t, cp)) cp++;
            cp = cp < t->len ? cp + 1 : t->len;
            if (cp == t->len) while (cp > 0 && hidden(t, cp - 1)) cp--;
        }
        break;
    case VK_HOME:
        cp = ctrl ? 0 : t->lines[line_of(t, cp)].start;
        break;
    case VK_END:
        l = line_of(t, cp);
        cp = ctrl ? t->len : t->lines[l].start + t->lines[l].len;
        if (!ctrl && l + 1 < t->nlines && cp == t->lines[l + 1].start && cp > t->lines[l].start) cp--;
        break;
    case VK_UP: case VK_DOWN:
        l = line_of(t, cp);
        if (t->targetx < 0) t->targetx = x_of(t, cp);
        if (vk == VK_UP && l > 0) cp = cp_at_x(t, l - 1, t->targetx);
        else if (vk == VK_DOWN && l + 1 < t->nlines) cp = cp_at_x(t, l + 1, t->targetx);
        else cp = vk == VK_UP ? 0 : t->len;
        a = t->targetx;
        set_sel(t, shift ? t->anchor : cp, cp);
        t->targetx = a;
        return S_OK;
    case VK_PRIOR: case VK_NEXT:                  /* (the Rich Edit window, part 1) */
        if (!(t->bits & TXTBIT_MULTILINE)) return S_FALSE;
        page_key(t, vk == VK_NEXT, shift);
        return S_OK;
    case VK_DELETE:
        if (t->bits & TXTBIT_READONLY) return S_OK;
        if (shift) { key_cut(t); return S_OK; }
        if (selmin(t) == selmax(t)) {
            LONG c = t->active, d = c;
            while (!ctrl && d < t->len && hidden(t, d)) d++;   /* (the next character shown goes, hidden text before it left, part 19) */
            if (d >= t->len) return S_OK;
            t->anchor = ctrl ? word_right(t, d) : d + 1;
            t->active = d;
            replace_sel(t, L"", 0, TRUE, FALSE);
            if (d > c) set_sel(t, c, c);          /* (the caret where it was: before the hidden text) */
            return S_OK;
        }
        replace_sel(t, L"", 0, TRUE, FALSE);
        return S_OK;
    case VK_INSERT:
        if (ctrl) key_copy(t);
        else if (shift) key_paste(t);
        return S_OK;
    default:
        if (!ctrl || down(VK_MENU)) return S_FALSE;
        switch (vk) {
        case 'A':                                 /* (Ctrl+Shift+A: rich text's all caps, part 17) */
            if (!shift || !RICH(t)) { set_sel(t, 0, t->len); return S_OK; }
            if (!(t->bits & TXTBIT_READONLY)) fmt_toggle(t, CFE_ALLCAPS);
            return S_OK;
        case 'C': key_copy(t); return S_OK;
        case 'X': key_cut(t); return S_OK;
        case 'V': key_paste(t); return S_OK;
        case 'Z': if (!(t->bits & TXTBIT_READONLY)) undo_redo(t, FALSE); return S_OK;
        case 'Y': if (!(t->bits & TXTBIT_READONLY)) undo_redo(t, TRUE); return S_OK;
        case 'L': case 'E': case 'R': case 'J': {  /* (rich text's alignment keys) */
            int al = vk == 'L' ? PFA_LEFT : vk == 'E' ? PFA_CENTER : vk == 'R' ? PFA_RIGHT : PFA_JUSTIFY;
            if (!RICH(t) || shift) return S_FALSE;
            if (!(t->bits & TXTBIT_READONLY) && para_apply(t, selmin(t), selmax(t), al)) {
                ensure_layout(t);
                update_caret(t);
            }
            return S_OK;
        }
        case 'B': case 'I': case 'U': {           /* (rich text's formatting keys) */
            DWORD e = vk == 'B' ? CFE_BOLD : vk == 'I' ? CFE_ITALIC : CFE_UNDERLINE;
            if (!RICH(t) || !(t->accels & e) || shift) return S_FALSE;
            if (!(t->bits & TXTBIT_READONLY)) fmt_toggle(t, e);
            return S_OK;
        }
        }
        return S_FALSE;
    }
    t->targetx = -1;
    set_sel(t, shift ? t->anchor : cp, cp);
    return S_OK;
}

/* ---- text out ----------------------------------------------------------- */
/* the text with "\r\n" line ends (WM_GETTEXT, EM_GETTEXTEX GT_USECRLF) */
static LONG crlf_len(TS *t, LONG a, LONG b)
{
    LONG i, n = 0;
    for (i = a; i < b; i++) n += t->text[i] == L'\r' ? 2 : 1;
    return n;
}

/* [a, b) into @out, @gt's GT_USECRLF giving "\r\n" line ends and (part
 * 19) GT_NOHIDDENTEXT leaving hidden text out */
static LONG copy_out(TS *t, LONG a, LONG b, DWORD gt, WCHAR *out, LONG cap)
{
    LONG i, k = 0;
    if (cap <= 0) return 0;
    for (i = a; i < b && k < cap - 1; i++) {
        if ((gt & GT_NOHIDDENTEXT) && hidden(t, i)) continue;
        if ((gt & GT_USECRLF) && t->text[i] == L'\r') {
            if (k + 2 > cap - 1) break;
            out[k++] = L'\r';
            out[k++] = L'\n';
        } else out[k++] = t->text[i];
    }
    out[k] = 0;
    return k;
}

typedef struct { CHARRANGE chrg; LPWSTR text; } TEXTRANGEW_;
typedef struct { CHARRANGE chrg; LPCWSTR text; CHARRANGE found; } FINDTEXTEXW_;   /* (FINDTEXT(W) without found) */

/* ---- the context menu ---------------------------------------------------- */
/* Rich Edit's context menu: the host's OLE callback is asked for one
 * (IRichEditOleCallback::GetContextMenu) with the selection's type and
 * range; for the mouse (@mouse), GCM_MOUSEMENU and the pointer's point
 * @pt (GETCONTEXTMENUEX), else, the menu key's, none.  XAML's text boxes
 * raise their ContextMenuOpening event from it and show their menu
 * themselves (it gives no HMENU back).  Not with RTO_DISABLECONTEXTMENU
 * (a text box with a ContextFlyout of its own), nor without a callback */
static BOOL context_menu(TS *t, BOOL mouse, POINT pt)
{
    if (!t->olecb || (t->touchopts & RTO_DISABLECONTEXTMENU)) return FALSE;
    NOVA_GETCONTEXTMENUEX ex;
    memset(&ex, 0, sizeof ex);
    ex.chrg.cpMin = selmin(t);
    ex.chrg.cpMax = selmax(t);
    ex.dwFlags = mouse ? GCM_MOUSEMENU : 0;
    ex.pt = pt;
    WORD seltype = (WORD)((ex.chrg.cpMin == ex.chrg.cpMax ? SEL_EMPTY : SEL_TEXT) | (mouse ? GCM_MOUSEMENU : 0));
    HMENU menu = 0;
    IRichEditOleCallback_ *cb = t->olecb;
    cb->lpVtbl->AddRef(cb);
    HRESULT hr = cb->lpVtbl->GetContextMenu(cb, seltype, 0, &ex.chrg, &menu);
    cb->lpVtbl->Release(cb);
    if (SUCCEEDED(hr) && menu) DestroyMenu(menu);  /* (a menu of the host's own: not shown by the windowless control) */
    return SUCCEEDED(hr);
}

/* ---- TxSendMessage ------------------------------------------------------ */
/* the mouse at lp (client coordinates) over a link: @cr is the link, and
 * with ENM_LINK the host hears of @msg there by EN_LINK (ENLINK); S_FALSE
 * when it handled it and the message goes no further, as Rich Edit's
 * parent's nonzero answer */
typedef struct { NMHDR nmhdr; UINT msg; WPARAM wParam; LPARAM lParam; CHARRANGE chrg; } ENLINK_;
static HRESULT link_hit(TS *t, UINT msg, WPARAM wp, LPARAM lp, CHARRANGE *cr)
{
    RECT rc;
    LONG x = (short)LOWORD(lp), y = (short)HIWORD(lp), cp = -1, i;
    int l, *dx;
    ENLINK_ el;
    LINE *ln;
    cr->cpMin = cr->cpMax = 0;
    if (!t->urls) {                               /* (no links found: one only where a format says so) */
        int f;
        for (f = 0; f < t->nfmts && !(fmt_effects(t, f) & CFE_LINK_); f++) ;
        if (f == t->nfmts) return S_OK;
    }
    ensure_layout(t);
    if (!t->nlines) return S_OK;
    client_rect(t, &rc);
    x -= rc.left - t->scrollx;
    y -= rc.top - t->scrolly;
    l = line_at_y(t, y);
    ln = &t->lines[l];
    if (y < ln->y || y >= ln->y + ln->h || !ln->len || x < ln->shift) return S_OK;
    if ((dx = alloc(ln->len * sizeof(int)))) {   /* (the character under the mouse, not past the line's end) */
        BOOL host;
        HDC dc = get_dc(t, &host);
        HGDIOBJ old = SelectObject(dc, t->font);
        measure(t, dc, ln->start, ln->len, dx, 0);
        SelectObject(dc, old);
        put_dc(t, dc, host);
        for (i = 0; i < ln->len; i++) if (x - ln->shift < dx[i]) { cp = ln->start + i; break; }
        release(dx);
    }
    if (cp < 0) return S_OK;
    if (!link_at(t, cp, cr)) {
        if (!(fmt_effects(t, fmt_at(t, cp)) & CFE_LINK_)) return S_OK;
        for (cr->cpMin = cp; cr->cpMin > 0 && (fmt_effects(t, fmt_at(t, cr->cpMin - 1)) & CFE_LINK_); cr->cpMin--) ;
        for (cr->cpMax = cp + 1; cr->cpMax < t->len && (fmt_effects(t, fmt_at(t, cr->cpMax)) & CFE_LINK_); cr->cpMax++) ;
    }
    if (!(t->mask & ENM_LINK_) || !t->host) return S_OK;
    memset(&el, 0, sizeof(el));
    el.nmhdr.code = EN_LINK_;
    el.msg = msg;
    el.wParam = wp;
    el.lParam = lp;
    el.chrg = *cr;
    return HOST(t)->TxNotify(t->host, EN_LINK_, &el) == S_FALSE ? S_FALSE : S_OK;
}

static HRESULT send_msg(TS *t, UINT msg, WPARAM wp, LPARAM lp, LRESULT *res);
static HRESULT send(TS *t, UINT msg, WPARAM wp, LPARAM lp, LRESULT *res)
{
    UINT omsg = t->emsg;
    WPARAM owp = t->ewp;
    LPARAM olp = t->elp;
    HRESULT hr;
    switch (msg) {                                /* (the user's edits: protected text asks first) */
    case WM_CHAR: case WM_KEYDOWN: case WM_CUT: case WM_PASTE: case WM_CLEAR: case EM_REPLACESEL:
        t->emsg = msg; t->ewp = wp; t->elp = lp;
        break;
    }
    hr = send_msg(t, msg, wp, lp, res);
    t->emsg = omsg; t->ewp = owp; t->elp = olp;
    return hr;
}

static HRESULT send_msg(TS *t, UINT msg, WPARAM wp, LPARAM lp, LRESULT *res)
{
    LRESULT r = 0;
    HRESULT hr = S_OK;
    LONG a, b;
    switch (msg) {                                /* (over a link: EN_LINK first, and the host may keep it from us) */
    case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK: {
        CHARRANGE cr;
        if (link_hit(t, msg, wp, lp, &cr) == S_FALSE) {
            if (res) *res = 0;
            return S_OK;
        }
        break;
    }
    }
    switch (msg) {
    case WM_CHAR:
        hr = on_char(t, (WCHAR)wp);
        break;
    case WM_KEYDOWN:
        hr = on_key(t, (UINT)wp);
        break;
    case WM_SETFOCUS:
        t->focus = TRUE;
        update_caret(t);
        redraw(t);
        break;
    case WM_KILLFOCUS:
        t->focus = FALSE;
        if (t->caret && t->host) HOST(t)->TxShowCaret(t->host, FALSE);
        t->caret = FALSE;
        t->dragging = FALSE;
        redraw(t);
        break;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        LONG cp = hit(t, (short)LOWORD(lp), (short)HIWORD(lp));
        if (t->host && !t->focus) HOST(t)->TxSetFocus(t->host);
        if (msg == WM_LBUTTONDBLCLK) {
            LONG s = cp, e = cp;
            while (s > 0 && is_word(t->text[s - 1])) s--;
            while (e < t->len && is_word(t->text[e])) e++;
            set_sel(t, s, e);
        } else set_sel(t, (wp & MK_SHIFT) ? t->anchor : cp, cp);
        t->dragging = TRUE;
        t->targetx = -1;
        if (t->host) HOST(t)->TxSetCapture(t->host, TRUE);
        break;
    }
    case WM_MOUSEMOVE:
        if (t->dragging && (wp & MK_LBUTTON)) set_sel(t, t->anchor, hit(t, (short)LOWORD(lp), (short)HIWORD(lp)));
        break;
    case NOVA_EM_SETDPI:
        r = TRUE;
        break;
    case NOVA_EM_MOUSEINPUT: {                    /* XAML's text boxes: lp = NOVA_RE_MOUSEINPUT * */
        const NOVA_RE_MOUSEINPUT *in = (const NOVA_RE_MOUSEINPUT *)lp;
        if (!in) return E_INVALIDARG;
        return send(t, in->msg, in->wparam, MAKELPARAM((WORD)in->pt.x, (WORD)in->pt.y), res);
    }
    case WM_LBUTTONUP:
        if (t->dragging && t->host) HOST(t)->TxSetCapture(t->host, FALSE);
        t->dragging = FALSE;
        break;
    case WM_RBUTTONDOWN: {                        /* (as Rich Edit: outside the selection, the caret moves there) */
        LONG cp = hit(t, (short)LOWORD(lp), (short)HIWORD(lp));
        if (t->host && !t->focus) HOST(t)->TxSetFocus(t->host);
        if (cp < selmin(t) || cp > selmax(t) || selmin(t) == selmax(t)) set_sel(t, cp, cp);
        break;
    }
    case WM_RBUTTONUP: {                          /* (a XAML text box sends it for the mouse's, and a pen's RightTapped) */
        POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
        if (!context_menu(t, TRUE, pt)) hr = S_FALSE;
        break;
    }
    case WM_KEYUP: {
        POINT none = { 0, 0 };
        if (wp != VK_APPS || !context_menu(t, FALSE, none)) hr = S_FALSE;
        break;
    }
    case WM_SETTEXT:                              /* (text that begins "{\rtf" is read as RTF: part 20) */
        rtf_put(t, TRUE, (const WCHAR *)lp, -1, TRUE, 1200, FALSE, TRUE);
        r = TRUE;
        break;
    case WM_GETTEXTLENGTH:
        r = crlf_len(t, 0, t->len);
        break;
    case WM_GETTEXT:
        r = copy_out(t, 0, t->len, GT_USECRLF, (WCHAR *)lp, (LONG)wp);
        break;
    case EM_GETTEXTLENGTHEX: {
        const GETTEXTLENGTHEX *g = (const GETTEXTLENGTHEX *)wp;
        r = (g && (g->flags & GT_USECRLF)) ? crlf_len(t, 0, t->len) : t->len;
        break;
    }
    case EM_GETTEXTEX: {
        const GETTEXTEX *g = (const GETTEXTEX *)wp;
        BOOL crlf = g && (g->flags & GT_USECRLF);
        DWORD gt = g ? g->flags & (GT_USECRLF | GT_NOHIDDENTEXT) : 0;
        a = (g && (g->flags & GT_SELECTION)) ? selmin(t) : 0;
        b = (g && (g->flags & GT_SELECTION)) ? selmax(t) : t->len;
        if (!g || !lp) break;
        if (g->codepage == 1200) r = copy_out(t, a, b, gt, (WCHAR *)lp, (LONG)(g->cb / sizeof(WCHAR)));
        else {
            LONG n = (crlf ? crlf_len(t, a, b) : b - a) + 1;
            WCHAR *w = alloc(n * sizeof(WCHAR));
            if (!w) break;
            copy_out(t, a, b, gt, w, n);
            r = WideCharToMultiByte(g->codepage, 0, w, -1, (char *)lp, (int)g->cb, g->lpDefaultChar, g->lpUsedDefChar);
            if (r > 0) r--;
            release(w);
        }
        break;
    }
    case EM_SETTEXTEX: {                          /* (bytes in the code page, or UTF-16 when it is 1200; RTF read as RTF) */
        const SETTEXTEX *s = (const SETTEXTEX *)wp;
        BOOL wide = !s || s->codepage == 1200;
        if (s && (s->flags & ST_SELECTION)) rtf_put(t, FALSE, (const void *)lp, -1, wide, s->codepage, (s->flags & ST_KEEPUNDO) != 0, TRUE);
        else rtf_put(t, TRUE, (const void *)lp, -1, wide, s ? s->codepage : 1200, FALSE, TRUE);
        r = 1;
        break;
    }
    case EM_STREAMIN: {                           /* (part 20: the stream read whole, then put in as EM_SETTEXTEX puts it) */
        EDITSTREAM *es = (EDITSTREAM *)lp;
        BYTE *buf = 0, *nb;
        LONG n = 0, cap = 0, got;
        DWORD fmt = (DWORD)wp, e;
        BOOL rtf = (fmt & SF_RTF) != 0, wide = !rtf && (fmt & SF_UNICODE);
        if (!es || !es->pfnCallback || !(fmt & (SF_TEXT | SF_RTF))) break;
        es->dwError = 0;
        for (;;) {
            if (n + 4096 > cap) {
                if (cap >= 0x4000000 || !(nb = alloc(cap ? cap * 2 : 8192))) break;
                if (buf) { memcpy(nb, buf, n); release(buf); }
                buf = nb;
                cap = cap ? cap * 2 : 8192;
            }
            got = 0;
            if ((e = es->pfnCallback(es->dwCookie, buf + n, 4096, &got)) != 0) { es->dwError = e; break; }
            if (got <= 0) break;
            n += got > 4096 ? 4096 : got;
        }
        /* (SF_TEXT: the text as it is, even one that looks like RTF) */
        r = rtf_put(t, !(fmt & SFF_SELECTION), buf ? (const void *)buf : (const void *)"", wide ? n / 2 : n, wide,
                    (fmt & SF_USECODEPAGE) ? HIWORD(fmt) : CP_ACP, (fmt & SFF_SELECTION) != 0, rtf);
        release(buf);
        break;
    }
    case EM_STREAMOUT: {                          /* (part 21: written whole, then handed out in pieces) */
        EDITSTREAM *es = (EDITSTREAM *)lp;
        DWORD fmt = (DWORD)wp, e;
        LONG sa = 0, sb = t->len, n = 0, off = 0, got;
        BOOL wide = !(fmt & SF_RTF) && (fmt & SF_UNICODE);
        char *buf;
        if (!es || !es->pfnCallback || !(fmt & (SF_TEXT | SF_RTF))) break;
        es->dwError = 0;
        if (fmt & SFF_SELECTION) { sa = selmin(t); sb = selmax(t); }
        buf = (fmt & SF_RTF) ? rtf_write(t, sa, sb, &n)
                             : text_write(t, sa, sb, wide, (fmt & SF_USECODEPAGE) ? HIWORD(fmt) : CP_ACP, &n);
        while (buf && off < n) {
            LONG piece = n - off > 4096 ? 4096 : n - off;
            got = 0;
            if ((e = es->pfnCallback(es->dwCookie, (BYTE *)buf + off, piece, &got)) != 0) { es->dwError = e; break; }
            if (got <= 0) break;
            off += got > piece ? piece : got;
        }
        release(buf);
        r = wide ? off / 2 : off;
        break;
    }
    case EM_REPLACESEL:
        if (!lp) break;
        replace_sel(t, (const WCHAR *)lp, -1, wp != 0, FALSE);
        break;
    case EM_GETSEL:
        if (wp) *(DWORD *)wp = selmin(t);
        if (lp) *(DWORD *)lp = selmax(t);
        r = MAKELONG(selmin(t) > 0xffff ? 0xffff : selmin(t), selmax(t) > 0xffff ? 0xffff : selmax(t));
        break;
    case EM_SETSEL:
        a = (LONG)wp;
        b = (LONG)lp;
        if (a == -1) b = a = t->active;           /* -1: no selection, the caret stays */
        else if (b == -1 || b > t->len) b = t->len;
        if (a > t->len) a = t->len;
        set_sel(t, a, b);
        r = selmax(t);
        break;
    case EM_EXGETSEL:
        if (lp) { ((CHARRANGE *)lp)->cpMin = selmin(t); ((CHARRANGE *)lp)->cpMax = selmax(t); }
        break;
    case EM_EXSETSEL:
        if (!lp) break;
        a = ((CHARRANGE *)lp)->cpMin;
        b = ((CHARRANGE *)lp)->cpMax;
        if (a < 0) b = a = t->active;
        else if (b < 0 || b > t->len) b = t->len;
        if (a > t->len) a = t->len;
        set_sel(t, a, b);
        r = selmax(t);
        break;
    case EM_SELECTIONTYPE:
        r = selmin(t) == selmax(t) ? SEL_EMPTY : SEL_TEXT;
        break;
    case EM_GETSELTEXT:
        if (lp) r = copy_out(t, selmin(t), selmax(t), 0, (WCHAR *)lp, selmax(t) - selmin(t) + 1);
        break;
    case EM_GETTEXTRANGE: {
        TEXTRANGEW_ *tr = (TEXTRANGEW_ *)lp;
        if (!tr || !tr->text) break;
        a = tr->chrg.cpMin;
        b = tr->chrg.cpMax < 0 || tr->chrg.cpMax > t->len ? t->len : tr->chrg.cpMax;
        if (a < 0) a = 0;
        if (a > b) a = b;
        r = copy_out(t, a, b, 0, tr->text, b - a + 1);
        break;
    }
    case WM_VSCROLL: case WM_HSCROLL: {           /* (the scroll bars: the Rich Edit window, part 1) */
        BOOL v = msg == WM_VSCROLL;
        LONG p;
        if (v && !(t->bits & TXTBIT_MULTILINE)) { hr = S_FALSE; break; }
        if (LOWORD(wp) == SB_ENDSCROLL) break;
        p = bar_pos(t, LOWORD(wp), HIWORD(wp), v);
        scroll_view(t, v ? t->scrollx : p, v ? p : t->scrolly);
        break;
    }
    case WM_MOUSEWHEEL: {                         /* (a notch: the lines the system's setting says, 3) */
        int delta = (short)HIWORD(wp);
        UINT per = 3;
        LONG n, w, h;
        if (!(t->bits & TXTBIT_MULTILINE) || (LOWORD(wp) & (MK_CONTROL | MK_SHIFT)) || !delta) { hr = S_FALSE; break; }
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES_, 0, &per, 0);
        view_size(t, &w, &h);
        if (per == 0xFFFFFFFFu) {                 /* (WHEEL_PAGESCROLL: a page a notch) */
            scroll_view(t, t->scrollx, t->scrolly - (delta / 120 ? delta / 120 : (delta > 0 ? 1 : -1)) * h);
            break;
        }
        n = delta * (LONG)per / 120;
        if (!n) n = delta > 0 ? 1 : -1;
        scroll_view(t, t->scrollx, lines_from(t, t->scrolly, -n));
        break;
    }
    case EM_LINESCROLL:                           /* (wp characters across, lp lines down) */
        if (!(t->bits & TXTBIT_MULTILINE)) break;
        ensure_layout(t);
        scroll_view(t, t->scrollx + (LONG)wp * (t->lineh > 0 ? t->lineh / 2 : 8), lines_from(t, t->scrolly, (LONG)lp));
        r = TRUE;
        break;
    case EM_SCROLL: {                             /* (SB_LINEUP to SB_PAGEDOWN: the lines it moved, and TRUE) */
        int l0;
        if (!(t->bits & TXTBIT_MULTILINE) || wp > SB_PAGEDOWN) break;
        ensure_layout(t);
        l0 = t->nlines ? line_at_y(t, t->scrolly) : 0;
        scroll_view(t, t->scrollx, bar_pos(t, (int)wp, 0, TRUE));
        r = MAKELRESULT((WORD)((t->nlines ? line_at_y(t, t->scrolly) : 0) - l0), TRUE);
        break;
    }
    case EM_SCROLLCARET:
        scroll_to_caret(t);
        update_caret(t);
        redraw(t);
        break;
    case EM_GETFIRSTVISIBLELINE:                  /* (one line: the first character shown) */
        ensure_layout(t);
        r = !t->nlines ? 0 : (t->bits & TXTBIT_MULTILINE) ? line_at_y(t, t->scrolly) : cp_at_x(t, 0, t->scrollx);
        break;
    case EM_GETSCROLLPOS:
        if (lp) { ((POINT *)lp)->x = t->scrollx; ((POINT *)lp)->y = t->scrolly; }
        r = 1;
        break;
    case EM_SETSCROLLPOS:
        if (lp) scroll_view(t, ((const POINT *)lp)->x, ((const POINT *)lp)->y);
        r = 1;
        break;
    case EM_FINDTEXT: case EM_FINDTEXTEX: case EM_FINDTEXTW: case EM_FINDTEXTEXW: {
        /* (FINDTEXT(EX)'s string is ANSI, the ...W ones' UTF-16; cpMax -1: to the end) */
        const FINDTEXTEXW_ *ft = (const FINDTEXTEXW_ *)lp;
        WCHAR *w = 0;
        const WCHAR *what;
        CHARRANGE found;
        r = -1;
        if (!ft || !ft->text) break;
        if (msg == EM_FINDTEXT || msg == EM_FINDTEXTEX) {
            int n = MultiByteToWideChar(CP_ACP, 0, (const char *)ft->text, -1, 0, 0);
            if (n <= 0 || !(w = alloc(n * sizeof(WCHAR)))) break;
            MultiByteToWideChar(CP_ACP, 0, (const char *)ft->text, -1, w, n);
        }
        what = w ? w : ft->text;
        r = find_text(t, (DWORD)wp, ft->chrg.cpMin, ft->chrg.cpMax, what, &found);
        if (msg == EM_FINDTEXTEX || msg == EM_FINDTEXTEXW) ((FINDTEXTEXW_ *)lp)->found = found;
        if (w) release(w);
        break;
    }
    case EM_LIMITTEXT: case EM_EXLIMITTEXT:
        t->maxlen = lp || msg == EM_LIMITTEXT ? (DWORD)(msg == EM_LIMITTEXT ? wp : lp) : 65536;
        if (!t->maxlen) t->maxlen = 65536;
        break;
    case EM_GETLIMITTEXT:
        r = t->maxlen;
        break;
    case EM_SETREADONLY:
        if (wp) t->bits |= TXTBIT_READONLY; else t->bits &= ~TXTBIT_READONLY;
        r = TRUE;
        break;
    case EM_GETEVENTMASK:
        r = t->mask;
        break;
    case EM_SETEVENTMASK:
        r = t->mask;
        t->mask = (DWORD)lp;
        break;
    case EM_GETMODIFY:
        r = t->modified ? -1 : 0;
        break;
    case EM_SETMODIFY:
        t->modified = wp != 0;
        break;
    case EM_CANUNDO:
        r = t->nundo > 0;
        break;
    case EM_CANREDO:
        r = t->nredo > 0;
        break;
    case EM_UNDO: case WM_UNDO:
        r = !(t->bits & TXTBIT_READONLY) && undo_redo(t, FALSE);
        break;
    case EM_REDO:
        r = !(t->bits & TXTBIT_READONLY) && undo_redo(t, TRUE);
        break;
    case EM_EMPTYUNDOBUFFER:
        clear_stack(t->undo, &t->nundo);
        clear_stack(t->redo, &t->nredo);
        t->typing = FALSE;
        break;
    case EM_STOPGROUPTYPING:
        t->typing = FALSE;
        break;
    case EM_SETUNDOLIMIT:
        t->undolimit = wp > UNDO_MAX ? UNDO_MAX : (int)wp;
        while (t->nundo > t->undolimit) { snap_free(&t->undo[0]); memmove(t->undo, t->undo + 1, (--t->nundo) * sizeof(SNAP)); }
        r = t->undolimit;
        break;
    case WM_COPY:
        copy_sel(t);
        break;
    case WM_CUT:
        if (!(t->bits & TXTBIT_READONLY) && copy_sel(t)) replace_sel(t, L"", 0, TRUE, FALSE);
        break;
    case WM_PASTE:
        paste(t);
        break;
    case WM_CLEAR:
        if (!(t->bits & TXTBIT_READONLY)) replace_sel(t, L"", 0, TRUE, FALSE);
        break;
    case EM_CANPASTE:
        r = !(t->bits & TXTBIT_READONLY) && can_paste(t);
        break;
    case EM_GETLINECOUNT:
        ensure_layout(t);
        r = t->nlines;
        break;
    case EM_LINEFROMCHAR: case EM_EXLINEFROMCHAR:
        ensure_layout(t);
        a = (LONG)(msg == EM_EXLINEFROMCHAR ? lp : wp);
        r = line_of(t, a < 0 ? t->active : (a > t->len ? t->len : a));
        break;
    case EM_LINEINDEX:
        ensure_layout(t);
        a = (LONG)wp < 0 ? line_of(t, t->active) : (LONG)wp;
        r = a < t->nlines ? t->lines[a].start : -1;
        break;
    case EM_LINELENGTH:
        ensure_layout(t);
        a = (LONG)wp < 0 || (LONG)wp > t->len ? t->active : (LONG)wp;
        r = t->lines[line_of(t, a)].len;
        break;
    case EM_POSFROMCHAR: {                        /* Rich Edit 2.0+: wp = POINTL *, lp = cp */
        POINTL *pt = (POINTL *)wp;
        LONG cp = (LONG)lp < 0 ? 0 : ((LONG)lp > t->len ? t->len : (LONG)lp);
        RECT rc;
        if (!pt) break;
        ensure_layout(t);
        client_rect(t, &rc);
        pt->x = rc.left + x_of(t, cp) - t->scrollx;
        pt->y = rc.top + t->lines[line_of(t, cp)].y - t->scrolly;
        break;
    }
    case EM_CHARFROMPOS:
        if (lp) r = hit(t, ((POINTL *)lp)->x, ((POINTL *)lp)->y);
        break;
    case EM_SETCHARFORMAT: {
        /* (rich text: the selection's, or all the text's, characters;
         * otherwise, and SCF_DEFAULT, the default format) */
        const CHARFORMATW *cf = (const CHARFORMATW *)lp;
        if (!cf) { r = 0; break; }
        if (RICH(t) && (wp & (SCF_SELECTION | SCF_WORD | SCF_ALL))) {
            if (wp & SCF_ALL) set_default_format(t, cf);
            r = fmt_apply_cf(t, (wp & SCF_ALL) ? 0 : selmin(t), (wp & SCF_ALL) ? t->len : selmax(t), cf);
            break;
        }
        set_default_format(t, cf);
        r = 1;
        break;
    }
    case EM_GETCHARFORMAT: {
        CHARFORMATW *cf = (CHARFORMATW *)lp;
        CHARFORMAT2W q;
        UINT n;
        if (!cf || cf->cbSize <= sizeof(UINT)) break;
        if (RICH(t) && wp == SCF_SELECTION) fmt_query(t, selmin(t), selmax(t), &q);
        else {
            memcpy(&q, &t->cf, sizeof(q));
            q.cf.dwMask = CFM_BOLD | CFM_ITALIC | CFM_UNDERLINE | CFM_STRIKEOUT | CFM_SIZE | CFM_COLOR | CFM_FACE | CFM_BACKCOLOR | CFM_SUBSCRIPT | CFM_SMALLCAPS | CFM_ALLCAPS | CFM_HIDDEN | CFM_OFFSET | CFM_SPACING;
            if (!(t->cf.cf.dwMask & CFM_BACKCOLOR) || (t->cf.cf.dwEffects & CFE_AUTOBACKCOLOR)) {
                q.cf.dwEffects |= CFE_AUTOBACKCOLOR;  /* (no highlight) */
                q.crBackColor = 0;
            }
        }
        if (cf->cbSize < sizeof(CHARFORMAT2W)) q.cf.dwMask &= ~CFM_BACKCOLOR;   /* (a CHARFORMAT has no highlight) */
        n = cf->cbSize < sizeof(q) ? cf->cbSize : sizeof(q);
        memcpy((char *)cf + sizeof(UINT), (char *)&q + sizeof(UINT), n - sizeof(UINT));
        r = cf->dwMask;
        break;
    }
    case NOVA_EM_SETFORMATACCELERATORS:
        t->accels = (DWORD)lp & (CFE_BOLD | CFE_ITALIC | CFE_UNDERLINE);
        r = 1;
        break;
    case EM_GETPARAFORMAT: {                      /* (the selection's paragraphs: their alignment, indents, spacing and tabs) */
        PARAFORMAT *pf = (PARAFORMAT *)lp;
        if (pf && pf->cbSize >= sizeof(PARAFORMAT) - sizeof(pf->rgxTabs)) {
            int a = para_query(t, selmin(t), selmax(t));
            LONG v[NPARA];
            DWORD same = para_query_ind(t, selmin(t), selmax(t), v);
            pf->dwMask = a ? PFM_ALIGNMENT : 0;
            pf->wAlignment = (WORD)(a ? a : para_align(t, selmin(t)));
            if (same & (1 << IND_START)) pf->dwMask |= PFM_STARTINDENT;
            if (same & (1 << IND_RIGHT)) pf->dwMask |= PFM_RIGHTINDENT;
            if (same & (1 << IND_OFFSET)) pf->dwMask |= PFM_OFFSET;
            pf->dxStartIndent = v[IND_START];
            pf->dxRightIndent = v[IND_RIGHT];
            pf->dxOffset = v[IND_OFFSET];
            if (pf->cbSize >= sizeof(PARAFORMAT)) {    /* (the tab stops: those the paragraphs share) */
                TABS ts;
                if (para_query_tabs(t, selmin(t), selmax(t), &ts)) pf->dwMask |= PFM_TABSTOPS;
                pf->cTabCount = ts.n;
                memset(pf->rgxTabs, 0, sizeof(pf->rgxTabs));
                memcpy(pf->rgxTabs, ts.pos, ts.n * sizeof(LONG));
            }
            if (pf->cbSize >= sizeof(PARAFORMAT2)) {   /* (PARAFORMAT2: the spacing too) */
                PARAFORMAT2 *p2 = (PARAFORMAT2 *)pf;
                if (same & (1 << IND_BEFORE)) pf->dwMask |= PFM_SPACEBEFORE;
                if (same & (1 << IND_AFTER)) pf->dwMask |= PFM_SPACEAFTER;
                if ((same & (1 << IND_RULE)) && (same & (1 << IND_LINE))) pf->dwMask |= PFM_LINESPACING;
                p2->dySpaceBefore = v[IND_BEFORE];
                p2->dySpaceAfter = v[IND_AFTER];
                p2->bLineSpacingRule = (BYTE)v[IND_RULE];
                p2->dyLineSpacing = v[IND_LINE];
            }
            {                                     /* (the list, part 15: PARAFORMAT2's start, style and tab too) */
                LISTFMT lf;
                DWORD ls = para_query_list(t, selmin(t), selmax(t), &lf);
                if (ls & LIST_TYPE) pf->dwMask |= PFM_NUMBERING;
                pf->wNumbering = lf.type;
                if (pf->cbSize >= sizeof(PARAFORMAT2)) {
                    PARAFORMAT2 *p2 = (PARAFORMAT2 *)pf;
                    if (ls & LIST_START) pf->dwMask |= PFM_NUMBERINGSTART;
                    if (ls & LIST_STYLE) pf->dwMask |= PFM_NUMBERINGSTYLE;
                    if (ls & LIST_TAB) pf->dwMask |= PFM_NUMBERINGTAB;
                    p2->wNumberingStart = (WORD)lf.start;
                    p2->wNumberingStyle = lf.style;
                    p2->wNumberingTab = (WORD)lf.tab;
                }
            }
            r = pf->dwMask;
        }
        break;
    }
    case EM_SETPARAFORMAT: {                      /* (the alignment, indents, spacing and tabs; SPF_SETDEFAULT: the default's) */
        const PARAFORMAT *pf = (const PARAFORMAT *)lp;
        const PARAFORMAT2 *p2 = pf && pf->cbSize >= sizeof(PARAFORMAT2) ? (const PARAFORMAT2 *)pf : 0;
        DWORD set = 0, lset;
        LONG v[NPARA], cur[NPARA];
        int i;
        r = TRUE;
        if (!pf || pf->cbSize < sizeof(PARAFORMAT) - sizeof(pf->rgxTabs)) break;
        lset = ((pf->dwMask & PFM_NUMBERING) ? LIST_TYPE : 0)   /* (the list's parts, part 15) */
             | (p2 && (pf->dwMask & PFM_NUMBERINGSTART) ? LIST_START : 0)
             | (p2 && (pf->dwMask & PFM_NUMBERINGSTYLE) ? LIST_STYLE : 0)
             | (p2 && (pf->dwMask & PFM_NUMBERINGTAB) ? LIST_TAB : 0);
        if ((pf->dwMask & PFM_ALIGNMENT) && (pf->wAlignment < PFA_LEFT || pf->wAlignment > PFA_JUSTIFY)) { r = FALSE; break; }
        if (p2 && (pf->dwMask & PFM_LINESPACING) && p2->bLineSpacingRule > 5) { r = FALSE; break; }
        if ((pf->dwMask & PFM_NUMBERING) && pf->wNumbering > PFN_UCROMAN) { r = FALSE; break; }
        if ((pf->dwMask & PFM_TABSTOPS) && (pf->cbSize < sizeof(PARAFORMAT) || pf->cTabCount < 0 || pf->cTabCount > MAX_TAB_STOPS)) {
            r = FALSE;
            break;
        }
        /* (PFM_OFFSETINDENT: dxStartIndent moves the start indent, from
         * that of the first paragraph) */
        para_query_ind(t, selmin(t), selmax(t), cur);
        v[IND_START] = (pf->dwMask & PFM_OFFSETINDENT) ? cur[IND_START] + pf->dxStartIndent : pf->dxStartIndent;
        v[IND_RIGHT] = pf->dxRightIndent;
        v[IND_OFFSET] = pf->dxOffset;
        if (pf->dwMask & (PFM_STARTINDENT | PFM_OFFSETINDENT)) set |= 1 << IND_START;
        if (pf->dwMask & PFM_RIGHTINDENT) set |= 1 << IND_RIGHT;
        if (pf->dwMask & PFM_OFFSET) set |= 1 << IND_OFFSET;
        if (p2) {                                 /* (PARAFORMAT2: the spacing; a rule and its spacing go together) */
            v[IND_BEFORE] = p2->dySpaceBefore;
            v[IND_AFTER] = p2->dySpaceAfter;
            v[IND_RULE] = p2->bLineSpacingRule;
            v[IND_LINE] = p2->bLineSpacingRule >= 3 ? p2->dyLineSpacing : 0;   /* (single to double take none) */
            if (pf->dwMask & PFM_SPACEBEFORE) set |= 1 << IND_BEFORE;
            if (pf->dwMask & PFM_SPACEAFTER) set |= 1 << IND_AFTER;
            if (pf->dwMask & PFM_LINESPACING) set |= (1 << IND_RULE) | (1 << IND_LINE);
        } else v[IND_BEFORE] = v[IND_AFTER] = v[IND_RULE] = v[IND_LINE] = 0;
        if (wp & SPF_SETDEFAULT) {                /* (plain text's one paragraph format is the default) */
            if (pf->dwMask & PFM_ALIGNMENT) {
                t->defalign = pf->wAlignment;
                if (!RICH(t)) t->lastalign = 0;
            }
            for (i = 0; i < NPARA; i++)
                if (set & (1u << i)) {
                    t->defind[i] = v[i];
                    if (!RICH(t)) t->lastind.set &= (BYTE)~(1 << i);
                }
            if (pf->dwMask & PFM_TABSTOPS) {
                tabs_from(&t->deftabs, pf->cTabCount, pf->rgxTabs);
                if (!RICH(t)) memset(&t->lasttabs, 0, sizeof(t->lasttabs));
            }
            if (lset) {
                list_from(&t->deflist, pf);
                if (!RICH(t)) memset(&t->lastlist, 0, sizeof(t->lastlist));
            }
            t->dirty = TRUE;
            redraw(t);
        } else {
            if (pf->dwMask & PFM_ALIGNMENT) r = para_apply(t, selmin(t), selmax(t), pf->wAlignment);
            if (r && set) r = para_apply_ind(t, selmin(t), selmax(t), set, v);
            if (r && (pf->dwMask & PFM_TABSTOPS)) {
                TABS ts;
                tabs_from(&ts, pf->cTabCount, pf->rgxTabs);
                r = para_apply_tabs(t, selmin(t), selmax(t), &ts);
            }
            if (r && lset) {
                LISTFMT lf;
                memset(&lf, 0, sizeof(lf));
                list_from(&lf, pf);
                r = para_apply_list(t, selmin(t), selmax(t), lset, &lf);
            }
        }
        if (r && t->focus) update_caret(t);
        break;
    }
    case EM_GETOPTIONS:
        r = t->options;
        break;
    case EM_SETOPTIONS:
        if (wp == 1) t->options = (DWORD)lp;             /* ECOOP_SET */
        else if (wp == 2) t->options |= (DWORD)lp;       /* ECOOP_OR */
        else if (wp == 3) t->options &= (DWORD)lp;       /* ECOOP_AND */
        else if (wp == 4) t->options ^= (DWORD)lp;       /* ECOOP_XOR */
        r = t->options;
        break;
    case EM_GETEDITSTYLE:
        r = t->editstyle;
        break;
    case EM_SETEDITSTYLE:
        t->editstyle = (t->editstyle & ~(DWORD)lp) | ((DWORD)wp & (DWORD)lp);
        r = t->editstyle;
        break;
    case EM_GETLANGOPTIONS:
        r = t->langopts;
        break;
    case EM_SETLANGOPTIONS:
        t->langopts = (DWORD)lp;
        r = 1;
        break;
    case EM_GETTEXTMODE:
        r = t->textmode;
        break;
    case EM_SETTEXTMODE:
        if (t->len) { r = 1; break; }             /* (only while empty, as Rich Edit) */
        t->textmode = (DWORD)wp;
        break;
    case EM_AUTOURLDETECT:                        /* (links: part 2 of the Rich Edit window) */
        if (t->urls != (LONG)wp) {
            t->urls = (LONG)wp;
            t->dirty = TRUE;
            redraw(t);
        }
        break;
    case EM_GETAUTOURLDETECT_:
        r = t->urls;
        break;
    case EM_HIDESELECTION:
        break;
    case EM_SETOLECALLBACK: {                     /* (held, as Rich Edit holds it) */
        IRichEditOleCallback_ *cb = (IRichEditOleCallback_ *)lp;
        if (cb) cb->lpVtbl->AddRef(cb);
        if (t->olecb) t->olecb->lpVtbl->Release(t->olecb);
        t->olecb = cb;
        r = TRUE;
        break;
    }
    case EM_SETTOUCHOPTIONS:
        if (wp) t->touchopts = lp ? t->touchopts | (DWORD)wp : t->touchopts & ~(DWORD)wp;
        break;
    case EM_GETTOUCHOPTIONS:
        r = (t->touchopts & (DWORD)wp) != 0;
        break;
    case EM_GETOLEINTERFACE:                      /* IRichEditOle, whose QueryInterface gives the TOM */
        if (!lp) break;
        *(void **)lp = &t->reole;
        t->outer->lpVtbl->AddRef(t->outer);
        r = TRUE;
        break;
    default:
        hr = S_FALSE;
        break;
    }
    if (res) *res = r;
    return hr;
}

/* ---- drawing ------------------------------------------------------------ */
/* the leader of tab @i of the line at @start (part 14), in font @key on the
 * baseline @base, over the gap the tab leaves before its text (x0 + dx[i-1]
 * to x0 + dx[i]) a little in from both ends: the dots, dashes, line, thick
 * line or double line its stop asks for (none for the default stops), the
 * dots and dashes on a grid so they line up from line to line */
void tab_leader(TS *t, int key, LONG start, LONG i, const int *dx, LONG x0, LONG base,
                void (*bar)(void *, LONG, LONG, LONG, LONG), void *ctx)
{
    TABS ts;
    LONG h, asc, s, l, r, x, p, m, left = i ? dx[i - 1] : 0;
    int a, ld;
    para_tabs(t, start, &ts);
    if (!ts.n) return;
    tab_next(t, &ts, line_origin(t, start) + left, &a, &ld);
    if (ld < 1 || ld > 5) return;
    fmt_metrics(t, 0, key, &h, &asc);
    s = (h + 12) / 24;                            /* (a dot's size and a line's thickness, as an underline's) */
    if (s < 1) s = 1;
    l = x0 + left + 2 * s;
    r = x0 + dx[i] - 2 * s;
    if (r - l < 2 * s) return;
    switch (ld) {
    case 1: case 2:                               /* (dots every 4, dashes 4 long every 6) */
        p = (ld == 1 ? 4 : 6) * s;
        m = l % p;
        if (m < 0) m += p;
        for (x = m ? l + p - m : l; x < r; x += p)
            bar(ctx, x, base - s, ld == 1 ? (x + s < r ? x + s : r) : (x + 4 * s < r ? x + 4 * s : r), base);
        break;
    case 3: bar(ctx, l, base, r, base + s); break;
    case 4: bar(ctx, l, base, r, base + 2 * s); break;
    default: bar(ctx, l, base - 2 * s, r, base - s); bar(ctx, l, base, r, base + s); break;
    }
}

/* the bar stops of the paragraph holding the line at @start (part 14): a
 * line down the whole of that line (@y, @h tall) at each, whether or not a
 * tab is near it; @x0 is where the line's text starts */
void tab_bars(TS *t, LONG start, LONG x0, LONG y, LONG h, void (*bar)(void *, LONG, LONG, LONG, LONG), void *ctx)
{
    TABS ts;
    LONG k, x;
    para_tabs(t, start, &ts);
    for (k = 0; k < ts.n; k++) {
        if (((ts.pos[k] >> 24) & 0xf) != 4) continue;
        x = x0 - line_origin(t, start) + TAB_POS(ts.pos[k]) / 15;
        bar(ctx, x, y, x + 1, y + h);
    }
}

typedef struct { HDC dc; COLORREF c; } GDIBAR;
static void gdi_bar(void *ctx, LONG l, LONG tp, LONG r, LONG b)
{
    GDIBAR *g = ctx;
    RECT rc;
    HBRUSH br = CreateSolidBrush(g->c);
    SetRect(&rc, l, tp, r, b);
    FillRect(g->dc, &rc, br);
    DeleteObject(br);
}

/* characters [a, b) of a line (@s as shown, @dx its widths) from x0 on
 * the baseline @base, each run in its format's font, colour, underline and
 * strikethrough: @fg is the automatic colour, or (@sel, over the
 * selection's highlight) all of them */
/* a link's characters (found, or CFE_LINK in their format): underlined, in
 * the link colour */
static BOOL is_link(TS *t, LONG cp, int f) { return (t->nlinks && link_at(t, cp, 0)) || (fmt_effects(t, f) & CFE_LINK_); }
static COLORREF link_color(TS *t)
{
    COLORREF c = syscolor(t, COLOR_HOTLIGHT);
    return c ? c : RGB(0, 102, 204);
}

static void draw_runs(TS *t, HDC dc, const WCHAR *s, const int *dx, LONG start, LONG a, LONG b, LONG x0, LONG base,
                      COLORREF fg, BOOL sel)
{
    LONG i, j, k, m;
    for (i = a; i < b; i = j) {
        int f = fmt_at(t, start + i);
        BOOL lk = is_link(t, start + i, f);
        LONG xa = x0 + (i ? dx[i - 1] : 0), xb;
        GDIBAR g;
        int key = fmt_key(t, f);
        LONG fh, fa, rb = base - fmt_lift(t, f);  /* (its own baseline: a superscript's above the line's, part 16, offset text's, part 18) */
        for (j = i + 1; j < b && fmt_at(t, start + j) == f && is_link(t, start + j, f) == lk; j++) ;
        if (fmt_effects(t, f) & CFE_HIDDEN) continue;   /* (hidden text: not drawn, part 19) */
        xb = x0 + dx[j - 1];
        g.dc = dc;
        g.c = (sel || t->mono == 2) ? fg : lk ? link_color(t) : fmt_color(t, f, fg);
        SelectObject(dc, fmt_font(t, key));
        SetTextColor(dc, g.c);
        for (k = i; k < j; k = m + 1) {           /* (in pieces between its tabs, each where measure() puts it) */
            LONG p, q;
            for (m = k; m < j && shown(t, start + m) != L'\t'; m++) ;
            for (p = k; p < m; p = q) {           /* (each in its font: small capitals in theirs, part 17) */
                int ck = char_key(t, start + p);
                for (q = p + 1; q < m && char_key(t, start + q) == ck; q++) ;
                INT stackadv[64], *adv = 0;
                fmt_metrics(t, dc, ck, &fh, &fa);
                SelectObject(dc, fmt_font(t, ck));
                if (fmt_gap(t, f) && (adv = q - p > 64 ? alloc((q - p) * sizeof(INT)) : stackadv)) {   /* (spaced: each glyph where measure() puts it, part 18) */
                    LONG c;
                    for (c = p; c < q; c++) adv[c - p] = dx[c] - (c ? dx[c - 1] : 0);
                }
                ExtTextOutW(dc, x0 + (p ? dx[p - 1] : 0), rb - fa, 0, 0, s + p, (UINT)(q - p), adv);   /* (its top: on its baseline) */
                if (adv && adv != stackadv) release(adv);
            }
            if (m < j) tab_leader(t, key, start, m, dx, x0, base, gdi_bar, &g);
        }
        fmt_decorate(t, key, fmt_effects(t, f) | (lk ? CFE_UNDERLINE : 0), xa, xb, rb, gdi_bar, &g);
    }
}

/* the highlights behind a line's characters (CHARFORMAT2's crBackColor):
 * each run's that has one, filled from the line's top @y, @h tall, before
 * its text is drawn over it (in TxDrawD2D's coverage pass, white) */
static void draw_backs(TS *t, HDC dc, LONG start, LONG n, const int *dx, LONG x0, LONG y, LONG h)
{
    LONG i, j;
    for (i = 0; i < n; i = j) {
        int f = fmt_at(t, start + i);
        COLORREF bk;
        for (j = i + 1; j < n && fmt_at(t, start + j) == f; j++) ;
        if (fmt_back(t, f, &bk)) {
            GDIBAR g;
            g.dc = dc;
            g.c = t->mono == 2 ? RGB(255, 255, 255) : bk;
            gdi_bar(&g, x0 + (i ? dx[i - 1] : 0), y, x0 + dx[j - 1], y + h);
        }
    }
}

static void draw(TS *t, HDC dc, const RECT *bounds)
{
    RECT rc = *bounds, cl;
    TXTBACKSTYLE back = TXTBACK_OPAQUE;
    COLORREF fg = syscolor(t, COLOR_WINDOWTEXT);    /* (the automatic colour: fmt_color gives each run's) */
    COLORREF selbg = syscolor(t, COLOR_HIGHLIGHT), selfg = syscolor(t, COLOR_HIGHLIGHTTEXT);
    BOOL showsel = t->focus || !(t->bits & TXTBIT_HIDESELECTION);
    LONG smin = selmin(t), smax = selmax(t);
    HGDIOBJ old;
    HRGN clip;
    int i, savedc;
    if (t->host) HOST(t)->TxGetBackStyle(t->host, &back);
    if (t->mono) back = TXTBACK_TRANSPARENT;      /* (TxDrawD2D's passes: on black) */
    if (t->mono == 2) fg = selbg = selfg = RGB(255, 255, 255);
    savedc = SaveDC(dc);
    clip = CreateRectRgn(rc.left, rc.top, rc.right, rc.bottom);
    SelectClipRgn(dc, clip);
    DeleteObject(clip);
    if (back == TXTBACK_OPAQUE) {
        HBRUSH br = CreateSolidBrush(syscolor(t, COLOR_WINDOW));
        FillRect(dc, &rc, br);
        DeleteObject(br);
    }
    /* the text lays out in the drawn rectangle */
    (void)cl;
    if (stale(t, rc.right - rc.left)) layout(t, dc, rc.right - rc.left);
    old = SelectObject(dc, t->font);
    SetBkMode(dc, TRANSPARENT);
    for (i = 0; i < t->nlines; i++) {
        LINE *ln = &t->lines[i];
        LONG y = rc.top + ln->y - t->scrolly, n = ln->len, k, x0 = rc.left - t->scrollx + ln->shift;
        WCHAR stackbuf[256], *s = stackbuf;
        int *dx = 0;
        if (y + ln->h <= rc.top || y >= rc.bottom) continue;
        if (n > 256) s = alloc(n * sizeof(WCHAR));
        if (n && !(dx = alloc(n * sizeof(int)))) { if (s != stackbuf) release(s); continue; }
        for (k = 0; k < n; k++) s[k] = shown(t, ln->start + k) == L'\t' ? L' ' : shown(t, ln->start + k);
        if (n) measure(t, dc, ln->start, n, dx, 0);
        draw_backs(t, dc, ln->start, n, dx, x0, y, ln->h);
        if (ln->mark) {                           /* (a list paragraph's marker, part 15: in its room before the text) */
            WCHAR mk[16];
            int f, mn = line_marker(t, i, mk, &f), key = fmt_key(t, f);
            LONG fh, fa;
            fmt_metrics(t, dc, key, &fh, &fa);
            SelectObject(dc, fmt_font(t, key));
            SetTextColor(dc, t->mono == 2 ? fg : fmt_color(t, f, fg));
            if (mn > 0) ExtTextOutW(dc, x0 - ln->list, y + ln->asc - fa, 0, 0, mk, (UINT)mn, 0);
        }
        {                                         /* (bar stops, part 14) */
            GDIBAR g;
            g.dc = dc;
            g.c = fg;
            tab_bars(t, ln->start, x0, y, ln->h, gdi_bar, &g);
        }
        draw_runs(t, dc, s, dx, ln->start, 0, n, x0, y + ln->asc, fg, FALSE);
        /* the selected part again, over its highlight */
        if (showsel && smin < smax && smax > ln->start && smin <= ln->start + n) {
            LONG a = smin > ln->start ? smin - ln->start : 0, b = smax < ln->start + n ? smax - ln->start : n;
            BOOL eol = smax > ln->start + n && i + 1 < t->nlines;   /* (the paragraph mark) */
            LONG xa = x0 + (a ? dx[a - 1] : 0);
            LONG xb = x0 + (b ? dx[b - 1] : 0) + (eol ? ln->h / 3 : 0);
            RECT sr;
            HBRUSH br = CreateSolidBrush(selbg);
            SetRect(&sr, xa, y, xb, y + ln->h);
            FillRect(dc, &sr, br);
            DeleteObject(br);
            draw_runs(t, dc, s, dx, ln->start, a, b, x0, y + ln->asc, selfg, TRUE);
        }
        release(dx);
        if (s != stackbuf) release(s);
    }
    SelectObject(dc, old);
    RestoreDC(dc, savedc);
}

/* ---- ITextServices2 ----------------------------------------------------- */
static HRESULT STDMETHODCALLTYPE ts_qi(ITextServices2 *me, REFIID iid, void **out)
{
    TS *t = FROM_IFACE(me);
    return t->outer->lpVtbl->QueryInterface(t->outer, iid, out);
}
static ULONG STDMETHODCALLTYPE ts_addref(ITextServices2 *me) { TS *t = FROM_IFACE(me); return t->outer->lpVtbl->AddRef(t->outer); }
static ULONG STDMETHODCALLTYPE ts_release(ITextServices2 *me) { TS *t = FROM_IFACE(me); return t->outer->lpVtbl->Release(t->outer); }

static HRESULT TXAPI ts_send(ITextServices2 *me, UINT msg, WPARAM wp, LPARAM lp, LRESULT *res)
{
    TS *t = FROM_IFACE(me);
    if (res) *res = 0;
    return send(t, msg, wp, lp, res);
}

static HRESULT TXAPI ts_draw(ITextServices2 *me, DWORD aspect, LONG lindex, void *info, DVTARGETDEVICE *td,
                             HDC hdc, HDC target, LPCRECTL bounds, LPCRECTL wbounds, LPRECT update,
                             TXCONTINUE cont, DWORD contparam, LONG view)
{
    TS *t = FROM_IFACE(me);
    RECT rc;
    BOOL host = FALSE;
    (void)aspect; (void)lindex; (void)info; (void)td; (void)target; (void)wbounds; (void)update;
    (void)cont; (void)contparam; (void)view;
    if (bounds) SetRect(&rc, bounds->left, bounds->top, bounds->right, bounds->bottom);
    else client_rect(t, &rc);
    if (!hdc) {
        if (!t->host || !(hdc = HOST(t)->TxGetDC(t->host))) return E_INVALIDARG;
        host = TRUE;
    }
    t->drawdc = hdc;
    draw(t, hdc, &rc);
    t->drawdc = 0;
    if (host) HOST(t)->TxReleaseDC(t->host, hdc);
    return S_OK;
}

/* where the view is on the text, for a host's scroll bars: 0 to the text's
 * height (width), the view's height (width) a page (part 1 of the Rich
 * Edit window) */
static HRESULT TXAPI ts_hscroll(ITextServices2 *me, LONG *min, LONG *max, LONG *pos, LONG *page, BOOL *enabled)
{
    get_scroll(FROM_IFACE(me), FALSE, min, max, pos, page, enabled);
    return S_OK;
}

static HRESULT TXAPI ts_vscroll(ITextServices2 *me, LONG *min, LONG *max, LONG *pos, LONG *page, BOOL *enabled)
{
    get_scroll(FROM_IFACE(me), TRUE, min, max, pos, page, enabled);
    return S_OK;
}

static HRESULT TXAPI ts_setcursor(ITextServices2 *me, DWORD aspect, LONG lindex, void *info, DVTARGETDEVICE *td,
                                  HDC hdc, HDC target, LPCRECT client, INT x, INT y)
{
    TS *t = FROM_IFACE(me);
    CHARRANGE cr;
    (void)aspect; (void)lindex; (void)info; (void)td; (void)hdc; (void)target; (void)client;
    if (link_hit(t, WM_SETCURSOR, 0, MAKELPARAM((WORD)x, (WORD)y), &cr) == S_FALSE) return S_OK;   /* (the host set its own) */
    if (cr.cpMax > cr.cpMin) {
        if (t->host) HOST(t)->TxSetCursor(t->host, LoadCursorW(0, IDC_HAND), FALSE);   /* (over a link: the hand) */
        return S_OK;
    }
    if (t->host) HOST(t)->TxSetCursor(t->host, LoadCursorW(0, IDC_IBEAM), TRUE);
    return S_OK;
}

static HRESULT TXAPI ts_hit(ITextServices2 *me, DWORD aspect, LONG lindex, void *info, DVTARGETDEVICE *td,
                            HDC hdc, HDC target, LPCRECT client, INT x, INT y, DWORD *res)
{
    TS *t = FROM_IFACE(me);
    RECT rc;
    (void)aspect; (void)lindex; (void)info; (void)td; (void)hdc; (void)target;
    if (!res) return E_INVALIDARG;
    if (client) rc = *client; else client_rect(t, &rc);
    *res = x >= rc.left && x < rc.right && y >= rc.top && y < rc.bottom ? HITRESULT_HIT : HITRESULT_OUTSIDE;
    return S_OK;
}

static HRESULT TXAPI ts_activate(ITextServices2 *me, LPCRECT client)
{
    TS *t = FROM_IFACE(me);
    t->inplace = TRUE;
    if (client) t->client = *client;
    t->dirty = TRUE;
    return S_OK;
}
static HRESULT TXAPI ts_deactivate(ITextServices2 *me) { FROM_IFACE(me)->inplace = FALSE; return S_OK; }
static HRESULT TXAPI ts_uiactivate(ITextServices2 *me) { (void)me; return S_OK; }
static HRESULT TXAPI ts_uideactivate(ITextServices2 *me) { (void)me; return S_OK; }

static HRESULT TXAPI ts_gettext(ITextServices2 *me, BSTR *out)
{
    TS *t = FROM_IFACE(me);
    if (!out) return E_INVALIDARG;
    *out = t->len ? SysAllocStringLen(t->text, (UINT)t->len) : 0;
    return t->len && !*out ? E_OUTOFMEMORY : S_OK;
}

static HRESULT TXAPI ts_settext(ITextServices2 *me, LPCWSTR s)
{
    set_text(FROM_IFACE(me), s, -1);
    return S_OK;
}

static HRESULT TXAPI ts_targetx(ITextServices2 *me, LONG *x)
{
    TS *t = FROM_IFACE(me);
    if (!x) return E_INVALIDARG;
    ensure_layout(t);
    *x = x_of(t, t->active);
    return S_OK;
}

static HRESULT TXAPI ts_baseline(ITextServices2 *me, LONG *pos)
{
    TS *t = FROM_IFACE(me);
    if (!pos) return E_INVALIDARG;
    ensure_layout(t);
    *pos = t->nlines ? t->lines[0].asc : t->ascent;
    return S_OK;
}

static HRESULT natural(TS *t, HDC hdc, DWORD mode, LONG *width, LONG *height, LONG *ascent)
{
    LONG w = width && *width > 0 ? *width : 0, maxw = 0;
    int i;
    BOOL host = FALSE;
    (void)mode;
    if (!width || !height) return E_INVALIDARG;
    if (!hdc) hdc = get_dc(t, &host);
    t->drawdc = hdc;
    layout(t, hdc, w);
    t->drawdc = 0;
    put_dc(t, hdc, host);
    for (i = 0; i < t->nlines; i++) if (t->lines[i].width + t->lines[i].pad > maxw) maxw = t->lines[i].width + t->lines[i].pad;
    *width = maxw + 1;                            /* (room for the caret) */
    *height = t->nlines ? t->texth : t->lineh;
    if (ascent) *ascent = t->nlines ? t->lines[0].asc : t->ascent;
    t->dirty = TRUE;                              /* (the next draw lays out for its own width) */
    return S_OK;
}

static HRESULT TXAPI ts_natural(ITextServices2 *me, DWORD aspect, HDC hdc, HDC target, DVTARGETDEVICE *td,
                                DWORD mode, const SIZEL *extent, LONG *width, LONG *height)
{
    (void)aspect; (void)target; (void)td; (void)extent;
    return natural(FROM_IFACE(me), hdc, mode, width, height, 0);
}

static HRESULT TXAPI ts_natural2(ITextServices2 *me, DWORD aspect, HDC hdc, HDC target, DVTARGETDEVICE *td,
                                 DWORD mode, const SIZEL *extent, LONG *width, LONG *height, LONG *ascent)
{
    (void)aspect; (void)target; (void)td; (void)extent;
    return natural(FROM_IFACE(me), hdc, mode, width, height, ascent);
}

static HRESULT TXAPI ts_droptarget(ITextServices2 *me, IDropTarget **out)
{
    (void)me;
    if (out) *out = 0;
    return E_NOTIMPL;
}

static HRESULT TXAPI ts_bits(ITextServices2 *me, DWORD mask, DWORD bits)
{
    TS *t = FROM_IFACE(me);
    t->bits = (t->bits & ~mask) | (bits & mask);
    if (mask & TXTBIT_CHARFORMATCHANGE) refresh_format(t);
    if (mask & TXTBIT_PARAFORMATCHANGE) para_refresh(t);
    if (mask & (TXTBIT_MAXLENGTHCHANGE | TXTBIT_USEPASSWORD)) {
        DWORD max = 0;
        WCHAR ch = 0;
        if (t->host && HOST(t)->TxGetMaxLength(t->host, &max) == S_OK && max) t->maxlen = max;
        if (t->host && (t->bits & TXTBIT_USEPASSWORD) && HOST(t)->TxGetPasswordChar(t->host, &ch) == S_OK && ch) t->pwch = ch;
    }
    if (!(t->bits & TXTBIT_MULTILINE) && (mask & TXTBIT_MULTILINE)) {   /* (one line keeps its first paragraph) */
        LONG i = 0;
        while (i < t->len && t->text[i] != L'\r') i++;
        t->len = i;
        if (t->anchor > i) t->anchor = i;
        if (t->active > i) t->active = i;
        tom_clamp(t);
    }
    t->dirty = TRUE;
    redraw(t);
    return S_OK;
}

static HRESULT TXAPI ts_cached(ITextServices2 *me, DWORD *width, DWORD *height)
{
    TS *t = FROM_IFACE(me);
    LONG maxw = 0;
    int i;
    ensure_layout(t);
    for (i = 0; i < t->nlines; i++) if (t->lines[i].width + t->lines[i].pad > maxw) maxw = t->lines[i].width + t->lines[i].pad;
    if (width) *width = (DWORD)maxw;
    if (height) *height = (DWORD)(t->nlines ? t->texth : t->lineh);
    return S_OK;
}

/* Direct2D drawing: the text is drawn as TxDraw draws it, into a 32-bit
 * bitmap, which goes onto the render target with DrawBitmap.  When the host
 * wants the background left alone (TXTBACK_TRANSPARENT, as XAML's text
 * boxes do), the text is drawn twice on black: in its colours, which is
 * the colour already multiplied by the coverage, and all in white, whose
 * brightness is the coverage, so the bitmap is premultiplied BGRA */
typedef struct { UINT32 width, height; } D2DSIZEU_;
typedef struct { float left, top, right, bottom; } D2DRECTF_;
typedef struct { UINT32 format, alpha; float dpix, dpiy; } D2DBMPPROPS_;
typedef HRESULT (STDMETHODCALLTYPE *D2DCREATEBITMAP_)(void *, D2DSIZEU_, const void *, UINT32, const D2DBMPPROPS_ *, IUnknown **);
typedef void (STDMETHODCALLTYPE *D2DDRAWBITMAP_)(void *, IUnknown *, const D2DRECTF_ *, float, UINT32, const D2DRECTF_ *);

static HBITMAP dib(HDC dc, LONG w, LONG h, DWORD **bits)
{
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;                   /* (top-down) */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    return CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)bits, 0, 0);
}

static void draw_pass(TS *t, HDC dc, HBITMAP bmp, DWORD *bits, LONG w, LONG h, int pass)
{
    HGDIOBJ old = SelectObject(dc, bmp);
    RECT rc;
    SetRect(&rc, 0, 0, w, h);
    memset(bits, 0, (SIZE_T)w * h * 4);
    t->mono = pass;
    t->drawdc = dc;
    draw(t, dc, &rc);
    t->drawdc = 0;
    t->mono = 0;
    GdiFlush();
    SelectObject(dc, old);
}

static HRESULT TXAPI ts_drawd2d(ITextServices2 *me, ID2D1RenderTarget_ *rt, LPCRECTL bounds, LPRECT update, LONG view)
{
    TS *t = FROM_IFACE(me);
    void **vt;
    RECT rc;
    LONG w, h, i;
    HDC dc;
    HBITMAP colour = 0, cover = 0;
    DWORD *cbits = 0, *abits = 0;
    TXTBACKSTYLE back = TXTBACK_OPAQUE;
    IUnknown *bitmap = 0;
    D2DSIZEU_ size;
    D2DBMPPROPS_ props = {87, 1, 96.0f, 96.0f};   /* DXGI_FORMAT_B8G8R8A8_UNORM, premultiplied */
    D2DRECTF_ dst;
    HRESULT hr;
    (void)update; (void)view;
    if (!rt) return E_INVALIDARG;
    if (bounds) SetRect(&rc, bounds->left, bounds->top, bounds->right, bounds->bottom);
    else client_rect(t, &rc);
    w = rc.right - rc.left;
    h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return S_OK;
    if (!t->memdc) t->memdc = CreateCompatibleDC(0);
    dc = t->memdc;
    if (t->host) HOST(t)->TxGetBackStyle(t->host, &back);
    if (t->face) {
        /* the host's DirectWrite face: glyph runs (dwtext.c), laid out for
         * the drawn width first, as draw() does */
        if (stale(t, w)) layout(t, dc, w);
        return dw_draw(t, rt, &rc, back == TXTBACK_OPAQUE);
    }
    if (!(colour = dib(dc, w, h, &cbits))) return E_OUTOFMEMORY;
    if (back == TXTBACK_OPAQUE) {
        draw_pass(t, dc, colour, cbits, w, h, 0);
        for (i = 0; i < w * h; i++) cbits[i] |= 0xff000000;
    } else {
        if (!(cover = dib(dc, w, h, &abits))) { DeleteObject(colour); return E_OUTOFMEMORY; }
        draw_pass(t, dc, colour, cbits, w, h, 1);
        draw_pass(t, dc, cover, abits, w, h, 2);
        for (i = 0; i < w * h; i++) {
            DWORD a = abits[i], c = cbits[i], r = (c >> 16) & 0xff, g = (c >> 8) & 0xff, b = c & 0xff;
            DWORD k = (a >> 16) & 0xff;
            if (((a >> 8) & 0xff) > k) k = (a >> 8) & 0xff;
            if ((a & 0xff) > k) k = a & 0xff;
            if (r > k) r = k;
            if (g > k) g = k;
            if (b > k) b = k;
            cbits[i] = (k << 24) | (r << 16) | (g << 8) | b;
        }
    }
    vt = *(void ***)rt;
    size.width = (UINT32)w;
    size.height = (UINT32)h;
    hr = ((D2DCREATEBITMAP_)vt[NOVA_D2D_CREATEBITMAP])(rt, size, cbits, (UINT32)w * 4, &props, &bitmap);
    if (SUCCEEDED(hr) && bitmap) {
        dst.left = (float)rc.left;
        dst.top = (float)rc.top;
        dst.right = (float)rc.right;
        dst.bottom = (float)rc.bottom;
        ((D2DDRAWBITMAP_)vt[NOVA_D2D_DRAWBITMAP])(rt, bitmap, &dst, 1.0f, 0, 0);   /* (nearest neighbour) */
        bitmap->lpVtbl->Release(bitmap);
    }
    DeleteObject(colour);
    if (cover) DeleteObject(cover);
    return hr;
}

static const ITextServices2Vtbl ts_vtbl = {
    ts_qi, ts_addref, ts_release,
    ts_send, ts_draw, ts_hscroll, ts_vscroll, ts_setcursor, ts_hit,
    ts_activate, ts_deactivate, ts_uiactivate, ts_uideactivate,
    ts_gettext, ts_settext, ts_targetx, ts_baseline, ts_natural, ts_droptarget,
    ts_bits, ts_cached, ts_natural2, ts_drawd2d,
};

/* ---- the object's own IUnknown ------------------------------------------ */
static HRESULT STDMETHODCALLTYPE in_qi(IUnknown *me, REFIID iid, void **out)
{
    TS *t = FROM_INNER(me);
    static const IID iid_ts = NOVA_IID_ITextServices, iid_ts2 = NOVA_IID_ITextServices2;
    if (!out) return E_POINTER;
    *out = 0;
    if (IsEqualGUID(iid, &iid_unknown)) *out = &t->inner;
    else if (IsEqualGUID(iid, &iid_ts) || IsEqualGUID(iid, &iid_ts2)) *out = &t->iface;
    else return tom_qi(t, iid, out);              /* (ITextDocument2 and the rest of the TOM) */
    ((IUnknown *)*out)->lpVtbl->AddRef((IUnknown *)*out);
    return S_OK;
}

static ULONG STDMETHODCALLTYPE in_addref(IUnknown *me) { return (ULONG)InterlockedIncrement(&FROM_INNER(me)->ref); }

static ULONG STDMETHODCALLTYPE in_release(IUnknown *me)
{
    TS *t = FROM_INNER(me);
    LONG r = InterlockedDecrement(&t->ref);
    if (!r) {
        if (t->olecb) t->olecb->lpVtbl->Release(t->olecb);
        tom_free(t);
        dw_free(t);
        clear_stack(t->undo, &t->nundo);
        clear_stack(t->redo, &t->nredo);
        if (t->font) DeleteObject(t->font);
        fmt_free_fonts(t);
        if (t->memdc) DeleteDC(t->memdc);
        release(t->lines);
        release(t->links);
        release(t->text);
        release(t->fmt);
        release(t);
    }
    return (ULONG)r;
}

static const IUnknownVtbl in_vtbl = { in_qi, in_addref, in_release };

/* CreateTextServices: a text services object over @host, aggregated by
 * @outer when there is one.  The host is kept without AddRef, as on Windows
 * (XAML relies on that), until ShutdownTextServices or the last Release */
__declspec(dllexport) HRESULT WINAPI CreateTextServices(IUnknown *outer, ITextHost *host, IUnknown **out)
{
    TS *t;
    if (!out) return E_INVALIDARG;
    *out = 0;
    if (!(t = alloc(sizeof(TS)))) return E_OUTOFMEMORY;
    t->inner.lpVtbl = (IUnknownVtbl *)&in_vtbl;
    t->iface.lpVtbl = &ts_vtbl;
    t->ref = 1;
    t->outer = outer ? outer : &t->inner;
    t->host = host;
    t->maxlen = DEFAULT_MAX;
    t->pwch = L'*';
    t->undolimit = UNDO_MAX;
    t->targetx = -1;
    t->textmode = TM_RICHTEXT;
    t->insfmt = -1;
    t->nfmts = 1;
    t->accels = CFE_BOLD | CFE_ITALIC | CFE_UNDERLINE;
    reserve(t, 0);
    tom_init(t);
    refresh_bits(t);
    refresh_format(t);
    para_refresh(t);
    *out = &t->inner;
    return S_OK;
}

/* ShutdownTextServices: the host is going away; no more calls to it */
__declspec(dllexport) HRESULT WINAPI ShutdownTextServices(IUnknown *services)
{
    IUnknown *in = 0;
    static const IID iid_ts = NOVA_IID_ITextServices;
    ITextServices2 *ts = 0;
    if (!services) return E_INVALIDARG;
    if (services->lpVtbl->QueryInterface(services, &iid_ts, (void **)&ts) != S_OK || !ts) return E_INVALIDARG;
    if (ts->lpVtbl != &ts_vtbl) { ts->lpVtbl->Release(ts); return E_INVALIDARG; }
    FROM_IFACE(ts)->host = 0;
    FROM_IFACE(ts)->fontinfo = 0;                 /* (the host's) */
    ts->lpVtbl->Release(ts);
    (void)in;
    return S_OK;
}
