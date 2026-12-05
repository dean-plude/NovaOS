/*
 * runs.c — rich text's character formats: each character of a rich text
 * (TXTBIT_RICHTEXT, a XAML RichEditBox's) has a format, an index into a
 * small table of the formats in use (TS.fmts).  A format is what it sets
 * over the default character format (the host's, or EM_SETCHARFORMAT's
 * SCF_DEFAULT): bold, italic, underline, strikethrough, the text colour
 * and the highlight behind the text (a CHARFORMAT2's crBackColor: XAML
 * text input, part 11), so a change of the default shows through wherever a format does
 * not set that property.  Text put in takes the format of the text it
 * replaces, or of the character before it, or the one EM_SETCHARFORMAT
 * gave the caret (insfmt) until the caret moves, as Rich Edit's does.
 *
 * Plain text (a TextBox's) has one format, the default, and a change to
 * the selection's format changes it.  A rich text's characters can have a
 * face and a size of their own (XAML text input, part 9): each distinct
 * face, size, bold and italic is a font key (fmt_key; 0 the default's), a
 * font of GDI's or the host's DirectWrite face (dwtext.c), and a line is
 * as tall as its tallest font, its runs sharing one baseline (textserv.c's
 * layout).  Underline and strikethrough are bars drawn under and through
 * the text.  Written from the Rich Edit documentation (CHARFORMAT2,
 * EM_SETCHARFORMAT, EM_GETCHARFORMAT).
 */
#include "tsint.h"

/* ---- the table ---------------------------------------------------------- */
BOOL fmt_reserve(TS *t, LONG cap)
{
    BYTE *f = alloc(cap);
    if (!f) return FALSE;
    if (t->fmt) { memcpy(f, t->fmt, t->len); release(t->fmt); }
    t->fmt = f;
    return TRUE;
}

int fmt_at(TS *t, LONG cp)
{
    /* (plain text shows one format: the formats a rich text had are not
     * drawn once the host turns TXTBIT_RICHTEXT off) */
    return (RICH(t) && t->fmt && cp >= 0 && cp < t->len) ? t->fmt[cp] : 0;
}

/* the format whose settings are @f's: found, or added (0, the default,
 * when the table is full) */
static int intern(TS *t, const RUNFMT *f)
{
    int i;
    RUNFMT g;
    memset(&g, 0, sizeof(g));                     /* (padding and the face's tail: compared whole) */
    g.mask = f->mask & FMT_MASK;
    g.effects = f->effects & g.mask;
    g.color = f->color;
    g.back = f->back;
    g.align = f->align;
    g.ind.set = f->ind.set;
    memcpy(g.ind.v, f->ind.v, sizeof(g.ind.v));
    if (!(g.mask & CFM_COLOR) || (g.effects & CFE_AUTOCOLOR)) g.color = 0;
    if (!(g.mask & CFM_BACKCOLOR) || (g.effects & CFE_AUTOBACKCOLOR)) g.back = 0;
    if (g.mask & CFM_SIZE) g.size = f->size > 0 ? f->size : 1;
    if (g.mask & CFM_OFFSET) g.offset = f->offset;
    if (g.mask & CFM_SPACING) g.spacing = f->spacing;
    if (g.mask & CFM_FACE)
        for (i = 0; i < 31 && f->face[i]; i++) g.face[i] = f->face[i];
    for (i = 0; i < NPARA; i++) if (!(g.ind.set & (1 << i))) g.ind.v[i] = 0;
    if (f->tabs.set) {                            /* (the stops past n: zero, as compared whole) */
        g.tabs.set = 1;
        g.tabs.n = f->tabs.n <= MAX_TAB_STOPS ? f->tabs.n : MAX_TAB_STOPS;
        memcpy(g.tabs.pos, f->tabs.pos, g.tabs.n * sizeof(LONG));
    }
    if (f->list.set) g.list = f->list;            /* (LISTFMT has no padding) */
    if (!g.mask && !g.align && !g.ind.set && !g.tabs.set && !g.list.set) return 0;
    if (!t->nfmts) t->nfmts = 1;                  /* (fmts[0]: the default) */
    for (i = 1; i < t->nfmts; i++)
        if (!memcmp(&t->fmts[i], &g, sizeof(g))) return i;
    if (t->nfmts >= MAXFMT) return 0;
    t->fmts[t->nfmts] = g;
    t->keyof[t->nfmts] = 0;
    t->smallof[t->nfmts] = 0;
    return t->nfmts++;
}

/* format @idx with @cf's properties (its dwMask's) set */
static int merge_cf(TS *t, int idx, const CHARFORMATW *cf)
{
    RUNFMT f = t->fmts[idx];
    DWORD mask = CF_MASK(cf);
    if (!idx) memset(&f, 0, sizeof(f));
    f.mask |= mask;
    f.effects = (f.effects & ~mask) | (cf->dwEffects & mask);
    if ((f.effects & CFM_SUBSCRIPT) == CFM_SUBSCRIPT)   /* (one or the other: the one @cf turns on, superscript if both) */
        f.effects &= ~((cf->dwEffects & mask & CFE_SUPERSCRIPT) ? CFE_SUBSCRIPT : CFE_SUPERSCRIPT);
    if (mask & CFM_COLOR) f.color = cf->crTextColor;
    if (mask & CFM_BACKCOLOR) f.back = ((const CHARFORMAT2W *)cf)->crBackColor;
    if (mask & CFM_SIZE) f.size = cf->yHeight;
    if (mask & CFM_OFFSET) f.offset = cf->yOffset;
    if (mask & CFM_SPACING) f.spacing = ((const CHARFORMAT2W *)cf)->sSpacing;
    if (mask & CFM_FACE) { memset(f.face, 0, sizeof(f.face)); memcpy(f.face, cf->szFaceName, 31 * sizeof(WCHAR)); }
    return intern(t, &f);
}

