/*
 * tomfmt.c — the Text Object Model's character and paragraph formatting
 * objects (ITextFont2 and ITextPara2, which a range's GetFont/GetFont2 and
 * GetPara/GetPara2 give).  A range's font is live, as Windows' is: its
 * bold, italic, underline, strikethrough and colour are those of the
 * range's characters now (tomUndefined where they differ), and setting one
 * formats them (runs.c; the whole text when it is plain).  Its name, size
 * and weight are read; GetDuplicate gives a font of its own, whose values
 * SetFont or SetDuplicate apply to a range.  XAML's TextBox also asks a
 * caret's empty paragraph for its direction (ITextPara2's GetEffects,
 * PFE_RTLPARA) and sets it, and keeps per-character cookies in the font
 * (GetCookie, SetCookie) while it composes input.  The paragraph is always
 * left to right; the cookie is kept per object.  A range's paragraph is
 * live too: its alignment is that of the paragraphs the range touches
 * (tomUndefined where they differ, runs.c), and setting it aligns them;
 * GetDuplicate, SetDuplicate (ITextRange::SetPara) and IsEqual work on the
 * alignment (XAML text input, part 7), the indents (first line, left,
 * right: part 8), the spacing (part 10), the tab stops (part 12) and the
 * list's type, start and tab (part 15).  The other properties
 * answer E_NOTIMPL, each method by its own number of arguments (the
 * interfaces are stdcall in 32-bit code, so a method pops what it is
 * given).  Written from the Text Object Model documentation.
 */
#include "tsint.h"

typedef struct FMT {
    const void *const *lpVtbl;
    LONG ref;
    BOOL font;                                    /* ITextFont2, else ITextPara2 */
    LONG cookie;
    ITextRange2 *range;                           /* a live font's or paragraph's range, or null: a duplicate */
    CHARFORMAT2W cf;                              /* a duplicate font's values (dwMask: those defined) */
    LONG align;                                   /* a duplicate paragraph's alignment (PFA_, 0: undefined) */
    LONG ind[NPARA];                              /* a duplicate paragraph's indents and spacing (IND_) */
    DWORD indset;                                 /* those defined (IND_ bits) */
    TABS tabs;                                    /* a duplicate paragraph's tab stops (set: defined) */
    LISTFMT list;                                 /* a duplicate paragraph's list (part 15) */
    DWORD listset;                                /* what of it is defined (LIST_ bits) */
} FMT;

#define tomFalse_      0
#define tomSingle_     1
#define tomAutoColor_  (-9999997)
#define CO_E_RELEASED_ ((HRESULT)0x800401ffL)