int fmt_insertion(TS *t, LONG a, LONG b)
{
    if (!RICH(t)) return 0;
    if (t->insfmt >= 0 && a == selmin(t)) return t->insfmt;
    if (a < b) return fmt_at(t, a);
    if (a > 0) return fmt_at(t, a - 1);
    return fmt_at(t, b);
}

/* ---- a format's values -------------------------------------------------- */
static DWORD default_effects(TS *t)
{
    DWORD e = t->cf.cf.dwEffects & FMT_FX;
    if (t->cf.cf.cbSize >= sizeof(CHARFORMAT2W) && t->cf.wWeight >= 600) e |= CFE_BOLD;
    if ((t->cf.cf.dwEffects & CFE_AUTOCOLOR) || !(t->cf.cf.dwMask & CFM_COLOR)) e |= CFE_AUTOCOLOR;
    if ((t->cf.cf.dwEffects & CFE_AUTOBACKCOLOR) || !(t->cf.cf.dwMask & CFM_BACKCOLOR)) e |= CFE_AUTOBACKCOLOR;
    return e;
}

DWORD fmt_effects(TS *t, int idx)
{
    DWORD d = default_effects(t);
    const RUNFMT *f = &t->fmts[idx];
    if (!idx || idx >= t->nfmts) return d;
    return (d & ~f->mask) | (f->effects & f->mask);
}

COLORREF fmt_color(TS *t, int idx, COLORREF autocolor)
{
    const RUNFMT *f = &t->fmts[idx];
    if (idx && idx < t->nfmts && (f->mask & CFM_COLOR)) return (f->effects & CFE_AUTOCOLOR) ? autocolor : f->color;
    return (default_effects(t) & CFE_AUTOCOLOR) ? autocolor : t->cf.cf.crTextColor;
}

/* a format's highlight, the colour behind its characters: FALSE when it
 * has none (CFE_AUTOBACKCOLOR, the window's own background shows) */
BOOL fmt_back(TS *t, int idx, COLORREF *c)
{
    const RUNFMT *f = &t->fmts[idx];
    if (idx && idx < t->nfmts && (f->mask & CFM_BACKCOLOR)) {
        *c = f->back;
        return !(f->effects & CFE_AUTOBACKCOLOR);
    }
    *c = t->cf.crBackColor;
    return !(default_effects(t) & CFE_AUTOBACKCOLOR);
}

LONG fmt_size(TS *t, int idx)
{
    const RUNFMT *f = &t->fmts[idx];
    if (idx && idx < t->nfmts && (f->mask & CFM_SIZE)) return f->size;
    return t->cf.cf.yHeight;
}

/* (part 18) a format's offset above the baseline and room after each
 * character, in twips: its own, or the default's where it sets them */
LONG fmt_offset(TS *t, int idx)
{
    const RUNFMT *f = &t->fmts[idx];
    if (idx && idx < t->nfmts && (f->mask & CFM_OFFSET)) return f->offset;
    return (t->cf.cf.dwMask & CFM_OFFSET) ? t->cf.cf.yOffset : 0;
}
LONG fmt_spacing(TS *t, int idx)
{
    const RUNFMT *f = &t->fmts[idx];
    if (idx && idx < t->nfmts && (f->mask & CFM_SPACING)) return f->spacing;
    return (t->cf.cf.dwMask & CFM_SPACING) ? t->cf.sSpacing : 0;
}
static LONG twips_px(LONG v) { return v >= 0 ? (v + 7) / 15 : -((7 - v) / 15); }   /* (96 dpi, rounded) */
/* how far a format's baseline is above the line's, in pixels: a
 * superscript's or subscript's (part 16) and its offset (part 18) */
LONG fmt_lift(TS *t, int idx)
{
    return fmt_rise(t, fmt_key(t, idx)) + twips_px(fmt_offset(t, idx));
}
/* the room after each of a format's characters in pixels (part 18) */
LONG fmt_gap(TS *t, int idx) { return twips_px(fmt_spacing(t, idx)); }

const WCHAR *fmt_face(TS *t, int idx)
{
    const RUNFMT *f = &t->fmts[idx];
    if (idx && idx < t->nfmts && (f->mask & CFM_FACE) && f->face[0]) return f->face;
    return t->cf.cf.szFaceName;
}

static BOOL same_face(const WCHAR *a, const WCHAR *b)
{
    int i;
    for (i = 0; i < 32; i++) {
        WCHAR x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return FALSE;
        if (!x) return TRUE;
    }
    return TRUE;
}

/* the font key of @bi, @script, @size and @face: found, or added (0, the
 * default's, when the table is full) */
static int find_key(TS *t, BYTE bi, BYTE script, LONG size, const WCHAR *face)
{
    int k;
    if (!t->nfkeys) {                             /* (key 0: the default's) */
        DWORD d = fmt_effects(t, 0);
        memset(&t->fkeys[0], 0, sizeof(t->fkeys[0]));
        t->fkeys[0].bi = (BYTE)(((d & CFE_BOLD) ? 1 : 0) | ((d & CFE_ITALIC) ? 2 : 0));
        t->fkeys[0].size = t->cf.cf.yHeight;
        memcpy(t->fkeys[0].face, t->cf.cf.szFaceName, 31 * sizeof(WCHAR));
        t->nfkeys = 1;
    }
    for (k = 0; k < t->nfkeys; k++)
        if (t->fkeys[k].bi == bi && t->fkeys[k].script == script && t->fkeys[k].size == size && same_face(t->fkeys[k].face, face)) break;
    if (k == t->nfkeys) {
        if (k == MAXFONTS) k = 0;
        else {
            memset(&t->fkeys[k], 0, sizeof(t->fkeys[k]));
            t->fkeys[k].bi = bi;
            t->fkeys[k].script = script;
            t->fkeys[k].size = size;
            memcpy(t->fkeys[k].face, face, 31 * sizeof(WCHAR));
            t->nfkeys++;
        }
    }
    return k;
}

/* the font a format's characters are drawn in: its key in the fonts in use
 * (TS.fkeys), found or added; key 0 is the default format's own font (its
 * weight may be other than bold's), and a format with the default's
 * bold, italic, size and face has it.  When the table is full, the
 * default's. */
int fmt_key(TS *t, int idx)
{
    DWORD e;
    BYTE bi, script;
    LONG size;
    int k;
    if (idx < 0 || idx >= MAXFMT) idx = 0;
    if (t->keyof[idx]) return t->keyof[idx] - 1;
    e = fmt_effects(t, idx);
    bi = (BYTE)(((e & CFE_BOLD) ? 1 : 0) | ((e & CFE_ITALIC) ? 2 : 0));
    size = fmt_size(t, idx);
    script = (e & CFE_SUPERSCRIPT) ? 1 : (e & CFE_SUBSCRIPT) ? 2 : 0;
    if (script) size = size * 2 / 3 > 0 ? size * 2 / 3 : 1;   /* (part 16: two thirds the size) */
    k = find_key(t, bi, script, size, fmt_face(t, idx));
    t->keyof[idx] = (BYTE)(k + 1);
    return k;
}

/* the font key character @cp is drawn and measured in: its format's, or
 * (part 17) a small capital's, a lowercase letter of small caps shown as
 * a capital four fifths the size (all caps showing it full size) */
int char_key(TS *t, LONG cp)
{
    int idx = fmt_at(t, cp), k = fmt_key(t, idx);
    DWORD e;
    if (idx < 0 || idx >= MAXFMT || cp < 0 || cp >= t->len || (t->bits & TXTBIT_USEPASSWORD)) return k;
    e = fmt_effects(t, idx);
    if ((e & (CFE_SMALLCAPS | CFE_ALLCAPS)) != CFE_SMALLCAPS || !IsCharLowerW(t->text[cp])) return k;
    if (!t->smallof[idx]) {
        FONTKEY f = t->fkeys[k];
        LONG size = f.size * 4 / 5 > 0 ? f.size * 4 / 5 : 1;
        t->smallof[idx] = (BYTE)(find_key(t, f.bi, f.script, size, f.face) + 1);
    }
    return t->smallof[idx] - 1;
}

/* whether character @cp is hidden text (part 19: CFE_HIDDEN, rich text's
 * only): measured as nothing, not drawn, the caret going past it */
BOOL hidden(TS *t, LONG cp)
{
    return RICH(t) && cp >= 0 && cp < t->len && (fmt_effects(t, fmt_at(t, cp)) & CFE_HIDDEN);
}

/* character @i as shown: the password character, or (part 17) a capital
 * for a lowercase letter of all caps or small caps (the text itself keeps
 * its case, as Rich Edit's does) */
WCHAR shown(TS *t, LONG i)
{
    WCHAR c;
    if (t->bits & TXTBIT_USEPASSWORD) return t->pwch;
    c = t->text[i];
    if ((fmt_effects(t, fmt_at(t, i)) & (CFE_SMALLCAPS | CFE_ALLCAPS)) && IsCharLowerW(c)) CharUpperBuffW(&c, 1);
    return c;
}

/* a font key's height and ascent in pixels: the host's DirectWrite face's
 * (dwtext.c), or GDI's font's on @dc (or a screen one), measured once */
void fmt_metrics(TS *t, HDC dc, int key, LONG *h, LONG *asc)
{
    FONTKEY *k = &t->fkeys[key];
    if (key <= 0 || key >= t->nfkeys) { *h = t->lineh > 0 ? t->lineh : 16; *asc = t->lineh > 0 ? t->ascent : 12; return; }
    if (!k->h) {
        if (!dw_metrics(t, key, &k->h, &k->asc)) {
            TEXTMETRICW tm;
            HDC own = 0;
            HGDIOBJ old;
            if (!dc) dc = own = CreateCompatibleDC(0);
            old = SelectObject(dc, fmt_font(t, key));
            memset(&tm, 0, sizeof(tm));
            GetTextMetricsW(dc, &tm);
            SelectObject(dc, old);
            if (own) DeleteDC(own);
            k->h = tm.tmHeight > 0 ? tm.tmHeight : 16;
            k->asc = tm.tmAscent > 0 ? tm.tmAscent : 12;
        }
        if (k->h <= 0) k->h = 1;
    }
    *h = k->h;
    *asc = k->asc;
}

/* (part 16) how many pixels a font key's baseline is above the line's: a
 * superscript's half its ascent, so its top is about the text's beside
 * it; a subscript's a third of its ascent below; 0 for other text */
LONG fmt_rise(TS *t, int key)
{
    LONG h, asc;
    if (key <= 0 || key >= t->nfkeys || !t->fkeys[key].script) return 0;
    fmt_metrics(t, 0, key, &h, &asc);
    return t->fkeys[key].script == 1 ? (asc + 1) / 2 : -((asc + 2) / 3);
}

/* ---- changing and reading formats --------------------------------------- */
BOOL fmt_apply(TS *t, LONG a, LONG b, DWORD mask, DWORD effects, COLORREF color)
{
    CHARFORMATW cf;
    memset(&cf, 0, sizeof(cf));
    cf.cbSize = sizeof(cf);
    cf.dwMask = mask & ~(CFM_SIZE | CFM_FACE);
    cf.dwEffects = effects;
    cf.crTextColor = color;
    return fmt_apply_cf(t, a, b, &cf);
}