static const IID iid_unknown_ = {0x00000000, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
static const IID iid_dispatch_ = NOVA_IID_IDispatch;
static const IID iid_font = {0x8cc497c3, 0xa1df, 0x11ce, {0x80, 0x98, 0x00, 0xaa, 0x00, 0x47, 0xbe, 0x5d}};
static const IID iid_para = {0x8cc497c4, 0xa1df, 0x11ce, {0x80, 0x98, 0x00, 0xaa, 0x00, 0x47, 0xbe, 0x5d}};
static const IID iid_font2 = {0xc241f5e3, 0x7206, 0x11d8, {0xa2, 0xc7, 0x00, 0xa0, 0xd1, 0xd6, 0xc6, 0xb3}};
static const IID iid_para2 = {0xc241f5e4, 0x7206, 0x11d8, {0xa2, 0xc7, 0x00, 0xa0, 0xd1, 0xd6, 0xc6, 0xb3}};

static HRESULT STDMETHODCALLTYPE f_qi(FMT *f, REFIID iid, void **out)
{
    BOOL font = f->font;
    if (!out) return E_POINTER;
    *out = 0;
    if (IsEqualGUID(iid, &iid_unknown_) || IsEqualGUID(iid, &iid_dispatch_) ||
        (font && (IsEqualGUID(iid, &iid_font) || IsEqualGUID(iid, &iid_font2))) ||
        (!font && (IsEqualGUID(iid, &iid_para) || IsEqualGUID(iid, &iid_para2)))) {
        *out = f;
        InterlockedIncrement(&f->ref);
        return S_OK;
    }
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE f_addref(FMT *f) { return (ULONG)InterlockedIncrement(&f->ref); }
static ULONG STDMETHODCALLTYPE f_release(FMT *f)
{
    LONG n = InterlockedDecrement(&f->ref);
    if (!n) {
        if (f->range) f->range->lpVtbl->Release(f->range);
        release(f);
    }
    return (ULONG)n;
}

/* IDispatch: no type information */
static HRESULT STDMETHODCALLTYPE f_tcount(FMT *f, UINT *n) { (void)f; if (n) *n = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE f_tinfo(FMT *f, UINT i, LCID l, void **o) { (void)f; (void)i; (void)l; if (o) *o = 0; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE f_ids(FMT *f, REFIID i, LPOLESTR *n, UINT c, LCID l, LONG *d)
{ (void)f; (void)i; (void)n; (void)c; (void)l; (void)d; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE f_invoke(FMT *f, LONG id, REFIID i, LCID l, WORD w, void *p, VARIANT *v, void *e, UINT *a)
{ (void)f; (void)id; (void)i; (void)l; (void)w; (void)p; (void)v; (void)e; (void)a; return E_NOTIMPL; }

/* the properties not kept, by their number of arguments */
static HRESULT STDMETHODCALLTYPE n0(FMT *f) { (void)f; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE n1(FMT *f, void *a) { (void)f; (void)a; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE n2(FMT *f, void *a, void *b) { (void)f; (void)a; (void)b; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE n3(FMT *f, void *a, void *b, void *c) { (void)f; (void)a; (void)b; (void)c; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE n4(FMT *f, void *a, void *b, void *c, void *d) { (void)f; (void)a; (void)b; (void)c; (void)d; return E_NOTIMPL; }

/* ITextPara2's effects: left to right (PFE_RTLPARA clear), which may be set
 * so but not changed */
#define PFE_RTLPARA_ 1
static HRESULT STDMETHODCALLTYPE p_geteffects(FMT *f, LONG *value, LONG *mask)
{
    (void)f;
    if (value) *value = 0;
    if (mask) *mask = PFE_RTLPARA_;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_seteffects(FMT *f, LONG value, LONG mask)
{
    (void)f;
    return (value & mask & PFE_RTLPARA_) ? E_NOTIMPL : S_OK;
}

/* ---- the character properties ------------------------------------------ */
static BOOL ours(const FMT *p) { return p && p->lpVtbl[0] == (const void *)f_qi && p->font; }

/* a live font's range: its text services and its two ends */
static TS *range_of(FMT *f, LONG *a, LONG *b)
{
    TS *t = tom_range_ts(f->range);
    *a = *b = 0;
    if (!t) return 0;
    f->range->lpVtbl->GetStart(f->range, a);
    f->range->lpVtbl->GetEnd(f->range, b);
    return t;
}

/* the font's values now: dwMask says which are defined */
static HRESULT values(FMT *f, CHARFORMAT2W *cf)
{
    LONG a, b;
    TS *t;
    if (!f->range) { *cf = f->cf; return S_OK; }
    if (!(t = range_of(f, &a, &b))) return CO_E_RELEASED_;
    fmt_query(t, a, b, cf);
    return S_OK;
}

/* sets @cf's properties (its dwMask's: the effects, the colour, the size
 * and the face) */
static HRESULT put_cf(FMT *f, const CHARFORMATW *cf)
{
    LONG a, b;
    TS *t;
    DWORD mask = CF_MASK(cf);
    if (!f->range) {
        f->cf.cf.dwMask |= mask;
        f->cf.cf.dwEffects = (f->cf.cf.dwEffects & ~mask) | (cf->dwEffects & mask);
        if (mask & CFM_COLOR) f->cf.cf.crTextColor = cf->crTextColor;
        if (mask & CFM_BACKCOLOR) f->cf.crBackColor = ((const CHARFORMAT2W *)cf)->crBackColor;
        if (mask & CFM_SIZE) f->cf.cf.yHeight = cf->yHeight;
        if (mask & CFM_OFFSET) f->cf.cf.yOffset = cf->yOffset;
        if (mask & CFM_SPACING) f->cf.sSpacing = ((const CHARFORMAT2W *)cf)->sSpacing;
        if (mask & CFM_FACE) memcpy(f->cf.cf.szFaceName, cf->szFaceName, sizeof(cf->szFaceName));
        return S_OK;
    }
    if (!(t = range_of(f, &a, &b))) return CO_E_RELEASED_;
    if (t->bits & TXTBIT_READONLY) return E_ACCESSDENIED;
    return fmt_apply_cf(t, a, b, cf) ? S_OK : E_INVALIDARG;
}

/* sets @mask's properties to @effects and @color (the text's, or with
 * CFM_BACKCOLOR the highlight's) */
static HRESULT put(FMT *f, DWORD mask, DWORD effects, COLORREF color)
{
    CHARFORMAT2W cf;
    memset(&cf, 0, sizeof(cf));
    cf.cf.cbSize = sizeof(cf);
    cf.cf.dwMask = mask & ~(CFM_SIZE | CFM_FACE);
    cf.cf.dwEffects = effects;
    cf.cf.crTextColor = color;
    cf.crBackColor = color;
    return put_cf(f, &cf.cf);
}

/* an on-or-off property (bold, italic, strikethrough, underline) */
static HRESULT get_effect(FMT *f, DWORD e, LONG on, LONG *value)
{
    CHARFORMAT2W cf;
    HRESULT hr;
    if (!value) return E_INVALIDARG;
    if (FAILED(hr = values(f, &cf))) return hr;
    *value = !(cf.cf.dwMask & e) ? tomUndefined : (cf.cf.dwEffects & e) ? on : tomFalse_;
    return S_OK;
}
static HRESULT set_effect(FMT *f, DWORD e, LONG value)
{
    if (value == tomUndefined) return S_OK;
    if (value == tomToggle) {
        CHARFORMAT2W cf;
        HRESULT hr;
        if (FAILED(hr = values(f, &cf))) return hr;
        return put(f, e, ((cf.cf.dwMask & e) && (cf.cf.dwEffects & e)) ? 0 : e, 0);
    }
    return put(f, e, value ? e : 0, 0);
}
static HRESULT STDMETHODCALLTYPE fo_getbold(FMT *f, LONG *v) { return get_effect(f, CFE_BOLD, tomTrue, v); }
static HRESULT STDMETHODCALLTYPE fo_setbold(FMT *f, LONG v) { return set_effect(f, CFE_BOLD, v); }
static HRESULT STDMETHODCALLTYPE fo_getitalic(FMT *f, LONG *v) { return get_effect(f, CFE_ITALIC, tomTrue, v); }
static HRESULT STDMETHODCALLTYPE fo_setitalic(FMT *f, LONG v) { return set_effect(f, CFE_ITALIC, v); }
static HRESULT STDMETHODCALLTYPE fo_getstrike(FMT *f, LONG *v) { return get_effect(f, CFE_STRIKEOUT, tomTrue, v); }
static HRESULT STDMETHODCALLTYPE fo_setstrike(FMT *f, LONG v) { return set_effect(f, CFE_STRIKEOUT, v); }
/* (part 16: superscript and subscript, one turning the other off) */
static HRESULT set_script(FMT *f, DWORD e, LONG value)
{
    if (value == tomUndefined) return S_OK;
    if (value == tomToggle) {
        CHARFORMAT2W cf;
        HRESULT hr;
        if (FAILED(hr = values(f, &cf))) return hr;
        value = !((cf.cf.dwMask & e) && (cf.cf.dwEffects & e));
    }
    return value ? put(f, CFM_SUBSCRIPT, e, 0) : put(f, e, 0, 0);
}
static HRESULT STDMETHODCALLTYPE fo_getsub(FMT *f, LONG *v) { return get_effect(f, CFE_SUBSCRIPT, tomTrue, v); }
static HRESULT STDMETHODCALLTYPE fo_setsub(FMT *f, LONG v) { return set_script(f, CFE_SUBSCRIPT, v); }
static HRESULT STDMETHODCALLTYPE fo_getsuper(FMT *f, LONG *v) { return get_effect(f, CFE_SUPERSCRIPT, tomTrue, v); }
static HRESULT STDMETHODCALLTYPE fo_setsuper(FMT *f, LONG v) { return set_script(f, CFE_SUPERSCRIPT, v); }
/* (part 17: all caps and small caps, the letters shown as capitals) */
static HRESULT STDMETHODCALLTYPE fo_getallcaps(FMT *f, LONG *v) { return get_effect(f, CFE_ALLCAPS, tomTrue, v); }
static HRESULT STDMETHODCALLTYPE fo_setallcaps(FMT *f, LONG v) { return set_effect(f, CFE_ALLCAPS, v); }
static HRESULT STDMETHODCALLTYPE fo_getsmallcaps(FMT *f, LONG *v) { return get_effect(f, CFE_SMALLCAPS, tomTrue, v); }
static HRESULT STDMETHODCALLTYPE fo_setsmallcaps(FMT *f, LONG v) { return set_effect(f, CFE_SMALLCAPS, v); }
/* (part 19: hidden text) */
static HRESULT STDMETHODCALLTYPE fo_gethidden(FMT *f, LONG *v) { return get_effect(f, CFE_HIDDEN, tomTrue, v); }
static HRESULT STDMETHODCALLTYPE fo_sethidden(FMT *f, LONG v) { return set_effect(f, CFE_HIDDEN, v); }
static HRESULT STDMETHODCALLTYPE fo_getprotected(FMT *f, LONG *v) { return get_effect(f, CFE_PROTECTED_, tomTrue, v); }
static HRESULT STDMETHODCALLTYPE fo_setprotected(FMT *f, LONG v) { return set_effect(f, CFE_PROTECTED_, v); }
/* (underline: tomSingle when on; any underline type sets the one kind drawn) */
static HRESULT STDMETHODCALLTYPE fo_getunderline(FMT *f, LONG *v) { return get_effect(f, CFE_UNDERLINE, tomSingle_, v); }
static HRESULT STDMETHODCALLTYPE fo_setunderline(FMT *f, LONG v) { return set_effect(f, CFE_UNDERLINE, v); }

static HRESULT STDMETHODCALLTYPE fo_getforecolor(FMT *f, LONG *v)
{
    CHARFORMAT2W cf;
    HRESULT hr;
    if (!v) return E_INVALIDARG;
    if (FAILED(hr = values(f, &cf))) return hr;
    *v = !(cf.cf.dwMask & CFM_COLOR) ? tomUndefined : (cf.cf.dwEffects & CFE_AUTOCOLOR) ? tomAutoColor_ : (LONG)cf.cf.crTextColor;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fo_setforecolor(FMT *f, LONG v)
{
    if (v == tomUndefined) return S_OK;
    if (v == tomAutoColor_) return put(f, CFM_COLOR, CFE_AUTOCOLOR, 0);
    return put(f, CFM_COLOR, 0, (COLORREF)v & 0xffffff);
}

/* the highlight, the colour behind the text (XAML text input, part 11):
 * tomAutoColor when it has none */
static HRESULT STDMETHODCALLTYPE fo_getbackcolor(FMT *f, LONG *v)
{
    CHARFORMAT2W cf;
    HRESULT hr;
    if (!v) return E_INVALIDARG;
    if (FAILED(hr = values(f, &cf))) return hr;
    *v = !(cf.cf.dwMask & CFM_BACKCOLOR) ? tomUndefined : (cf.cf.dwEffects & CFE_AUTOBACKCOLOR) ? tomAutoColor_ : (LONG)cf.crBackColor;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fo_setbackcolor(FMT *f, LONG v)
{
    if (v == tomUndefined) return S_OK;
    if (v == tomAutoColor_) return put(f, CFM_BACKCOLOR, CFE_AUTOBACKCOLOR, 0);
    return put(f, CFM_BACKCOLOR, 0, (COLORREF)v & 0xffffff);
}

/* the name and the size (XAML text input, part 9: each character's own,
 * an empty name and tomUndefined when the range's differ); the weight is
 * bold's */
static HRESULT STDMETHODCALLTYPE fo_getname(FMT *f, BSTR *v)
{
    CHARFORMAT2W cf;
    HRESULT hr;
    if (!v) return E_INVALIDARG;
    *v = 0;
    if (FAILED(hr = values(f, &cf))) return hr;
    cf.cf.szFaceName[31] = 0;
    *v = SysAllocString((cf.cf.dwMask & CFM_FACE) ? cf.cf.szFaceName : L"");
    return *v ? S_OK : E_OUTOFMEMORY;
}
static HRESULT STDMETHODCALLTYPE fo_setname(FMT *f, BSTR v)
{
    CHARFORMATW cf;
    UINT i;
    if (!v || !v[0]) return E_INVALIDARG;
    memset(&cf, 0, sizeof(cf));
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_FACE;
    for (i = 0; i < 31 && v[i]; i++) cf.szFaceName[i] = v[i];
    return put_cf(f, &cf);
}
static HRESULT STDMETHODCALLTYPE fo_getsize(FMT *f, float *v)
{
    CHARFORMAT2W cf;
    HRESULT hr;
    if (!v) return E_INVALIDARG;
    if (FAILED(hr = values(f, &cf))) return hr;
    *v = (cf.cf.dwMask & CFM_SIZE) ? cf.cf.yHeight / 20.0f : (float)tomUndefined;   /* (twips: points) */
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fo_setsize(FMT *f, float v)
{
    CHARFORMATW cf;
    if (v == (float)tomUndefined) return S_OK;
    if (!(v > 0) || v > 1638.0f) return E_INVALIDARG;   /* (Rich Edit's largest: 1638 points) */
    memset(&cf, 0, sizeof(cf));
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_SIZE;
    cf.yHeight = (LONG)(v * 20.0f + 0.5f);
    return put_cf(f, &cf);
}
/* (part 18: the position above the baseline and the spacing after each
 * character, in points: CHARFORMAT's yOffset and CHARFORMAT2's sSpacing,
 * twips) */
static HRESULT get_points(FMT *f, DWORD mask, float *v)
{
    CHARFORMAT2W cf;
    HRESULT hr;
    if (!v) return E_INVALIDARG;
    if (FAILED(hr = values(f, &cf))) return hr;
    *v = !(cf.cf.dwMask & mask) ? (float)tomUndefined : (mask == CFM_OFFSET ? cf.cf.yOffset : cf.sSpacing) / 20.0f;
    return S_OK;
}
static HRESULT set_points(FMT *f, DWORD mask, float v)
{
    CHARFORMAT2W cf;
    LONG tw;
    if (v == (float)tomUndefined) return S_OK;
    if (!(v >= -1638.0f && v <= 1638.0f)) return E_INVALIDARG;
    tw = (LONG)(v * 20.0f + (v < 0 ? -0.5f : 0.5f));
    memset(&cf, 0, sizeof(cf));
    cf.cf.cbSize = sizeof(cf);
    cf.cf.dwMask = mask;
    if (mask == CFM_OFFSET) cf.cf.yOffset = tw;
    else cf.sSpacing = (SHORT)tw;
    return put_cf(f, &cf.cf);
}
static HRESULT STDMETHODCALLTYPE fo_getposition(FMT *f, float *v) { return get_points(f, CFM_OFFSET, v); }
static HRESULT STDMETHODCALLTYPE fo_setposition(FMT *f, float v) { return set_points(f, CFM_OFFSET, v); }
static HRESULT STDMETHODCALLTYPE fo_getspacing(FMT *f, float *v) { return get_points(f, CFM_SPACING, v); }
static HRESULT STDMETHODCALLTYPE fo_setspacing(FMT *f, float v) { return set_points(f, CFM_SPACING, v); }
static HRESULT STDMETHODCALLTYPE fo_getweight(FMT *f, LONG *v)
{
    CHARFORMAT2W cf;
    HRESULT hr;
    if (!v) return E_INVALIDARG;
    if (FAILED(hr = values(f, &cf))) return hr;
    *v = !(cf.cf.dwMask & CFM_BOLD) ? tomUndefined : (cf.cf.dwEffects & CFE_BOLD) ? FW_BOLD : FW_NORMAL;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fo_setweight(FMT *f, LONG v)
{
    if (v == tomUndefined) return S_OK;
    return put(f, CFE_BOLD, v >= 600 ? CFE_BOLD : 0, 0);
}

/* a font of its own with this one's values now */
static HRESULT STDMETHODCALLTYPE fo_getdup(FMT *f, void **out)
{
    FMT *d;
    HRESULT hr;
    if (!out) return E_INVALIDARG;
    *out = 0;
    if (FAILED(hr = tom_format(TRUE, 0, (void **)&d))) return hr;
    if (FAILED(hr = values(f, &d->cf))) { f_release(d); return hr; }
    d->cookie = f->cookie;
    *out = d;
    return S_OK;
}
/* this font takes @from's defined values (one of ours) */
static HRESULT STDMETHODCALLTYPE fo_setdup(FMT *f, FMT *from)
{
    CHARFORMAT2W cf;
    HRESULT hr;
    if (!from || !ours(from)) return E_INVALIDARG;
    if (FAILED(hr = values(from, &cf))) return hr;
    cf.cf.dwMask &= FMT_MASK;
    return put_cf(f, &cf.cf);
}
static HRESULT STDMETHODCALLTYPE fo_canchange(FMT *f, LONG *v)
{
    LONG a, b;
    TS *t = f->range ? range_of(f, &a, &b) : 0;
    if (v) *v = (t && (t->bits & TXTBIT_READONLY)) ? tomFalse_ : tomTrue;
    return (t && (t->bits & TXTBIT_READONLY)) ? S_FALSE : S_OK;
}
static BOOL same_name(const WCHAR *a, const WCHAR *b)
{
    int i;
    for (i = 0; i < 32 && a[i] == b[i]; i++) if (!a[i]) return TRUE;
    return i == 32;
}
static HRESULT STDMETHODCALLTYPE fo_isequal(FMT *f, FMT *other, LONG *v)
{
    CHARFORMAT2W x, y;
    BOOL same;
    if (v) *v = tomFalse_;
    if (!other || !ours(other)) return S_FALSE;
    if (FAILED(values(f, &x)) || FAILED(values(other, &y))) return S_FALSE;
    same = (x.cf.dwMask & FMT_MASK) == (y.cf.dwMask & FMT_MASK)
        && !((x.cf.dwEffects ^ y.cf.dwEffects) & x.cf.dwMask & (FMT_FX | CFE_AUTOCOLOR | CFE_AUTOBACKCOLOR))
        && (!(x.cf.dwMask & CFM_COLOR) || (x.cf.dwEffects & CFE_AUTOCOLOR) || x.cf.crTextColor == y.cf.crTextColor)
        && (!(x.cf.dwMask & CFM_BACKCOLOR) || (x.cf.dwEffects & CFE_AUTOBACKCOLOR) || x.crBackColor == y.crBackColor)
        && (!(x.cf.dwMask & CFM_SIZE) || x.cf.yHeight == y.cf.yHeight)
        && (!(x.cf.dwMask & CFM_OFFSET) || x.cf.yOffset == y.cf.yOffset)
        && (!(x.cf.dwMask & CFM_SPACING) || x.sSpacing == y.sSpacing)
        && (!(x.cf.dwMask & CFM_FACE) || same_name(x.cf.szFaceName, y.cf.szFaceName));
    if (v) *v = same ? tomTrue : tomFalse_;
    return same ? S_OK : S_FALSE;
}

HRESULT tom_set_font(ITextRange2 *range, void *font)
{
    FMT *live;
    HRESULT hr;
    if (!font || !ours(font)) return E_INVALIDARG;
    if (FAILED(hr = tom_format(TRUE, range, (void **)&live))) return hr;
    hr = fo_setdup(live, font);
    f_release(live);
    return hr;
}

/* ITextFont2's cookie */
static HRESULT STDMETHODCALLTYPE c_get(FMT *f, LONG *v) { if (!v) return E_INVALIDARG; *v = f->cookie; return S_OK; }
static HRESULT STDMETHODCALLTYPE c_set(FMT *f, LONG v) { f->cookie = v; return S_OK; }

/* ---- the paragraph properties: the alignment -------------------------- */
static BOOL ours_para(const FMT *p) { return p && p->lpVtbl[0] == (const void *)f_qi && !p->font; }

/* tomAlignLeft 0, Center 1, Right 2, Justify 3 from and to PFA_LEFT 1,
 * PFA_RIGHT 2, PFA_CENTER 3, PFA_JUSTIFY 4 */
static LONG tom_align(int pfa) { static const LONG m[] = { tomUndefined, 0, 2, 1, 3 }; return pfa >= 1 && pfa <= 4 ? m[pfa] : tomUndefined; }
static int pfa_align(LONG tom) { static const int m[] = { PFA_LEFT, PFA_CENTER, PFA_RIGHT, PFA_JUSTIFY }; return tom >= 0 && tom <= 3 ? m[tom] : 0; }
static LONG para_value(FMT *f)
{
    LONG a, b;
    TS *t;
    if (!f->range) return tom_align(f->align);
    if (!(t = range_of(f, &a, &b))) return tomUndefined;
    return tom_align(para_query(t, a, b));
}
static HRESULT para_put(FMT *f, LONG v)
{
    LONG a, b;
    TS *t;
    if (v == tomUndefined) return S_OK;
    if (v < 0 || v > 3) return E_INVALIDARG;
    if (!f->range) { f->align = pfa_align(v); return S_OK; }
    if (!(t = range_of(f, &a, &b))) return CO_E_RELEASED_;
    if (t->bits & TXTBIT_READONLY) return E_ACCESSDENIED;
    return para_apply(t, a, b, pfa_align(v)) ? S_OK : E_INVALIDARG;
}
static HRESULT STDMETHODCALLTYPE p_getalign(FMT *f, LONG *v)
{
    if (!v) return E_INVALIDARG;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    *v = para_value(f);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_setalign(FMT *f, LONG v) { return para_put(f, v); }
/* ---- the paragraph properties: the indents (XAML text input, part 8) ---
 * TOM's are in points: the left indent is the lines' after the first, the
 * first line's is from it, as PARAFORMAT's start indent and offset are the
 * other way round (start = left + first, offset = -first) */
static DWORD ind_value(FMT *f, LONG v[NPARA])
{
    LONG a, b;
    TS *t;
    if (!f->range) { memcpy(v, f->ind, sizeof(f->ind)); return f->indset; }
    if (!(t = range_of(f, &a, &b))) { memset(v, 0, NPARA * sizeof(LONG)); return 0; }
    return para_query_ind(t, a, b, v);
}
static HRESULT ind_put(FMT *f, DWORD set, const LONG v[NPARA])
{
    LONG a, b;
    TS *t;
    int i;
    if (!set) return S_OK;
    if (!f->range) {
        for (i = 0; i < NPARA; i++) if (set & (1u << i)) f->ind[i] = v[i];
        f->indset |= set;
        return S_OK;
    }
    if (!(t = range_of(f, &a, &b))) return CO_E_RELEASED_;
    if (t->bits & TXTBIT_READONLY) return E_ACCESSDENIED;
    return para_apply_ind(t, a, b, set, v) ? S_OK : E_INVALIDARG;
}
static float points(LONG twips) { return (float)twips / 20.0f; }
static LONG twips(float pt) { return (LONG)(pt * 20.0f + (pt < 0 ? -0.5f : 0.5f)); }
#define tomUndefinedF ((float)tomUndefined)
#define IS_(set, i) (((set) >> (i)) & 1)

static HRESULT STDMETHODCALLTYPE p_getfirst(FMT *f, float *v)
{
    LONG x[NPARA];
    DWORD set;
    if (!v) return E_INVALIDARG;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    set = ind_value(f, x);
    *v = IS_(set, IND_OFFSET) ? points(-x[IND_OFFSET]) : tomUndefinedF;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_getleft(FMT *f, float *v)
{
    LONG x[NPARA];
    DWORD set;
    if (!v) return E_INVALIDARG;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    set = ind_value(f, x);
    *v = IS_(set, IND_START) && IS_(set, IND_OFFSET) ? points(x[IND_START] + x[IND_OFFSET]) : tomUndefinedF;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_getright(FMT *f, float *v)
{
    LONG x[NPARA];
    DWORD set;
    if (!v) return E_INVALIDARG;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    set = ind_value(f, x);
    *v = IS_(set, IND_RIGHT) ? points(x[IND_RIGHT]) : tomUndefinedF;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_setright(FMT *f, float v)
{
    LONG x[NPARA] = { 0 };
    if (v == tomUndefinedF) return S_OK;
    x[IND_RIGHT] = twips(v);
    return ind_put(f, 1u << IND_RIGHT, x);
}
/* SetIndents(first, left, right): tomUndefined leaves one as it is */
static HRESULT STDMETHODCALLTYPE p_setindents(FMT *f, float first, float left, float right)
{
    LONG cur[NPARA], x[NPARA] = { 0 };
    DWORD set = 0, have;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    have = ind_value(f, cur);
    if (first != tomUndefinedF || left != tomUndefinedF) {
        LONG fi = first != tomUndefinedF ? twips(first) : (IS_(have, IND_OFFSET) ? -cur[IND_OFFSET] : 0);
        LONG le = left != tomUndefinedF ? twips(left)
                : (IS_(have, IND_START) && IS_(have, IND_OFFSET) ? cur[IND_START] + cur[IND_OFFSET] : 0);
        x[IND_START] = le + fi;
        x[IND_OFFSET] = -fi;
        set |= (1u << IND_START) | (1u << IND_OFFSET);
    }
    if (right != tomUndefinedF) { x[IND_RIGHT] = twips(right); set |= 1u << IND_RIGHT; }
    return ind_put(f, set, x);
}

/* ---- the paragraph properties: the spacing (XAML text input, part 10) ---
 * The space before and after in points; the line spacing's rule is
 * PARAFORMAT2's (tomLineSpaceSingle .. tomLineSpaceMultiple, and
 * tomLineSpacePercent as a multiple), its spacing in points (at least,
 * exactly) or lines (the rest) */
#define tomLineSpaceSingle_   0
#define tomLineSpace1pt5_     1
#define tomLineSpaceDouble_   2
#define tomLineSpaceAtLeast_  3
#define tomLineSpaceExactly_  4
#define tomLineSpaceMultiple_ 5
#define tomLineSpacePercent_  6
static HRESULT space_get(FMT *f, int i, float *v)
{
    LONG x[NPARA];
    DWORD set;
    if (!v) return E_INVALIDARG;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    set = ind_value(f, x);
    *v = IS_(set, i) ? points(x[i]) : tomUndefinedF;
    return S_OK;
}
static HRESULT space_put(FMT *f, int i, float v)
{
    LONG x[NPARA] = { 0 };
    if (v == tomUndefinedF) return S_OK;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    if (v < 0) return E_INVALIDARG;
    x[i] = twips(v);
    return ind_put(f, 1u << i, x);
}
static HRESULT STDMETHODCALLTYPE p_getbefore(FMT *f, float *v) { return space_get(f, IND_BEFORE, v); }
static HRESULT STDMETHODCALLTYPE p_setbefore(FMT *f, float v) { return space_put(f, IND_BEFORE, v); }
static HRESULT STDMETHODCALLTYPE p_getafter(FMT *f, float *v) { return space_get(f, IND_AFTER, v); }
static HRESULT STDMETHODCALLTYPE p_setafter(FMT *f, float v) { return space_put(f, IND_AFTER, v); }
static HRESULT STDMETHODCALLTYPE p_getrule(FMT *f, LONG *v)
{
    LONG x[NPARA];
    DWORD set;
    if (!v) return E_INVALIDARG;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    set = ind_value(f, x);
    *v = IS_(set, IND_RULE) && IS_(set, IND_LINE) ? x[IND_RULE] : tomUndefined;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_getspacing(FMT *f, float *v)
{
    LONG x[NPARA];
    DWORD set;
    if (!v) return E_INVALIDARG;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    set = ind_value(f, x);
    if (!IS_(set, IND_RULE) || !IS_(set, IND_LINE)) { *v = tomUndefinedF; return S_OK; }
    switch (x[IND_RULE]) {
    case tomLineSpace1pt5_: *v = 1.5f; break;
    case tomLineSpaceDouble_: *v = 2.0f; break;
    case tomLineSpaceAtLeast_: case tomLineSpaceExactly_: *v = points(x[IND_LINE]); break;
    case tomLineSpaceMultiple_: *v = (float)x[IND_LINE] / 20.0f; break;
    default: *v = 1.0f; break;
    }
    return S_OK;
}
/* SetLineSpacing(rule, spacing) */
static HRESULT STDMETHODCALLTYPE p_setlinespacing(FMT *f, LONG rule, float spacing)
{
    LONG x[NPARA] = { 0 };
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    if (rule < tomLineSpaceSingle_ || rule > tomLineSpacePercent_) return E_INVALIDARG;
    if (rule >= tomLineSpaceAtLeast_ && (spacing < 0 || spacing == tomUndefinedF)) return E_INVALIDARG;
    if (rule == tomLineSpacePercent_) { rule = tomLineSpaceMultiple_; spacing /= 100.0f; }
    x[IND_RULE] = rule;
    x[IND_LINE] = rule == tomLineSpaceMultiple_ ? (LONG)(spacing * 20.0f + 0.5f)
                : rule >= tomLineSpaceAtLeast_ ? twips(spacing) : 0;
    return ind_put(f, (1u << IND_RULE) | (1u << IND_LINE), x);
}

/* ---- the paragraph properties: the tab stops (XAML text input, part 12) -
 * In points, each with its alignment (tomAlignLeft .. tomAlignBar) and
 * leader (tomSpaces .. tomEquals), kept as Rich Edit keeps them in
 * rgxTabs' bits 24-27 and 28-31 (every stop lays out as a left one).  A
 * range's are undefined where its paragraphs' differ: GetTabCount gives
 * tomUndefined, and the rest work on its first paragraph's. */
#define tomTabBack_ (-3)
#define tomTabNext_ (-2)
#define tomTabHere_ (-1)
static BOOL tabs_value(FMT *f, TABS *out)
{
    LONG a, b;
    TS *t;
    if (!f->range) { *out = f->tabs; return f->tabs.set; }
    if (!(t = range_of(f, &a, &b))) { memset(out, 0, sizeof(*out)); return FALSE; }
    return para_query_tabs(t, a, b, out);
}
static HRESULT tabs_put(FMT *f, const TABS *v)
{
    LONG a, b;
    TS *t;
    if (!f->range) { f->tabs = *v; f->tabs.set = 1; return S_OK; }
    if (!(t = range_of(f, &a, &b))) return CO_E_RELEASED_;
    if (t->bits & TXTBIT_READONLY) return E_ACCESSDENIED;
    return para_apply_tabs(t, a, b, v) ? S_OK : E_INVALIDARG;
}
static HRESULT STDMETHODCALLTYPE p_gettabcount(FMT *f, LONG *v)
{
    TABS x;
    if (!v) return E_INVALIDARG;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    *v = tabs_value(f, &x) ? x.n : tomUndefined;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_addtab(FMT *f, float pos, LONG align, LONG leader)
{
    TABS x;
    LONG tw = twips(pos), v[MAX_TAB_STOPS + 1];
    int i;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    if (tw <= 0 || tw > 0x00ffffff || align < 0 || align > 4 || leader < 0 || leader > 5) return E_INVALIDARG;
    tabs_value(f, &x);
    for (i = 0; i < x.n; i++) if (TAB_POS(x.pos[i]) == tw) break;
    if (i == x.n && x.n >= MAX_TAB_STOPS) return E_INVALIDARG;   /* (no room for another) */
    memcpy(v, x.pos, x.n * sizeof(LONG));
    v[x.n] = tw | (align << 24) | (leader << 28);      /* (one at the same place: replaced) */
    tabs_from(&x, x.n + 1, v);
    return tabs_put(f, &x);
}
static HRESULT STDMETHODCALLTYPE p_cleartabs(FMT *f)
{
    TABS x;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    memset(&x, 0, sizeof(x));                     /* (none of its own: the default interval's) */
    return tabs_put(f, &x);
}
static HRESULT STDMETHODCALLTYPE p_deletetab(FMT *f, float pos)
{
    TABS x;
    LONG tw = twips(pos);
    int i;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    tabs_value(f, &x);
    for (i = 0; i < x.n && TAB_POS(x.pos[i]) != tw; i++) ;
    if (i == x.n) return S_OK;                    /* (none there) */
    memmove(x.pos + i, x.pos + i + 1, (x.n - i - 1) * sizeof(LONG));
    x.pos[--x.n] = 0;
    return tabs_put(f, &x);
}
/* GetTab(index, position, align, leader): by its index from 0, or the
 * one at (tomTabHere), after (tomTabNext) or before (tomTabBack) the
 * position given; S_FALSE where there is none */
static HRESULT STDMETHODCALLTYPE p_gettab(FMT *f, LONG idx, float *pos, LONG *align, LONG *leader)
{
    TABS x;
    LONG at, i = -1, k;
    if (!pos) return E_INVALIDARG;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    at = twips(*pos);
    tabs_value(f, &x);
    if (idx >= 0) i = idx < x.n ? idx : -1;
    else if (idx == tomTabHere_) { for (k = 0; k < x.n; k++) if (TAB_POS(x.pos[k]) == at) i = k; }
    else if (idx == tomTabNext_) { for (k = x.n - 1; k >= 0; k--) if (TAB_POS(x.pos[k]) > at) i = k; }
    else if (idx == tomTabBack_) { for (k = 0; k < x.n; k++) if (TAB_POS(x.pos[k]) < at) i = k; }
    else return E_INVALIDARG;
    if (i < 0) {
        *pos = 0;
        if (align) *align = 0;
        if (leader) *leader = 0;
        return S_FALSE;
    }
    *pos = points(TAB_POS(x.pos[i]));
    if (align) *align = (x.pos[i] >> 24) & 0xf;
    if (leader) *leader = (x.pos[i] >> 28) & 0xf;
    return S_OK;
}

/* ---- the paragraph properties: the list (XAML text input, part 15) -----
 * TOM's list type is PARAFORMAT's wNumbering (tomListBullet ..
 * tomListNumberAsUCRoman) with its wNumberingStyle 256 times over
 * (tomListParentheses, tomListPeriod, tomListPlain, tomListNoNumber), the
 * start its wNumberingStart and the tab its wNumberingTab, in points.  A
 * range's are tomUndefined where its paragraphs' differ. */
static DWORD list_value(FMT *f, LISTFMT *out)
{
    LONG a, b;
    TS *t;
    if (!f->range) { *out = f->list; return f->listset; }
    if (!(t = range_of(f, &a, &b))) { memset(out, 0, sizeof(*out)); return 0; }
    return para_query_list(t, a, b, out);
}
static HRESULT list_put(FMT *f, DWORD set, const LISTFMT *v)
{
    LONG a, b;
    TS *t;
    if (!set) return S_OK;
    if (!f->range) {
        if (set & LIST_TYPE) f->list.type = v->type;
        if (set & LIST_STYLE) f->list.style = v->style;
        if (set & LIST_START) f->list.start = v->start;
        if (set & LIST_TAB) f->list.tab = v->tab;
        f->listset |= set;
        return S_OK;
    }
    if (!(t = range_of(f, &a, &b))) return CO_E_RELEASED_;
    if (t->bits & TXTBIT_READONLY) return E_ACCESSDENIED;
    return para_apply_list(t, a, b, set, v) ? S_OK : E_INVALIDARG;
}
static HRESULT STDMETHODCALLTYPE p_getlisttype(FMT *f, LONG *v)
{
    LISTFMT x;
    DWORD same;
    if (!v) return E_INVALIDARG;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    same = list_value(f, &x);
    *v = (same & (LIST_TYPE | LIST_STYLE)) == (LIST_TYPE | LIST_STYLE) ? x.type | ((LONG)x.style << 8) : tomUndefined;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_setlisttype(FMT *f, LONG v)
{
    LISTFMT x;
    LONG type = v & 0xffff, style = (v >> 8) & 0xff00;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    if (type > PFN_UCROMAN || (style & ~0x8f00) || (style & 0x0f00) > PFNS_NONUMBER) return E_INVALIDARG;
    memset(&x, 0, sizeof(x));
    x.type = (BYTE)type;
    x.style = (WORD)style;
    return list_put(f, LIST_TYPE | LIST_STYLE, &x);
}
static HRESULT STDMETHODCALLTYPE p_getliststart(FMT *f, LONG *v)
{
    LISTFMT x;
    if (!v) return E_INVALIDARG;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    *v = (list_value(f, &x) & LIST_START) ? x.start : tomUndefined;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_setliststart(FMT *f, LONG v)
{
    LISTFMT x;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    if (v < 0 || v > 0xffff) return E_INVALIDARG;   /* (PARAFORMAT2's WORD) */
    memset(&x, 0, sizeof(x));
    x.start = v;
    return list_put(f, LIST_START, &x);
}
static HRESULT STDMETHODCALLTYPE p_getlisttab(FMT *f, float *v)
{
    LISTFMT x;
    if (!v) return E_INVALIDARG;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    *v = (list_value(f, &x) & LIST_TAB) ? points(x.tab) : tomUndefinedF;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_setlisttab(FMT *f, float v)
{
    LISTFMT x;
    LONG tw = twips(v);
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    if (tw < 0 || tw > 0xffff) return E_INVALIDARG;
    memset(&x, 0, sizeof(x));
    x.tab = tw;
    return list_put(f, LIST_TAB, &x);
}

static HRESULT STDMETHODCALLTYPE p_getdup(FMT *f, void **out)
{
    FMT *d;
    HRESULT hr;
    LONG v;
    if (!out) return E_INVALIDARG;
    *out = 0;
    if (f->range && !tom_range_ts(f->range)) return CO_E_RELEASED_;
    if (FAILED(hr = tom_format(FALSE, 0, (void **)&d))) return hr;
    v = para_value(f);
    d->align = pfa_align(v);
    d->indset = ind_value(f, d->ind);
    d->tabs.set = (BYTE)tabs_value(f, &d->tabs);
    d->listset = list_value(f, &d->list);
    *out = d;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_setdup(FMT *f, FMT *from)
{
    LONG x[NPARA];
    DWORD set;
    HRESULT hr;
    TABS tabs;
    LISTFMT list;
    DWORD lset;
    if (!from || !ours_para(from)) return E_INVALIDARG;
    set = ind_value(from, x);
    if (FAILED(hr = para_put(f, para_value(from)))) return hr;
    if (FAILED(hr = ind_put(f, set, x))) return hr;
    if (tabs_value(from, &tabs) && FAILED(hr = tabs_put(f, &tabs))) return hr;
    lset = list_value(from, &list);
    return list_put(f, lset, &list);
}
static HRESULT STDMETHODCALLTYPE p_isequal(FMT *f, FMT *other, LONG *v)
{
    LONG x[NPARA], y[NPARA];
    TABS tx, ty;
    LISTFMT lx, ly;
    DWORD ls;
    BOOL same = other && ours_para(other) && para_value(f) == para_value(other)
                && ind_value(f, x) == ind_value(other, y) && !memcmp(x, y, sizeof(x))
                && tabs_value(f, &tx) == tabs_value(other, &ty) && tx.n == ty.n
                && !memcmp(tx.pos, ty.pos, tx.n * sizeof(LONG))
                && (ls = list_value(f, &lx)) == list_value(other, &ly)
                && (!(ls & LIST_TYPE) || lx.type == ly.type) && (!(ls & LIST_STYLE) || lx.style == ly.style)
                && (!(ls & LIST_START) || lx.start == ly.start) && (!(ls & LIST_TAB) || lx.tab == ly.tab);
    if (v) *v = same ? tomTrue : tomFalse_;
    return same ? S_OK : S_FALSE;
}

HRESULT tom_set_para(ITextRange2 *range, void *para)
{
    FMT *live;
    HRESULT hr;
    if (!para || !ours_para(para)) return E_INVALIDARG;
    if (FAILED(hr = tom_format(FALSE, range, (void **)&live))) return hr;
    hr = p_setdup(live, para);
    f_release(live);
    return hr;
}

#define N1x2 n1, n1
#define N1x4 N1x2, N1x2
#define N1x8 N1x4, N1x4
#define N1x16 N1x8, N1x8

/* ITextPara: 48 methods (GetDuplicate .. GetTab), then ITextPara2's 16 */
static const void *const para_vtbl[] = {
    f_qi, f_addref, f_release, f_tcount, f_tinfo, f_ids, f_invoke,
    p_getdup, p_setdup, fo_canchange, p_isequal, n1,   /* GetDuplicate, SetDuplicate, CanChange, IsEqual, Reset */
    n1, n1, p_getalign, p_setalign,               /* Get/SetStyle, Get/SetAlignment */
    n1, n1, p_getfirst,                           /* Get/SetHyphenation, GetFirstLineIndent */
    N1x4, p_getleft,                              /* Get/SetKeepTogether, Get/SetKeepWithNext, GetLeftIndent */
    p_getspacing, p_getrule,                      /* GetLineSpacing, GetLineSpacingRule */
    n1, n1, n1, n1,                               /* Get/SetListAlignment, Get/SetListLevelIndex */
    p_getliststart, p_setliststart, p_getlisttab, p_setlisttab,   /* Get/SetListStart, Get/SetListTab */
    p_getlisttype, p_setlisttype, n1, n1, n1, n1, /* Get/SetListType, Get/SetNoLineNumber, Get/SetPageBreakBefore */
    p_getright, p_setright,                       /* Get/SetRightIndent */
    p_setindents, p_setlinespacing,               /* SetIndents, SetLineSpacing */
    p_getafter, p_setafter, p_getbefore, p_setbefore,   /* Get/SetSpaceAfter, Get/SetSpaceBefore */
    n1, n1, p_gettabcount,                        /* Get/SetWidowControl, GetTabCount */
    p_addtab, p_cleartabs, p_deletetab, p_gettab, /* AddTab, ClearAllTabs, DeleteTab, GetTab */
    /* ITextPara2 */
    N1x8, n1, n1, n1,                             /* GetBorders .. SetTrimPunctuationAtStart (11) */
    p_geteffects, n2, n2, p_seteffects, n2,       /* GetEffects, GetProperty, IsEqual2, SetEffects, SetProperty */
};

/* ITextFont: 55 methods (GetDuplicate .. SetWeight), then ITextFont2's 46 */
static const void *const font_vtbl[] = {
    f_qi, f_addref, f_release, f_tcount, f_tinfo, f_ids, f_invoke,
    fo_getdup, fo_setdup, fo_canchange, fo_isequal, n1,   /* GetDuplicate, SetDuplicate, CanChange, IsEqual, Reset */
    n1, n1, fo_getallcaps, fo_setallcaps, n1, n1, /* GetStyle, SetStyle, Get/SetAllCaps (part 17), Get/SetAnimation */
    fo_getbackcolor, fo_setbackcolor,             /* Get/SetBackColor */
    fo_getbold, fo_setbold, n1, n1,               /* Get/SetBold, Get/SetEmboss */
    fo_getforecolor, fo_setforecolor, fo_gethidden, fo_sethidden,   /* Get/SetForeColor, Get/SetHidden (part 19) */
    n1, n1, fo_getitalic, fo_setitalic,           /* Get/SetEngrave, Get/SetItalic */
    n1, n1, n1, n1,                               /* Get/SetKerning, Get/SetLanguageID */
    fo_getname, fo_setname, n1, n1,               /* Get/SetName, Get/SetOutline */
    fo_getposition, fo_setposition, fo_getprotected, fo_setprotected, n1, n1,   /* Get/SetPosition (part 18), Get/SetProtected, Get/SetShadow */
    fo_getsize, fo_setsize, fo_getsmallcaps, fo_setsmallcaps, fo_getspacing, fo_setspacing,   /* Get/SetSize, Get/SetSmallCaps (part 17), Get/SetSpacing (part 18) */
    fo_getstrike, fo_setstrike, fo_getsub, fo_setsub, fo_getsuper, fo_setsuper,   /* Get/SetStrikeThrough, Get/SetSubscript, Get/SetSuperscript */
    fo_getunderline, fo_setunderline, fo_getweight, fo_setweight,   /* Get/SetUnderline, Get/SetWeight */
    /* ITextFont2 */
    N1x8, n1, n1, n1, n1, n1,                     /* GetCount .. SetCompressionMode (13) */
    c_get, c_set,                                 /* GetCookie, SetCookie */
    N1x16, N1x4, n1, n1, n1,                      /* GetDoubleStrike .. SetUnderlinePositionMode (23) */
    n2, n2, n2, n3, n2, n2, n2, n2,               /* GetEffects .. SetProperty */
};

_Static_assert(sizeof(para_vtbl) / sizeof(para_vtbl[0]) == 7 + 48 + 16, "ITextPara2's methods");
_Static_assert(sizeof(font_vtbl) / sizeof(font_vtbl[0]) == 7 + 55 + 46, "ITextFont2's methods");

HRESULT tom_format(BOOL font, ITextRange2 *range, void **out)
{
    FMT *f;
    if (!out) return E_INVALIDARG;
    *out = 0;
    if (!(f = alloc(sizeof(FMT)))) return E_OUTOFMEMORY;
    f->lpVtbl = font ? font_vtbl : para_vtbl;
    f->ref = 1;
    f->font = font;
    f->cf.cf.cbSize = sizeof(f->cf);              /* (a CHARFORMAT2's: the highlight too) */
    if (range) {
        f->range = range;
        range->lpVtbl->AddRef(range);
    }
    *out = f;
    return S_OK;
}