BOOL fmt_apply_cf(TS *t, LONG a, LONG b, const CHARFORMATW *cf)
{
    LONG i;
    int from = -1, to = 0;
    DWORD mask = CF_MASK(cf);
    if (!mask) return TRUE;
    if ((mask & CFM_SIZE) && cf->yHeight <= 0) return FALSE;
    if (a > b) { LONG x = a; a = b; b = x; }
    if (a < 0) a = 0;
    if (b > t->len) b = t->len;
    if (!RICH(t)) {                               /* (plain text: the one format, the default) */
        CHARFORMAT2W d;
        memset(&d, 0, sizeof(d));
        memcpy(&d, cf, cf->cbSize >= sizeof(CHARFORMAT2W) ? sizeof(CHARFORMAT2W) : sizeof(CHARFORMATW));
        d.cf.cbSize = sizeof(d);
        d.cf.dwMask = mask;
        set_default_format(t, &d.cf);
        return TRUE;
    }
    if (a == b) {                                 /* (the caret's: what typing there takes) */
        t->insfmt = merge_cf(t, fmt_insertion(t, a, b), cf);
        return TRUE;
    }
    if (!t->fmt) return FALSE;
    t->typing = FALSE;
    save_undo(t);
    for (i = a; i < b; i++) {
        if (t->fmt[i] != from) { from = t->fmt[i]; to = merge_cf(t, from, cf); }
        t->fmt[i] = (BYTE)to;
    }
    t->dirty = TRUE;
    t->modified = TRUE;
    redraw(t);
    return TRUE;
}

void fmt_query(TS *t, LONG a, LONG b, CHARFORMAT2W *out)
{
    DWORD e, same = FMT_MASK;
    COLORREF c, back;
    BOOL hl;
    LONG i;
    int first;
    if (a > b) { LONG x = a; a = b; b = x; }
    if (a < 0) a = 0;
    if (b > t->len) b = t->len;
    memcpy(out, &t->cf, sizeof(*out));
    out->cf.cbSize = sizeof(*out);
    first = (a == b || !RICH(t)) ? fmt_insertion(t, a, b) : fmt_at(t, a);
    e = fmt_effects(t, first);
    c = fmt_color(t, first, 0);
    hl = fmt_back(t, first, &back);
    same |= CFM_SIZE | CFM_FACE;
    if (RICH(t)) {
        int prev = first;
        for (i = a + 1; i < b && same; i++) {
            int k = fmt_at(t, i);
            DWORD ek;
            if (k == prev) continue;
            prev = k;
            ek = fmt_effects(t, k);
            same &= ~((e ^ ek) & FMT_FX);
            if ((e ^ ek) & CFM_SUBSCRIPT) same &= ~CFM_SUBSCRIPT;   /* (superscript and subscript: undefined together) */
            if (((e ^ ek) & CFE_AUTOCOLOR) || (!(e & CFE_AUTOCOLOR) && fmt_color(t, k, 0) != c)) same &= ~CFM_COLOR;
            {
                COLORREF bk;
                BOOL hk = fmt_back(t, k, &bk);
                if (hk != hl || (hl && bk != back)) same &= ~CFM_BACKCOLOR;
            }
            if (fmt_size(t, k) != fmt_size(t, first)) same &= ~CFM_SIZE;
            if (fmt_offset(t, k) != fmt_offset(t, first)) same &= ~CFM_OFFSET;
            if (fmt_spacing(t, k) != fmt_spacing(t, first)) same &= ~CFM_SPACING;
            if (!same_face(fmt_face(t, k), fmt_face(t, first))) same &= ~CFM_FACE;
        }
    }
    out->cf.yHeight = fmt_size(t, first);
    out->cf.yOffset = (same & CFM_OFFSET) ? fmt_offset(t, first) : 0;
    out->sSpacing = (same & CFM_SPACING) ? (SHORT)fmt_spacing(t, first) : 0;
    memcpy(out->cf.szFaceName, fmt_face(t, first), sizeof(out->cf.szFaceName));
    out->cf.szFaceName[31] = 0;
    if (!(same & CFM_FACE)) out->cf.szFaceName[0] = 0;
    out->cf.dwMask = same;
    out->cf.dwEffects = (out->cf.dwEffects & ~(FMT_FX | CFE_AUTOCOLOR | CFE_AUTOBACKCOLOR)) | (e & same);
    out->cf.crTextColor = (e & CFE_AUTOCOLOR) ? 0 : c;
    out->crBackColor = hl ? back : 0;
    if (out->wWeight || (same & CFM_BOLD)) out->wWeight = (e & CFE_BOLD) ? 700 : 400;
}

BOOL fmt_toggle(TS *t, DWORD effect)
{
    CHARFORMAT2W cf;
    BOOL on;
    fmt_query(t, selmin(t), selmax(t), &cf);
    on = (cf.cf.dwMask & effect) && (cf.cf.dwEffects & effect);
    return fmt_apply(t, selmin(t), selmax(t), effect, on ? 0 : effect, 0);
}

/* ---- paragraphs' alignment ---------------------------------------------
 * A paragraph's format is its mark's, as Rich Edit's is: the '\r' that ends
 * it carries the alignment in its character format (RUNFMT.align), so a
 * paragraph split by Enter keeps it on both sides and two paragraphs
 * joined take the later one's.  The final paragraph has no mark in the
 * text: its alignment is lastalign.  Plain text has one paragraph format,
 * lastalign, for every paragraph.  0 everywhere means the default's
 * (defalign: the host's TxGetParaFormat, or EM_SETPARAFORMAT
 * SPF_SETDEFAULT, which XAML's TextBox.TextAlignment sends).  Justified
 * paragraphs draw left-aligned. */
static LONG mark_of(TS *t, LONG cp)
{
    if (cp < 0) cp = 0;
    while (cp < t->len && t->text[cp] != L'\r') cp++;
    return cp;
}

static int own_at_mark(TS *t, LONG e)
{
    if (RICH(t) && e < t->len) {
        int idx = fmt_at(t, e);
        return (idx && idx < t->nfmts) ? t->fmts[idx].align : 0;
    }
    return t->lastalign;
}

int para_own(TS *t, LONG cp) { return own_at_mark(t, mark_of(t, cp)); }

int para_align(TS *t, LONG cp)
{
    int a = para_own(t, cp);
    return a ? a : (t->defalign ? t->defalign : PFA_LEFT);
}

int fmt_with_align(TS *t, int idx, int align)
{
    RUNFMT f = t->fmts[idx];
    if (!idx || idx >= t->nfmts) memset(&f, 0, sizeof(f));
    if (f.align == align) return idx;
    f.align = align;
    return intern(t, &f);
}

/* calls @fn on the mark of each paragraph [a, b) touches (one, when a == b) */
static void each_para(TS *t, LONG a, LONG b, void (*fn)(TS *, LONG, void *), void *ctx)
{
    LONG e;
    if (a > b) { LONG x = a; a = b; b = x; }
    if (a < 0) a = 0;
    if (b > t->len) b = t->len;
    for (e = mark_of(t, a);; e = mark_of(t, e + 1)) {
        fn(t, e, ctx);
        if (e >= t->len || e + 1 >= b) break;
    }
}

typedef struct { int first; BOOL same; } PQ;
static void query_one(TS *t, LONG e, void *ctx)
{
    PQ *q = ctx;
    int a = own_at_mark(t, e);
    if (!a) a = t->defalign ? t->defalign : PFA_LEFT;
    if (!q->first) q->first = a;
    else if (q->first != a) q->same = FALSE;
}

int para_query(TS *t, LONG a, LONG b)
{
    PQ q = { 0, TRUE };
    if (!RICH(t)) return para_align(t, 0);
    each_para(t, a, b, query_one, &q);
    return q.same ? q.first : 0;
}

static void apply_one(TS *t, LONG e, void *ctx)
{
    int align = *(int *)ctx;
    if (e < t->len) t->fmt[e] = (BYTE)fmt_with_align(t, t->fmt[e], align);
    else t->lastalign = align;
}

BOOL para_apply(TS *t, LONG a, LONG b, int align)
{
    if (align < PFA_LEFT || align > PFA_JUSTIFY) return FALSE;
    if (para_query(t, a, b) == align) return TRUE;
    t->typing = FALSE;
    save_undo(t);
    if (!RICH(t) || !t->fmt) t->lastalign = align;   /* (plain text: the one paragraph format) */
    else each_para(t, a, b, apply_one, &align);
    t->dirty = TRUE;
    t->modified = TRUE;
    redraw(t);
    return TRUE;
}

/* @n of PARAFORMAT's stops @v as a paragraph's own (set), in order: at
 * most MAX_TAB_STOPS, the same position kept once, none at or before 0 */
void tabs_from(TABS *out, LONG n, const LONG *v)
{
    LONG i, j, k;
    memset(out, 0, sizeof(*out));
    out->set = 1;
    if (n > MAX_TAB_STOPS) n = MAX_TAB_STOPS;
    for (i = 0; i < n; i++) {
        LONG p = TAB_POS(v[i]);
        if (p <= 0) continue;
        for (j = 0; j < out->n && TAB_POS(out->pos[j]) < p; j++) ;
        if (j < out->n && TAB_POS(out->pos[j]) == p) { out->pos[j] = v[i]; continue; }
        for (k = out->n; k > j; k--) out->pos[k] = out->pos[k - 1];
        out->pos[j] = v[i];
        out->n++;
    }
}

void para_refresh(TS *t)
{
    const PARAFORMAT *pf = 0;
    if (t->host && HOST(t)->TxGetParaFormat(t->host, &pf) == S_OK && pf) {
        if ((pf->dwMask & PFM_ALIGNMENT) && pf->wAlignment >= PFA_LEFT && pf->wAlignment <= PFA_JUSTIFY)
            t->defalign = pf->wAlignment;
        if (pf->dwMask & PFM_STARTINDENT) t->defind[IND_START] = pf->dxStartIndent;
        if (pf->dwMask & PFM_RIGHTINDENT) t->defind[IND_RIGHT] = pf->dxRightIndent;
        if (pf->dwMask & PFM_OFFSET) t->defind[IND_OFFSET] = pf->dxOffset;
        if (pf->dwMask & PFM_TABSTOPS) tabs_from(&t->deftabs, pf->cTabCount, pf->rgxTabs);
        if (pf->dwMask & (PFM_NUMBERING | PFM_NUMBERINGSTART | PFM_NUMBERINGSTYLE | PFM_NUMBERINGTAB))
            list_from(&t->deflist, pf);
        if (pf->cbSize >= sizeof(PARAFORMAT2)) {  /* (XAML's TextBoxView answers a PARAFORMAT2) */
            const PARAFORMAT2 *p2 = (const PARAFORMAT2 *)pf;
            if (pf->dwMask & PFM_SPACEBEFORE) t->defind[IND_BEFORE] = p2->dySpaceBefore;
            if (pf->dwMask & PFM_SPACEAFTER) t->defind[IND_AFTER] = p2->dySpaceAfter;
            if ((pf->dwMask & PFM_LINESPACING) && p2->bLineSpacingRule <= 5) {
                t->defind[IND_RULE] = p2->bLineSpacingRule;
                t->defind[IND_LINE] = p2->dyLineSpacing;
            }
        }
    }
    if (!RICH(t)) {                               /* (plain text's one paragraph format is the default) */
        t->lastalign = 0;
        memset(&t->lastind, 0, sizeof(t->lastind));
        memset(&t->lasttabs, 0, sizeof(t->lasttabs));
        memset(&t->lastlist, 0, sizeof(t->lastlist));
    }
    t->dirty = TRUE;
}

/* ---- paragraphs' indents (XAML text input, part 8) ----------------------
 * Kept as the alignment is: on the paragraph's mark (RUNFMT.ind), the
 * final paragraph's in lastind, plain text's one set in lastind, and those
 * a paragraph does not set its own are the default's (defind: the host's
 * TxGetParaFormat, or EM_SETPARAFORMAT SPF_SETDEFAULT).  In twips, as
 * PARAFORMAT's: the first line starts dxStartIndent from the left, the
 * others dxOffset from it, and every line ends dxRightIndent before the
 * right; a line never starts left of the text's left edge. */
static INDENTS own_ind_at_mark(TS *t, LONG e)
{
    INDENTS none;
    if (RICH(t) && e < t->len) {
        int idx = fmt_at(t, e);
        if (idx && idx < t->nfmts) return t->fmts[idx].ind;
        memset(&none, 0, sizeof(none));
        return none;
    }
    return t->lastind;
}

static void resolve_ind(TS *t, const INDENTS *own, LONG v[NPARA])
{
    int i;
    for (i = 0; i < NPARA; i++) v[i] = (own->set & (1 << i)) ? own->v[i] : t->defind[i];
}

static TABS own_tabs_at_mark(TS *t, LONG e)
{
    TABS none;
    if (RICH(t) && e < t->len) {
        int idx = fmt_at(t, e);
        if (idx && idx < t->nfmts) return t->fmts[idx].tabs;
        memset(&none, 0, sizeof(none));
        return none;
    }
    return t->lasttabs;
}

static LISTFMT own_list_at_mark(TS *t, LONG e)
{
    LISTFMT none;
    if (RICH(t) && e < t->len) {
        int idx = fmt_at(t, e);
        if (idx && idx < t->nfmts) return t->fmts[idx].list;
        memset(&none, 0, sizeof(none));
        return none;
    }
    return t->lastlist;
}

void para_indents(TS *t, LONG cp, LONG v[NPARA])
{
    INDENTS own = own_ind_at_mark(t, mark_of(t, cp));
    resolve_ind(t, &own, v);
}

int fmt_with_para(TS *t, int idx, LONG cp)
{
    LONG e = mark_of(t, cp);
    RUNFMT f = t->fmts[idx];
    if (!idx || idx >= t->nfmts) memset(&f, 0, sizeof(f));
    f.align = own_at_mark(t, e);
    f.ind = own_ind_at_mark(t, e);
    f.tabs = own_tabs_at_mark(t, e);
    f.list = own_list_at_mark(t, e);
    return intern(t, &f);
}

typedef struct { LONG first[NPARA]; DWORD same; BOOL any; } IQ;
static void query_ind_one(TS *t, LONG e, void *ctx)
{
    IQ *q = ctx;
    INDENTS own = own_ind_at_mark(t, e);
    LONG v[NPARA];
    int i;
    resolve_ind(t, &own, v);
    if (!q->any) { memcpy(q->first, v, sizeof(v)); q->any = TRUE; return; }
    for (i = 0; i < NPARA; i++) if (v[i] != q->first[i]) q->same &= ~(1u << i);
}

DWORD para_query_ind(TS *t, LONG a, LONG b, LONG v[NPARA])
{
    IQ q;
    memset(&q, 0, sizeof(q));
    q.same = IND_ALL;
    if (!RICH(t)) { para_indents(t, 0, v); return IND_ALL; }
    each_para(t, a, b, query_ind_one, &q);
    memcpy(v, q.first, sizeof(q.first));
    return q.same;
}

typedef struct { DWORD set; const LONG *v; } IA;
static void apply_ind_one(TS *t, LONG e, void *ctx)
{
    IA *x = ctx;
    INDENTS own = own_ind_at_mark(t, e);
    int i;
    for (i = 0; i < NPARA; i++)
        if (x->set & (1u << i)) { own.set |= (BYTE)(1 << i); own.v[i] = x->v[i]; }
    if (e < t->len) {
        RUNFMT f = t->fmts[t->fmt[e]];
        if (!t->fmt[e] || t->fmt[e] >= t->nfmts) memset(&f, 0, sizeof(f));
        f.ind = own;
        t->fmt[e] = (BYTE)intern(t, &f);
    } else t->lastind = own;
}

BOOL para_apply_ind(TS *t, LONG a, LONG b, DWORD set, const LONG v[NPARA])
{
    LONG cur[NPARA];
    IA x;
    int i;
    DWORD same;
    set &= IND_ALL;
    if (!set) return TRUE;
    same = para_query_ind(t, a, b, cur);
    for (i = 0; i < NPARA; i++) if ((set & (1u << i)) && (!(same & (1u << i)) || cur[i] != v[i])) break;
    if (i == NPARA) return TRUE;                      /* (nothing changes) */
    t->typing = FALSE;
    save_undo(t);
    x.set = set;
    x.v = v;
    if (!RICH(t) || !t->fmt) {                    /* (plain text: the one paragraph format) */
        for (i = 0; i < NPARA; i++)
            if (set & (1u << i)) { t->lastind.set |= (BYTE)(1 << i); t->lastind.v[i] = v[i]; }
    } else each_para(t, a, b, apply_ind_one, &x);
    t->dirty = TRUE;
    t->modified = TRUE;
    redraw(t);
    return TRUE;
}

/* ---- paragraphs' tab stops (XAML text input, part 12) -------------------
 * Kept as the indents are: on the paragraph's mark (RUNFMT.tabs), the
 * final paragraph's in lasttabs, plain text's in lasttabs, and a paragraph
 * that has none of its own takes the default's (deftabs: the host's
 * TxGetParaFormat or SPF_SETDEFAULT).  Past the last stop a tab goes to
 * the next multiple of the document's default interval (ITextDocument's
 * DefaultTabStop, half an inch). */
void para_tabs(TS *t, LONG cp, TABS *out)
{
    TABS own = own_tabs_at_mark(t, mark_of(t, cp));
    *out = own.set ? own : t->deftabs;
}

static BOOL tabs_same(const TABS *a, const TABS *b)
{
    return a->n == b->n && !memcmp(a->pos, b->pos, a->n * sizeof(LONG));
}

typedef struct { TABS first; BOOL any, same; } TQ;
static void query_tabs_one(TS *t, LONG e, void *ctx)
{
    TQ *q = ctx;
    TABS own = own_tabs_at_mark(t, e), *v = own.set ? &own : &t->deftabs;
    if (!q->any) { q->first = *v; q->any = TRUE; return; }
    if (!tabs_same(v, &q->first)) q->same = FALSE;
}

BOOL para_query_tabs(TS *t, LONG a, LONG b, TABS *out)
{
    TQ q;
    memset(&q, 0, sizeof(q));
    q.same = TRUE;
    if (!RICH(t)) { para_tabs(t, 0, out); return TRUE; }
    each_para(t, a, b, query_tabs_one, &q);
    *out = q.first;
    return q.same;
}

static void apply_tabs_one(TS *t, LONG e, void *ctx)
{
    const TABS *v = ctx;
    if (e < t->len) {
        RUNFMT f = t->fmts[t->fmt[e]];
        if (!t->fmt[e] || t->fmt[e] >= t->nfmts) memset(&f, 0, sizeof(f));
        f.tabs = *v;
        t->fmt[e] = (BYTE)intern(t, &f);
    } else t->lasttabs = *v;
}

BOOL para_apply_tabs(TS *t, LONG a, LONG b, const TABS *tabs)
{
    TABS cur, v = *tabs;
    v.set = 1;
    if (para_query_tabs(t, a, b, &cur) && tabs_same(&cur, &v)) return TRUE;   /* (nothing changes) */
    t->typing = FALSE;
    save_undo(t);
    if (!RICH(t) || !t->fmt) t->lasttabs = v;     /* (plain text: the one paragraph format) */
    else each_para(t, a, b, apply_tabs_one, &v);
    t->dirty = TRUE;
    t->modified = TRUE;
    redraw(t);
    return TRUE;
}

LONG tab_next(TS *t, const TABS *tabs, LONG x, int *align, int *leader)
{
    LONG i, iv = (LONG)(t->tabstop * 96.0f / 72.0f + 0.5f);   /* (points to pixels) */
    *align = 0;
    if (leader) *leader = 0;
    for (i = 0; i < tabs->n; i++) {
        LONG p = TAB_POS(tabs->pos[i]) / 15;      /* (twips to pixels) */
        int a = (tabs->pos[i] >> 24) & 0xf;
        if (a == 4) continue;                     /* (a bar stop: a line drawn, no tab goes to it, part 14) */
        if (p > x) {
            *align = a >= 1 && a <= 3 ? a : 0;    /* (centred, right, decimal) */
            if (leader) *leader = (int)((tabs->pos[i] >> 28) & 0xf);
            return p;
        }
    }
    if (iv < 1) iv = 48;
    return (x / iv + 1) * iv;
}

/* ---- fonts and bars ------------------------------------------------------ */
/* GDI's font of @key: its face, size, bold and italic (t->font when the
 * default's own) */
HFONT fmt_font(TS *t, int key)
{
    LOGFONTW lf;
    const FONTKEY *k;
    if (key <= 0 || key >= t->nfkeys) return t->font;
    if (t->fonts[key]) return t->fonts[key];
    k = &t->fkeys[key];
    memset(&lf, 0, sizeof(lf));
    lf.lfHeight = -(k->size * 96 + 720) / 1440;   /* twips at 96 dpi */
    if (!lf.lfHeight) lf.lfHeight = -1;
    lf.lfWeight = (k->bi & 1) ? FW_BOLD : FW_NORMAL;
    lf.lfItalic = (k->bi & 2) != 0;
    lf.lfCharSet = DEFAULT_CHARSET;
    memcpy(lf.lfFaceName, k->face, sizeof(lf.lfFaceName));
    lf.lfFaceName[31] = 0;
    t->fonts[key] = CreateFontIndirectW(&lf);
    return t->fonts[key] ? t->fonts[key] : t->font;
}

/* (after the default format changes: the fonts, their keys and metrics
 * are found again) */
void fmt_free_fonts(TS *t)
{
    int i;
    for (i = 0; i < MAXFONTS; i++) {
        if (t->fonts[i]) DeleteObject(t->fonts[i]);
        t->fonts[i] = 0;
    }
    t->nfkeys = 0;
    memset(t->keyof, 0, sizeof(t->keyof));
    memset(t->smallof, 0, sizeof(t->smallof));
}

/* underline and strikethrough over [x0, x1) of a run in font @key whose
 * baseline is at @base: @bar fills each (left, top, right, bottom) */
void fmt_decorate(TS *t, int key, DWORD effects, LONG x0, LONG x1, LONG base, void (*bar)(void *, LONG, LONG, LONG, LONG), void *ctx)
{
    LONG h, asc, th, u;
    if (x1 <= x0 || !(effects & (CFE_UNDERLINE | CFE_STRIKEOUT))) return;
    fmt_metrics(t, 0, key, &h, &asc);
    th = (h + 12) / 24;
    if (th < 1) th = 1;
    if (effects & CFE_UNDERLINE) {
        u = base + th;
        if (u + th > base - asc + h) u = base - asc + h - th;
        bar(ctx, x0, u, x1, u + th);
    }
    if (effects & CFE_STRIKEOUT) {
        u = base - asc / 3;
        bar(ctx, x0, u, x1, u + th);
    }
}

/* ---- paragraphs' lists (XAML text input, part 15) -----------------------
 * Kept as the tab stops are: on the paragraph's mark (RUNFMT.list), the
 * final paragraph's in lastlist, plain text's in lastlist, and a
 * paragraph that has none of its own takes the default's (deflist: the
 * host's TxGetParaFormat or SPF_SETDEFAULT).  Set field by field, as
 * PARAFORMAT2's masks name them: what a paragraph does not set its own
 * of comes from the default's as it is when set. */
void para_list(TS *t, LONG cp, LISTFMT *out)
{
    LISTFMT own = own_list_at_mark(t, mark_of(t, cp));
    *out = own.set ? own : t->deflist;
}

/* PARAFORMAT's wNumbering (PFM_NUMBERING) and PARAFORMAT2's
 * wNumberingStart, wNumberingStyle and wNumberingTab, as @pf's dwMask
 * names them, into @out (its own: set), the rest of @out kept */
void list_from(LISTFMT *out, const PARAFORMAT *pf)
{
    DWORD mask = pf->dwMask;
    const PARAFORMAT2 *p2 = pf->cbSize >= sizeof(PARAFORMAT2) ? (const PARAFORMAT2 *)pf : 0;
    out->set = 1;
    if (mask & PFM_NUMBERING) out->type = (BYTE)pf->wNumbering;
    if (p2) {
        if (mask & PFM_NUMBERINGSTART) out->start = p2->wNumberingStart;
        if (mask & PFM_NUMBERINGSTYLE) out->style = p2->wNumberingStyle;
        if (mask & PFM_NUMBERINGTAB) out->tab = p2->wNumberingTab;
    }
}

static DWORD list_diff(const LISTFMT *a, const LISTFMT *b)
{
    return (a->type != b->type ? LIST_TYPE : 0) | (a->start != b->start ? LIST_START : 0)
         | (a->style != b->style ? LIST_STYLE : 0) | (a->tab != b->tab ? LIST_TAB : 0);
}

typedef struct { LISTFMT first; DWORD same; BOOL any; } LQ;
static void query_list_one(TS *t, LONG e, void *ctx)
{
    LQ *q = ctx;
    LISTFMT own = own_list_at_mark(t, e), *v = own.set ? &own : &t->deflist;
    if (!q->any) { q->first = *v; q->any = TRUE; return; }
    q->same &= ~list_diff(v, &q->first);
}

DWORD para_query_list(TS *t, LONG a, LONG b, LISTFMT *out)
{
    LQ q;
    memset(&q, 0, sizeof(q));
    q.same = LIST_ALL;
    if (!RICH(t)) { para_list(t, 0, out); return LIST_ALL; }
    each_para(t, a, b, query_list_one, &q);
    *out = q.first;
    return q.same;
}

typedef struct { DWORD set; const LISTFMT *v; } LA;
static void list_merge(TS *t, LISTFMT *own, const LA *x)
{
    if (!own->set) *own = t->deflist;             /* (what it does not set: the default's) */
    own->set = 1;
    if (x->set & LIST_TYPE) own->type = x->v->type;
    if (x->set & LIST_START) own->start = x->v->start;
    if (x->set & LIST_STYLE) own->style = x->v->style;
    if (x->set & LIST_TAB) own->tab = x->v->tab;
}

static void apply_list_one(TS *t, LONG e, void *ctx)
{
    LISTFMT own = own_list_at_mark(t, e);
    list_merge(t, &own, ctx);
    if (e < t->len) {
        RUNFMT f = t->fmts[t->fmt[e]];
        if (!t->fmt[e] || t->fmt[e] >= t->nfmts) memset(&f, 0, sizeof(f));
        f.list = own;
        t->fmt[e] = (BYTE)intern(t, &f);
    } else t->lastlist = own;
}

BOOL para_apply_list(TS *t, LONG a, LONG b, DWORD set, const LISTFMT *v)
{
    LISTFMT cur;
    LA x;
    DWORD same;
    set &= LIST_ALL;
    if (!set) return TRUE;
    if (v->type > PFN_UCROMAN || v->tab < 0) return FALSE;
    same = para_query_list(t, a, b, &cur);
    if ((same & set) == set && !(list_diff(&cur, v) & set)) return TRUE;   /* (nothing changes) */
    t->typing = FALSE;
    save_undo(t);
    x.set = set;
    x.v = v;
    if (!RICH(t) || !t->fmt) list_merge(t, &t->lastlist, &x);   /* (plain text: the one paragraph format) */
    else each_para(t, a, b, apply_list_one, &x);
    t->dirty = TRUE;
    t->modified = TRUE;
    redraw(t);
    return TRUE;
}

/* (n as roman numerals, upper or lower case, into @buf: 1 .. 3999) */
static int roman(LONG n, BOOL upper, WCHAR *buf)
{
    static const LONG val[] = { 1000, 900, 500, 400, 100, 90, 50, 40, 10, 9, 5, 4, 1 };
    static const char *sym[] = { "M", "CM", "D", "CD", "C", "XC", "L", "XL", "X", "IX", "V", "IV", "I" };
    int i, k = 0;
    const char *c;
    for (i = 0; i < 13; i++)
        for (; n >= val[i]; n -= val[i])
            for (c = sym[i]; *c; c++) buf[k++] = (WCHAR)(upper ? *c : *c + ('a' - 'A'));
    return k;
}

/* the marker of a list paragraph numbered @n: a bullet, or the number as
 * its type shows it (arabic; a, b .. z, aa, ab; i, ii) in its style's
 * parentheses or period; letters and numerals before 1, and numerals past
 * 3999, as arabic */
int list_text(const LISTFMT *l, LONG n, WCHAR *buf)
{
    WCHAR num[16];
    int k = 0, m = 0, style = l->style & 0x0f00;
    if (l->type == PFN_BULLET) { buf[0] = 0x2022; buf[1] = 0; return 1; }
    if (!l->type) { buf[0] = 0; return 0; }
    if ((l->type == PFN_LCLETTER || l->type == PFN_UCLETTER) && n >= 1) {
        WCHAR rev[8];
        int r = 0;
        LONG v = n;
        while (v > 0 && r < 7) { v--; rev[r++] = (WCHAR)((l->type == PFN_UCLETTER ? 'A' : 'a') + v % 26); v /= 26; }
        while (r) num[m++] = rev[--r];
    } else if ((l->type == PFN_LCROMAN || l->type == PFN_UCROMAN) && n >= 1 && n < 4000) {
        m = roman(n, l->type == PFN_UCROMAN, num);
    } else {
        WCHAR rev[12];
        int r = 0;
        LONG v = n < 0 ? -n : n;
        do { rev[r++] = (WCHAR)('0' + v % 10); v /= 10; } while (v && r < 11);
        if (n < 0) num[m++] = L'-';
        while (r) num[m++] = rev[--r];
    }
    if (style == PFNS_PARENS) buf[k++] = L'(';
    memcpy(buf + k, num, m * sizeof(WCHAR));
    k += m;
    if (style == PFNS_PAREN || style == PFNS_PARENS) buf[k++] = L')';
    else if (style == PFNS_PERIOD) buf[k++] = L'.';
    buf[k] = 0;
    return k;
}
