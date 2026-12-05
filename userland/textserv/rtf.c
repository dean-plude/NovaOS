/*
 * rtf.c — reading Rich Text Format into the windowless Rich Edit (XAML
 * text input, part 20), and writing it out (part 21, at the end):
 * EM_STREAMIN's SF_RTF, WM_SETTEXT and EM_SETTEXTEX
 * given text that begins "{\rtf", and Microsoft.UI.Text's SetText with
 * TextSetOptions.FormatRtf.  The RTF's text goes in, and in rich text its
 * character formats (bold, italic, underline, strikethrough, the size, the
 * face, the colour and the highlight, superscript and subscript, raised
 * and lowered text, character spacing, small and all capitals, hidden
 * and protected text) and its paragraphs' formats (alignment, indents, spacing, tab
 * stops and lists, Rich Edit's \pn) are given to it, as EM_SETCHARFORMAT
 * and EM_SETPARAFORMAT would give them: what the RTF does not set is the
 * default format's.
 *
 * Read as the RTF 1.9 specification describes it: groups keep the
 * character and paragraph formats in force, \'hh bytes are characters in
 * the current font's character set (or \ansicpg's code page), \uN is a
 * Unicode character followed by \ucN characters for readers that have no
 * Unicode, and destinations other than the font and colour tables and the
 * list numbering are passed over (pictures, objects, the style sheet,
 * document information, headers and footers, a field's instructions: its
 * result is read, a HYPERLINK field's as a link, CFE_LINK).  \line, \page, \sect and \row end a paragraph, as the
 * text has no line break of its own; \cell is a tab, and a table's row
 * is a paragraph with a tab stop where each of its cells starts (\cellx).  A final \par that
 * ends the text is the text's own final paragraph mark, as Rich Edit's.
 */
#include "tsint.h"

#define MAXDEPTH  64
#define MAXFONTS_ 128
#define MAXCOLORS 256

enum { D_TEXT, D_SKIP, D_FONTS, D_COLORS, D_PN, D_PNA, D_PNB, D_INST };

typedef struct {
    CHARFORMAT2W cf;          /* what the RTF set (cf.dwMask) */
    int font;                 /* \f's (or \deff's) font, -1: none */
    PARAFORMAT2 pf;           /* the paragraph's (pf.dwMask) */
    LONG li, fi;              /* \li and \fi (twips) */
    LONG sl, slmult;          /* \sl and \slmult */
    LONG tabbits;             /* the next tab stop's alignment and leader */
    int uc;                   /* \uc: characters after \uN to pass over */
    int dest;
} GRP;

typedef struct { LONG at; CHARFORMAT2W cf; } RUN;
typedef struct { LONG at; PARAFORMAT2 pf; } PAR;
typedef struct { int num; UINT cp; WCHAR face[32]; } FONT;

typedef struct {
    const BYTE *b;            /* the RTF as bytes, or */
    const WCHAR *w;           /* as UTF-16 */
    LONG n, i;
    WCHAR *out;
    LONG len, cap;
    RUN *runs;
    LONG nruns, rcap;
    PAR *pars;
    LONG npars, pcap;
    GRP g[MAXDEPTH];
    int depth, over;          /* (over: groups past MAXDEPTH, passed over) */
    FONT fonts[MAXFONTS_];
    int nfonts;
    WCHAR fname[32];
    int fnl, fnum;
    UINT fcp;
    COLORREF colors[MAXCOLORS];
    BYTE autoc[MAXCOLORS];
    int ncolors, red, green, blue;
    BOOL rgb;
    int deff;
    UINT ansicp;
    int skip;                 /* characters still to pass over after \uN */
    BYTE pend[16];            /* \'hh bytes not yet made characters */
    int npend;
    int pnat;                 /* the \pn group's depth */
    BYTE pntype;
    WORD pnstart;
    WCHAR pna[4], pnb[4];
    int npna, npnb;
    char inst[12];            /* a field's instruction's first word (HYPERLINK: its result is a link) */
    int ninst;
    BOOL instdone;
    LONG cellx[MAX_TAB_STOPS]; /* the row's cells' right edges (\cellx, twips), */
    int ncellx;
    LONG trgaph;              /* ... and the room inside each cell's edge (\trgaph) */
    LONG lastcell;            /* where the text ended after the last \cell's tab */
    PARAFORMAT2 final;        /* the paragraph format in force at the end */
    BOOL ok;
} RP;

static BOOL grow(void **p, LONG *cap, LONG need, LONG size)
{
    void *q;
    LONG c;
    if (need <= *cap) return TRUE;
    c = *cap ? *cap * 2 : 64;
    while (c < need) c *= 2;
    if (!(q = alloc(c * size))) return FALSE;
    if (*p) { memcpy(q, *p, *cap * size); release(*p); }
    *p = q;
    *cap = c;
    return TRUE;
}

static int unit(RP *p, LONG i) { return p->w ? p->w[i] : p->b[i]; }

static GRP *G(RP *p) { return &p->g[p->depth]; }

static const FONT *font_of(RP *p, int num)
{
    int i;
    for (i = 0; i < p->nfonts; i++) if (p->fonts[i].num == num) return &p->fonts[i];
    return 0;
}

static UINT cp_of(RP *p)
{
    const FONT *f = G(p)->font >= 0 ? font_of(p, G(p)->font) : 0;
    return f && f->cp ? f->cp : p->ansicp;
}

/* \fcharset's code page (0: the document's) */
static UINT charset_cp(int cs)
{
    switch (cs) {
    case 128: return 932;
    case 129: return 949;
    case 134: return 936;
    case 136: return 950;
    case 161: return 1253;
    case 162: return 1254;
    case 163: return 1258;
    case 177: return 1255;
    case 178: return 1256;
    case 186: return 1257;
    case 204: return 1251;
    case 222: return 874;
    case 238: return 1250;
    default: return 0;
    }
}

/* a character of the text (or, in the font table or a list's numbering,
 * of what it describes) */
static void put(RP *p, WCHAR c)
{
    GRP *g = G(p);
    if (p->over) return;
    switch (g->dest) {
    case D_FONTS:
        if (c == L';') {
            if (p->nfonts < MAXFONTS_ && p->fnum >= 0) {
                FONT *f = &p->fonts[p->nfonts++];
                memset(f, 0, sizeof(*f));
                f->num = p->fnum;
                f->cp = p->fcp;
                memcpy(f->face, p->fname, p->fnl * sizeof(WCHAR));
            }
            p->fnl = 0;
            p->fnum = -1;
            p->fcp = 0;
        } else if (p->fnl < 31 && (c != L' ' || p->fnl)) p->fname[p->fnl++] = c;
        return;
    case D_COLORS:
        if (c == L';' && p->ncolors < MAXCOLORS) {
            p->colors[p->ncolors] = RGB(p->red, p->green, p->blue);
            p->autoc[p->ncolors++] = (BYTE)!p->rgb;
            p->red = p->green = p->blue = 0;
            p->rgb = FALSE;
        }
        return;
    case D_INST:
        if (p->instdone) return;
        if (p->ninst < 11 && c > L' ' && c < 0x80) p->inst[p->ninst++] = (char)c;
        else if (p->ninst || c > L' ') p->instdone = TRUE;
        return;
    case D_PNA: if (p->npna < 3) p->pna[p->npna++] = c; return;
    case D_PNB: if (p->npnb < 3) p->pnb[p->npnb++] = c; return;
    case D_TEXT: break;
    default: return;
    }
    {
        CHARFORMAT2W cf = g->cf;
        const FONT *f = g->font >= 0 ? font_of(p, g->font) : 0;
        if (f && f->face[0]) {
            cf.cf.dwMask |= CFM_FACE;
            memset(cf.cf.szFaceName, 0, sizeof(cf.cf.szFaceName));
            memcpy(cf.cf.szFaceName, f->face, sizeof(f->face));
        }
        if (!p->nruns || memcmp(&p->runs[p->nruns - 1].cf, &cf, sizeof(cf))) {
            if (p->nruns && p->runs[p->nruns - 1].at == p->len) p->runs[p->nruns - 1].cf = cf;
            else {
                if (!grow((void **)&p->runs, &p->rcap, p->nruns + 1, sizeof(RUN))) { p->ok = FALSE; return; }
                p->runs[p->nruns].at = p->len;
                p->runs[p->nruns++].cf = cf;
            }
        }
    }
    if (!grow((void **)&p->out, &p->cap, p->len + 1, sizeof(WCHAR))) { p->ok = FALSE; return; }
    if (c == L'\r') {
        if (!grow((void **)&p->pars, &p->pcap, p->npars + 1, sizeof(PAR))) { p->ok = FALSE; return; }
        p->pars[p->npars].at = p->len;
        p->pars[p->npars++].pf = g->pf;
    }
    p->out[p->len++] = c;
}

/* the \'hh bytes as characters of the current code page */
static void flush(RP *p)
{
    WCHAR w[16];
    int k, i;
    if (!p->npend) return;
    k = MultiByteToWideChar(cp_of(p), 0, (const char *)p->pend, p->npend, w, 16);
    if (k <= 0) {                                 /* (a code page not known: as Windows-1252's first half, Latin-1) */
        for (i = 0; i < p->npend; i++) w[i] = p->pend[i];
        k = p->npend;
    }
    p->npend = 0;
    for (i = 0; i < k; i++) put(p, w[i]);
}

static void emit(RP *p, WCHAR c)
{
    if (p->skip > 0) { p->skip--; return; }
    flush(p);
    put(p, c);
}

static void byte(RP *p, BYTE c)
{
    if (p->skip > 0) { p->skip--; return; }
    if (p->npend == sizeof(p->pend)) flush(p);
    p->pend[p->npend++] = c;
    if (c < 0x80) flush(p);                       /* (a byte of its own: not a lead byte) */
}

static void plain(RP *p)
{
    GRP *g = G(p);
    memset(&g->cf, 0, sizeof(g->cf));
    g->cf.cf.cbSize = sizeof(CHARFORMAT2W);
    g->font = p->deff;
}

static void pard(GRP *g)
{
    memset(&g->pf, 0, sizeof(g->pf));
    g->pf.pf.cbSize = sizeof(PARAFORMAT2);
    g->li = g->fi = g->sl = g->slmult = g->tabbits = 0;
}

static void effect(GRP *g, DWORD mask, DWORD fx, BOOL on)
{
    g->cf.cf.dwMask |= mask;
    g->cf.cf.dwEffects = (g->cf.cf.dwEffects & ~mask) | (on ? fx : 0);
}

static void color(RP *p, BOOL back, int n)
{
    GRP *g = G(p);
    BOOL autoc = n <= 0 || n >= p->ncolors || p->autoc[n];
    if (back) {
        effect(g, CFM_BACKCOLOR, CFE_AUTOBACKCOLOR, autoc);
        g->cf.crBackColor = autoc ? 0 : p->colors[n];
    } else {
        effect(g, CFM_COLOR, CFE_AUTOCOLOR, autoc);
        g->cf.cf.crTextColor = autoc ? 0 : p->colors[n];
    }
}

static void spacing(GRP *g)
{
    LONG sl = g->sl;
    g->pf.pf.dwMask |= PFM_LINESPACING;
    g->pf.dyLineSpacing = 0;
    if (!sl) { g->pf.bLineSpacingRule = 0; return; }
    if (g->slmult && sl > 0) {                    /* (in 240ths of a line) */
        if (sl == 240) g->pf.bLineSpacingRule = 0;
        else if (sl == 360) g->pf.bLineSpacingRule = 1;
        else if (sl == 480) g->pf.bLineSpacingRule = 2;
        else { g->pf.bLineSpacingRule = 5; g->pf.dyLineSpacing = sl / 12; }
    } else if (sl > 0) { g->pf.bLineSpacingRule = 3; g->pf.dyLineSpacing = sl; }   /* (at least) */
    else { g->pf.bLineSpacingRule = 4; g->pf.dyLineSpacing = -sl; }               /* (exactly) */
}

static void indents(GRP *g)
{
    g->pf.pf.dwMask |= PFM_STARTINDENT | PFM_OFFSET;
    g->pf.pf.dxStartIndent = g->li + g->fi;
    g->pf.pf.dxOffset = -g->fi;
}

static void tab(GRP *g, LONG pos, LONG bits)
{
    PARAFORMAT *pf = &g->pf.pf;
    if (!(pf->dwMask & PFM_TABSTOPS)) { pf->dwMask |= PFM_TABSTOPS; pf->cTabCount = 0; }
    if (pf->cTabCount < MAX_TAB_STOPS && pos > 0) pf->rgxTabs[pf->cTabCount++] = (pos & 0x00ffffff) | bits;
    g->tabbits = 0;
}

/* A table's row ends (\row): its cells, each ended by \cell's tab, are a
 * paragraph whose tab stops are where the cells start (the edge of the
 * cell before, \cellx, and the room inside it, \trgaph), so the columns
 * line up as Rich Edit's table would show them; the last cell's tab goes */
static void row(RP *p)
{
    GRP *g = G(p);
    PARAFORMAT2 keep = g->pf;
    int i, n = 0;
    flush(p);
    if (p->skip > 0 || g->dest != D_TEXT) { emit(p, L'\r'); return; }
    if (p->lastcell && p->lastcell == p->len && p->out[p->len - 1] == L'\t') {
        p->len--;
        while (p->nruns && p->runs[p->nruns - 1].at > p->len) p->nruns--;
    }
    if (p->ncellx > 1) {
        g->pf.pf.dwMask |= PFM_TABSTOPS;
        for (i = 0; i < p->ncellx - 1; i++) {
            LONG at = p->cellx[i] + p->trgaph;
            if (at > 0 && (!n || at > (g->pf.pf.rgxTabs[n - 1] & 0x00ffffff))) g->pf.pf.rgxTabs[n++] = at & 0x00ffffff;
        }
        g->pf.pf.cTabCount = (SHORT)n;
        if (!n) g->pf.pf.dwMask &= ~PFM_TABSTOPS;
    }
    emit(p, L'\r');
    g->pf = keep;
    p->lastcell = 0;
}

static BOOL is(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

/* the destinations passed over (their text is not the document's) */
static const char *const skipped[] = {
    "stylesheet", "info", "pict", "object", "header", "headerl", "headerr", "headerf", "footer", "footerl",
    "footerr", "footerf", "footnote", "annotation", "listtable", "listoverridetable", "pntext",
    "listtext", "nonshppict", "filetbl", "revtbl", "rsidtbl", "generator", "themedata", "colorschememapping",
    "latentstyles", "datastore", "xmlnstbl", "mmathPr", "userprops", "docvar", "comment", "atnid", "atnauthor",
    "bkmkstart", "bkmkend", "xe", "tc", "template", "private", 0
};

static void word(RP *p, const char *w, BOOL has, LONG arg, BOOL star)
{
    GRP *g = G(p);
    int i;
    if (p->over) return;
    if (is(w, "u") && has) {                      /* (a Unicode character, signed 16 bits) */
        WCHAR c = (WCHAR)(arg < 0 ? arg + 65536 : arg);
        p->skip = 0;
        emit(p, c);
        p->skip = g->uc;
        return;
    }
    p->skip = 0;                                  /* (the characters after \uN end at a control word) */
    if (g->dest == D_FONTS) {
        if (is(w, "f") && has) { p->fnum = (int)arg; p->fnl = 0; p->fcp = 0; }
        else if (is(w, "fcharset") && has) p->fcp = charset_cp((int)arg);
        else if (is(w, "cpg") && has) p->fcp = (UINT)arg;
        else if (star) g->dest = D_SKIP;
        return;
    }
    if (g->dest == D_COLORS) {
        if (is(w, "red")) { p->red = (int)arg & 255; p->rgb = TRUE; }
        else if (is(w, "green")) { p->green = (int)arg & 255; p->rgb = TRUE; }
        else if (is(w, "blue")) { p->blue = (int)arg & 255; p->rgb = TRUE; }
        else if (star) g->dest = D_SKIP;
        return;
    }
    if (g->dest == D_PN || g->dest == D_PNA || g->dest == D_PNB) {
        if (is(w, "pnlvlblt")) p->pntype = PFN_BULLET;
        else if (is(w, "pndec") || is(w, "pnlvlbody")) { if (!is(w, "pnlvlbody") || !p->pntype) p->pntype = PFN_ARABIC; }
        else if (is(w, "pnlcltr")) p->pntype = PFN_LCLETTER;
        else if (is(w, "pnucltr")) p->pntype = PFN_UCLETTER;
        else if (is(w, "pnlcrm")) p->pntype = PFN_LCROMAN;
        else if (is(w, "pnucrm")) p->pntype = PFN_UCROMAN;
        else if (is(w, "pnstart") && has) p->pnstart = (WORD)arg;
        else if (is(w, "pntxta")) { g->dest = D_PNA; p->npna = 0; }
        else if (is(w, "pntxtb")) { g->dest = D_PNB; p->npnb = 0; }
        else if (star) g->dest = D_SKIP;
        return;
    }
    if (g->dest != D_TEXT) return;
    /* destinations */
    if (is(w, "fonttbl")) { g->dest = D_FONTS; p->fnum = -1; p->fnl = 0; return; }
    if (is(w, "colortbl")) { g->dest = D_COLORS; p->ncolors = 0; p->red = p->green = p->blue = 0; p->rgb = FALSE; return; }
    if (is(w, "pn")) {
        g->dest = D_PN;
        p->pnat = p->depth;
        p->pntype = 0;
        p->pnstart = 1;
        p->npna = p->npnb = 0;
        return;
    }
    if (is(w, "field")) { p->ninst = 0; p->instdone = FALSE; return; }
    if (is(w, "fldinst")) { g->dest = D_INST; p->ninst = 0; p->instdone = FALSE; return; }   /* (its first word is kept: a hyperlink's result is a link) */
    if (is(w, "fldrslt")) {
        p->inst[p->ninst] = 0;
        if (is(p->inst, "HYPERLINK")) effect(g, CFM_LINK_, CFE_LINK_, TRUE);
        return;
    }
    for (i = 0; skipped[i]; i++) if (is(w, skipped[i])) { g->dest = D_SKIP; return; }
    /* the document */
    if (is(w, "ansicpg") && has) { p->ansicp = (UINT)arg; return; }
    if (is(w, "deff") && has) { p->deff = (int)arg; if (p->depth <= 1) g->font = (int)arg; return; }
    if (is(w, "uc") && has) { g->uc = arg < 0 ? 0 : (int)arg; return; }
    /* special characters */
    if (is(w, "row") || is(w, "nestrow")) { row(p); return; }
    if (is(w, "par") || is(w, "line") || is(w, "page") || is(w, "sect")) { emit(p, L'\r'); return; }
    if (is(w, "cell") || is(w, "nestcell")) { emit(p, L'\t'); p->lastcell = p->len; return; }
    if (is(w, "tab")) { emit(p, L'\t'); return; }
    if (is(w, "trowd")) { p->ncellx = 0; p->trgaph = 0; return; }
    if (is(w, "cellx") && has) { if (p->ncellx < MAX_TAB_STOPS) p->cellx[p->ncellx++] = arg; return; }
    if (is(w, "trgaph") && has) { p->trgaph = arg > 0 ? arg : 0; return; }
    if (is(w, "emdash")) { emit(p, 0x2014); return; }
    if (is(w, "endash")) { emit(p, 0x2013); return; }
    if (is(w, "emspace")) { emit(p, 0x2003); return; }
    if (is(w, "enspace")) { emit(p, 0x2002); return; }
    if (is(w, "qmspace")) { emit(p, 0x2005); return; }
    if (is(w, "bullet")) { emit(p, 0x2022); return; }
    if (is(w, "lquote")) { emit(p, 0x2018); return; }
    if (is(w, "rquote")) { emit(p, 0x2019); return; }
    if (is(w, "ldblquote")) { emit(p, 0x201c); return; }
    if (is(w, "rdblquote")) { emit(p, 0x201d); return; }
    if (is(w, "zwj")) { emit(p, 0x200d); return; }
    if (is(w, "zwnj")) { emit(p, 0x200c); return; }
    if (is(w, "ltrmark")) { emit(p, 0x200e); return; }
    if (is(w, "rtlmark")) { emit(p, 0x200f); return; }
    flush(p);
    /* character formats */
    if (is(w, "plain")) { plain(p); return; }
    if (is(w, "b")) { effect(g, CFM_BOLD, CFE_BOLD, !has || arg); return; }
    if (is(w, "i")) { effect(g, CFM_ITALIC, CFE_ITALIC, !has || arg); return; }
    if (is(w, "strike") || is(w, "striked")) { effect(g, CFM_STRIKEOUT, CFE_STRIKEOUT, !has || arg); return; }
    if (is(w, "ulnone")) { effect(g, CFM_UNDERLINE, CFE_UNDERLINE, FALSE); return; }
    if (w[0] == 'u' && w[1] == 'l' && !is(w, "ulc")) { effect(g, CFM_UNDERLINE, CFE_UNDERLINE, !has || arg); return; }
    if (is(w, "v")) { effect(g, CFM_HIDDEN, CFE_HIDDEN, !has || arg); return; }
    if (is(w, "protect")) { effect(g, CFM_PROTECTED_, CFE_PROTECTED_, !has || arg); return; }
    if (is(w, "caps")) { effect(g, CFM_ALLCAPS, CFE_ALLCAPS, !has || arg); return; }
    if (is(w, "scaps")) { effect(g, CFM_SMALLCAPS, CFE_SMALLCAPS, !has || arg); return; }
    if (is(w, "super")) { effect(g, CFM_SUBSCRIPT, CFE_SUPERSCRIPT, TRUE); return; }
    if (is(w, "sub")) { effect(g, CFM_SUBSCRIPT, CFE_SUBSCRIPT, TRUE); return; }
    if (is(w, "nosupersub")) { effect(g, CFM_SUBSCRIPT, 0, FALSE); return; }
    if (is(w, "fs") && has && arg > 0) { g->cf.cf.dwMask |= CFM_SIZE; g->cf.cf.yHeight = arg * 10; return; }
    if (is(w, "f") && has) { g->font = (int)arg; return; }
    if (is(w, "cf") && has) { color(p, FALSE, (int)arg); return; }
    if ((is(w, "highlight") || is(w, "cb") || is(w, "chcbpat")) && has) { color(p, TRUE, (int)arg); return; }
    if (is(w, "up")) { g->cf.cf.dwMask |= CFM_OFFSET; g->cf.cf.yOffset = (has ? arg : 6) * 10; return; }
    if (is(w, "dn")) { g->cf.cf.dwMask |= CFM_OFFSET; g->cf.cf.yOffset = -(has ? arg : 6) * 10; return; }
    if (is(w, "expndtw") && has) { g->cf.cf.dwMask |= CFM_SPACING; g->cf.sSpacing = (SHORT)arg; return; }
    if (is(w, "expnd") && has) { g->cf.cf.dwMask |= CFM_SPACING; g->cf.sSpacing = (SHORT)(arg * 5); return; }
    /* paragraph formats */
    if (is(w, "pard")) { pard(g); return; }
    if (is(w, "ql")) { g->pf.pf.dwMask |= PFM_ALIGNMENT; g->pf.pf.wAlignment = PFA_LEFT; return; }
    if (is(w, "qr")) { g->pf.pf.dwMask |= PFM_ALIGNMENT; g->pf.pf.wAlignment = PFA_RIGHT; return; }
    if (is(w, "qc")) { g->pf.pf.dwMask |= PFM_ALIGNMENT; g->pf.pf.wAlignment = PFA_CENTER; return; }
    if (is(w, "qj")) { g->pf.pf.dwMask |= PFM_ALIGNMENT; g->pf.pf.wAlignment = PFA_JUSTIFY; return; }
    if (is(w, "li") && has) { g->li = arg; indents(g); return; }
    if (is(w, "fi") && has) { g->fi = arg; indents(g); return; }
    if (is(w, "ri") && has) { g->pf.pf.dwMask |= PFM_RIGHTINDENT; g->pf.pf.dxRightIndent = arg; return; }
    if (is(w, "sb") && has) { g->pf.pf.dwMask |= PFM_SPACEBEFORE; g->pf.dySpaceBefore = arg; return; }
    if (is(w, "sa") && has) { g->pf.pf.dwMask |= PFM_SPACEAFTER; g->pf.dySpaceAfter = arg; return; }
    if (is(w, "sl") && has) { g->sl = arg; spacing(g); return; }
    if (is(w, "slmult") && has) { g->slmult = arg; spacing(g); return; }
    if (is(w, "tqc")) { g->tabbits = (g->tabbits & 0xf0000000) | (1 << 24); return; }
    if (is(w, "tqr")) { g->tabbits = (g->tabbits & 0xf0000000) | (2 << 24); return; }
    if (is(w, "tqdec")) { g->tabbits = (g->tabbits & 0xf0000000) | (3 << 24); return; }
    if (is(w, "tldot")) { g->tabbits = (g->tabbits & 0x0f000000) | (1u << 28); return; }
    if (is(w, "tlhyph")) { g->tabbits = (g->tabbits & 0x0f000000) | (2u << 28); return; }
    if (is(w, "tlul")) { g->tabbits = (g->tabbits & 0x0f000000) | (3u << 28); return; }
    if (is(w, "tlth")) { g->tabbits = (g->tabbits & 0x0f000000) | (4u << 28); return; }
    if (is(w, "tleq")) { g->tabbits = (g->tabbits & 0x0f000000) | (5u << 28); return; }
    if (is(w, "tx") && has) { tab(g, arg, g->tabbits); return; }
    if (is(w, "tb") && has) { tab(g, arg, (g->tabbits & 0xf0000000) | (4 << 24)); return; }
    if (star) g->dest = D_SKIP;                   /* (\*: a destination this reader does not know) */
}

/* a group ends: a list's numbering goes to the paragraph it is in */
static void close_group(RP *p)
{
    if (p->over) { p->over--; return; }
    flush(p);
    p->skip = 0;
    if (p->depth == 1) p->final = p->g[1].pf;
    if (p->g[p->depth].dest == D_PN && p->depth == p->pnat && p->depth > 0) {
        PARAFORMAT2 *pf = &p->g[p->depth - 1].pf;
        WORD style = PFNS_PLAIN;
        if (p->npna && p->pna[0] == L'.') style = PFNS_PERIOD;
        else if (p->npna && p->pna[0] == L')') style = (p->npnb && p->pnb[0] == L'(') ? PFNS_PARENS : PFNS_PAREN;
        pf->pf.dwMask |= PFM_NUMBERING | PFM_NUMBERINGSTART | PFM_NUMBERINGSTYLE;
        pf->pf.wNumbering = p->pntype ? p->pntype : PFN_ARABIC;
        pf->wNumberingStart = p->pnstart;
        pf->wNumberingStyle = p->pntype == PFN_BULLET ? 0 : style;
        p->pnat = 0;
    }
    if (p->depth > 0) p->depth--;
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void parse(RP *p)
{
    BOOL star = FALSE;
    while (p->i < p->n && p->ok) {
        int c = unit(p, p->i++);
        if (c == '{') {
            flush(p);
            p->skip = 0;
            if (p->over || p->depth + 1 >= MAXDEPTH) { p->over++; continue; }
            p->g[p->depth + 1] = p->g[p->depth];
            p->depth++;
            continue;
        }
        if (c == '}') {
            close_group(p);
            if (!p->depth && !p->over) break;     /* (the document's group has ended) */
            continue;
        }
        if (c == '\\') {
            char w[33];
            int wl = 0;
            BOOL has = FALSE, neg = FALSE;
            LONG arg = 0;
            if (p->i >= p->n) break;
            c = unit(p, p->i);
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {   /* a control symbol */
                p->i++;
                if (c == '\'') {
                    int h = p->i + 1 < p->n ? hexval(unit(p, p->i)) : -1, l = h >= 0 ? hexval(unit(p, p->i + 1)) : -1;
                    if (h >= 0 && l >= 0) {
                        p->i += 2;
                        if (!p->over && G(p)->dest != D_SKIP) byte(p, (BYTE)(h * 16 + l));
                    }
                } else if (c == '*') { star = TRUE; continue; }
                else if (c == '\\' || c == '{' || c == '}') emit(p, (WCHAR)c);
                else if (c == '~') emit(p, 0x00a0);
                else if (c == '-') emit(p, 0x00ad);
                else if (c == '_') emit(p, 0x2011);
                else if (c == '\r' || c == '\n') { if (!p->over && G(p)->dest == D_TEXT) { p->skip = 0; emit(p, L'\r'); } }
                star = FALSE;
                continue;
            }
            while (p->i < p->n) {
                c = unit(p, p->i);
                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) break;
                if (wl < 32) w[wl++] = (char)c;
                p->i++;
            }
            w[wl] = 0;
            if (p->i < p->n && unit(p, p->i) == '-') { neg = TRUE; p->i++; }
            while (p->i < p->n && (c = unit(p, p->i)) >= '0' && c <= '9') {
                has = TRUE;
                if (arg < 100000000) arg = arg * 10 + (c - '0');
                p->i++;
            }
            if (neg) arg = -arg;
            if (p->i < p->n && unit(p, p->i) == ' ') p->i++;   /* (the space ends the word) */
            if (is(w, "bin")) {               /* (binary data: passed over) */
                flush(p);
                p->i += arg > 0 ? (arg < p->n - p->i ? arg : p->n - p->i) : 0;
            } else word(p, w, has, arg, star);
            star = FALSE;
            continue;
        }
        star = FALSE;
        if (c == '\r' || c == '\n' || p->over) continue;
        if (c == '\t') { emit(p, L'\t'); continue; }
        if (c < 0x20) continue;
        if (G(p)->dest == D_SKIP) continue;
        if (c >= 0x80 && !p->w) byte(p, (BYTE)c);
        else emit(p, (WCHAR)c);
    }
    flush(p);
    if (p->depth > 0) p->final = p->g[p->depth > 1 ? 1 : p->depth].pf;   /* (an RTF left open) */
}

BOOL rtf_is(const void *s, LONG n, BOOL wide)
{
    static const char sig[] = "{\\rtf";
    LONG i;
    if (!s || n < 5) return FALSE;
    for (i = 0; i < 5; i++)
        if ((wide ? ((const WCHAR *)s)[i] : ((const BYTE *)s)[i]) != (BYTE)sig[i]) return FALSE;
    return TRUE;
}

/* a paragraph format the RTF set, on the paragraph whose mark is at @cp
 * (the text's end: the final paragraph's) */
static void para_set(TS *t, LONG cp, const PARAFORMAT2 *pf)
{
    DWORD m = pf->pf.dwMask, set = 0, lset;
    LONG v[NPARA];
    if (m & PFM_ALIGNMENT) para_apply(t, cp, cp, pf->pf.wAlignment);
    v[IND_START] = pf->pf.dxStartIndent;
    v[IND_RIGHT] = pf->pf.dxRightIndent;
    v[IND_OFFSET] = pf->pf.dxOffset;
    v[IND_BEFORE] = pf->dySpaceBefore;
    v[IND_AFTER] = pf->dySpaceAfter;
    v[IND_RULE] = pf->bLineSpacingRule;
    v[IND_LINE] = pf->bLineSpacingRule >= 3 ? pf->dyLineSpacing : 0;
    if (m & PFM_STARTINDENT) set |= 1 << IND_START;
    if (m & PFM_RIGHTINDENT) set |= 1 << IND_RIGHT;
    if (m & PFM_OFFSET) set |= 1 << IND_OFFSET;
    if (m & PFM_SPACEBEFORE) set |= 1 << IND_BEFORE;
    if (m & PFM_SPACEAFTER) set |= 1 << IND_AFTER;
    if (m & PFM_LINESPACING) set |= (1 << IND_RULE) | (1 << IND_LINE);
    if (set) para_apply_ind(t, cp, cp, set, v);
    if (m & PFM_TABSTOPS) {
        TABS ts;
        tabs_from(&ts, pf->pf.cTabCount, pf->pf.rgxTabs);
        para_apply_tabs(t, cp, cp, &ts);
    }
    lset = ((m & PFM_NUMBERING) ? LIST_TYPE : 0) | ((m & PFM_NUMBERINGSTART) ? LIST_START : 0)
         | ((m & PFM_NUMBERINGSTYLE) ? LIST_STYLE : 0);
    if (lset) {
        LISTFMT lf;
        memset(&lf, 0, sizeof(lf));
        list_from(&lf, &pf->pf);
        para_apply_list(t, cp, cp, lset, &lf);
    }
}

/* Replaces [a, b) with the RTF document @s (@n bytes, or UTF-16 units
 * when @wide): its text, and in rich text its formats.  One undo step
 * when @undoable.  Returns the number of characters put in, or -1 */
static LONG rtf_read(TS *t, LONG a, LONG b, const void *s, LONG n, BOOL wide, BOOL undoable)
{
    RP *p = alloc(sizeof(RP));
    LONG k, i, end;
    BOOL suspended = t->undosuspend, toend;
    if (!p) return -1;
    if (wide) p->w = s; else p->b = s;
    p->n = n;
    p->ok = TRUE;
    p->deff = -1;
    p->ansicp = 1252;
    p->fnum = -1;
    p->g[0].font = -1;
    p->g[0].uc = 1;
    p->g[0].cf.cf.cbSize = sizeof(CHARFORMAT2W);
    pard(&p->g[0]);
    p->final = p->g[0].pf;
    parse(p);
    if (b > t->len) b = t->len;
    if (a > b) a = b;
    toend = b >= t->len;
    /* (a final \par that ends the text is the text's own final mark) */
    if (toend && p->len && p->out[p->len - 1] == L'\r') {
        p->len--;
        p->npars--;
        p->final = p->pars[p->npars].pf;
    }
    if (undoable) { t->typing = FALSE; save_undo(t); }
    t->undosuspend = TRUE;                        /* (one step: the text and its formats) */
    k = p->ok ? splice(t, a, b, p->out ? p->out : L"", p->len, TRUE, FALSE) : -1;
    if (k < 0 && p->ok && a == b) k = 0;          /* (nothing put in: the final paragraph's format still) */
    if (k >= 0 && RICH(t) && (t->fmt || !k)) {
        if (k) memset(t->fmt + a, 0, k);                 /* (what the RTF does not set: the default's) */
        for (i = 0; i < p->nruns; i++) {
            LONG s0 = p->runs[i].at, e0 = i + 1 < p->nruns ? p->runs[i + 1].at : p->len;
            if (e0 > k) e0 = k;
            if (s0 < e0 && (p->runs[i].cf.cf.dwMask & FMT_MASK)) fmt_apply_cf(t, a + s0, a + e0, &p->runs[i].cf.cf);
        }
        for (i = 0; i < p->npars; i++)
            if (p->pars[i].at < k && t->text[a + p->pars[i].at] == L'\r') para_set(t, a + p->pars[i].at, &p->pars[i].pf);
        end = a + k;
        if (toend && end >= t->len) {             /* (the final paragraph: the RTF's last) */
            t->lastalign = 0;
            memset(&t->lastind, 0, sizeof(t->lastind));
            memset(&t->lasttabs, 0, sizeof(t->lasttabs));
            memset(&t->lastlist, 0, sizeof(t->lastlist));
            para_set(t, t->len, &p->final);
        }
        t->insfmt = -1;
        t->dirty = TRUE;
    }
    t->undosuspend = suspended;
    release(p->out);
    release(p->runs);
    release(p->pars);
    release(p);
    return k;
}

LONG rtf_replace(TS *t, LONG a, LONG b, const WCHAR *s, LONG n)
{
    return rtf_read(t, a, b, s ? s : L"", s ? n : 0, TRUE, TRUE);
}

/* Puts @s (@n units, or to its end when n < 0) in place of the selection
 * or (@all) of all the text, as WM_SETTEXT, EM_SETTEXTEX and EM_STREAMIN
 * do: RTF read as RTF (when @rtf), other text as text (bytes in code
 * page @cp).
 * Replacing all the text puts the caret at its start and clears the undo
 * steps unless @undoable.  Returns the number of characters put in */
LONG rtf_put(TS *t, BOOL all, const void *s, LONG n, BOOL wide, UINT cp, BOOL undoable, BOOL rtf)
{
    LONG k, a;
    if (!s) { s = L""; wide = TRUE; n = 0; }
    if (n < 0) { n = 0; if (wide) while (((const WCHAR *)s)[n]) n++; else while (((const BYTE *)s)[n]) n++; }
    if (!rtf || !rtf_is(s, n, wide)) {
        const WCHAR *w = s;
        WCHAR *conv = 0;
        if (!wide) {
            int m = n ? MultiByteToWideChar(cp, 0, s, (int)n, 0, 0) : 0;
            if (m < 0) m = 0;
            if (!(conv = alloc((m + 1) * sizeof(WCHAR)))) return 0;
            if (m) MultiByteToWideChar(cp, 0, s, (int)n, conv, m);
            w = conv;
            n = m;
        }
        if (all && !undoable) { set_text(t, w, n); k = t->len; }
        else {
            if (all) { t->anchor = 0; t->active = t->len; }
            k = replace_sel(t, w, n, undoable, FALSE);
        }
        release(conv);
        return k;
    }
    a = all ? 0 : selmin(t);
    t->typing = FALSE;
    if (all) {
        if (!undoable) clear_undo(t);
        t->insfmt = 0;
    }
    k = rtf_read(t, a, all ? t->len : selmax(t), s, n, wide, undoable);
    if (k < 0) k = 0;
    t->anchor = t->active = all ? 0 : a + k;
    t->targetx = -1;
    if (all) {
        tom_clamp(t);
        t->scrollx = t->scrolly = 0;
    }
    changed(t);
    if (all && !undoable) t->modified = FALSE;
    return k;
}

/* ---- writing (part 21): EM_STREAMOUT's SF_RTF and Microsoft.UI.Text's
 * GetText with TextSetOptions.FormatRtf.  The text of [a, b) as RTF the
 * reader above (and WordPad's) reads back: a font table of the faces it
 * uses, a colour table of its colours and highlights, each run's character
 * format in full after \plain, and each paragraph's format after \pard.
 * Characters past ASCII are \uN with '?' for readers without Unicode. */

typedef struct { char *s; LONG n, cap; BOOL bad; } WOUT;

static void w_put(WOUT *o, const char *s, LONG n)
{
    if (o->bad) return;
    if (o->n + n + 1 > o->cap) {
        LONG cap = o->cap ? o->cap : 1024;
        char *ns;
        while (cap < o->n + n + 1) cap *= 2;
        if (!(ns = alloc(cap))) { o->bad = TRUE; return; }
        if (o->s) { memcpy(ns, o->s, o->n); release(o->s); }
        o->s = ns;
        o->cap = cap;
    }
    memcpy(o->s + o->n, s, n);
    o->n += n;
    o->s[o->n] = 0;
}

static void w_str(WOUT *o, const char *s) { LONG n = 0; while (s[n]) n++; w_put(o, s, n); }

/* the space that ends a control word, where one was the last thing put */
static void w_end(WOUT *o)
{
    char c = o->n ? o->s[o->n - 1] : 0;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) w_put(o, " ", 1);
}

/* \word, or \wordN */
static void w_word(WOUT *o, const char *word, BOOL has, LONG v)
{
    char buf[16];
    int i = 0;
    unsigned long u;
    w_put(o, "\\", 1);
    w_str(o, word);
    if (!has) return;
    if (v < 0) { w_put(o, "-", 1); u = (unsigned long)(-(v + 1)) + 1; } else u = (unsigned long)v;
    do { buf[i++] = (char)('0' + u % 10); u /= 10; } while (u && i < 15);
    while (i) w_put(o, &buf[--i], 1);
}

/* text in RTF: what is special escaped, past ASCII as \uN? */
static void w_text(WOUT *o, const WCHAR *s, LONG n)
{
    LONG i;
    for (i = 0; i < n; i++) {
        WCHAR c = s[i];
        char ch = (char)c;
        if (c == L'\\' || c == L'{' || c == L'}') { w_put(o, "\\", 1); w_put(o, &ch, 1); }
        else if (c == L'\t') w_str(o, "\\tab ");
        else if (c == L'\r') w_str(o, "\\par\r\n");
        else if (c >= 0x20 && c < 0x7f) w_put(o, &ch, 1);
        else if (c < 0x20 || c == 0x7f) continue;
        else { w_word(o, "u", TRUE, (SHORT)c); w_put(o, "?", 1); }
    }
}

static BOOL same_name(const WCHAR *a, const WCHAR *b)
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

typedef struct {
    const WCHAR *faces[MAXFONTS_];
    int nfaces;
    COLORREF colors[MAXCOLORS];
    int ncolors;
} WTAB;

static int face_num(WTAB *w, const WCHAR *f)
{
    int i;
    for (i = 0; i < w->nfaces; i++) if (same_name(w->faces[i], f)) return i;
    if (w->nfaces == MAXFONTS_) return 0;
    w->faces[w->nfaces] = f;
    return w->nfaces++;
}

/* (1 up: 0 is the automatic colour) */
static int color_num(WTAB *w, COLORREF c)
{
    int i;
    c &= 0xffffff;
    for (i = 0; i < w->ncolors; i++) if (w->colors[i] == c) return i + 1;
    if (w->ncolors == MAXCOLORS - 1) return 0;
    w->colors[w->ncolors] = c;
    return ++w->ncolors;
}

/* formats @x and @y give their characters the same look (a paragraph
 * mark's format also holds its paragraph's: not compared here) */
static BOOL same_char(TS *t, int x, int y)
{
    COLORREF cx, cy;
    BOOL bx, by;
    if (x == y) return TRUE;
    if (x < 0 || y < 0) return FALSE;
    bx = fmt_back(t, x, &cx);
    by = fmt_back(t, y, &cy);
    return fmt_effects(t, x) == fmt_effects(t, y) && fmt_color(t, x, 0) == fmt_color(t, y, 0)
        && bx == by && (!bx || cx == cy) && fmt_size(t, x) == fmt_size(t, y)
        && fmt_offset(t, x) == fmt_offset(t, y) && fmt_spacing(t, x) == fmt_spacing(t, y)
        && same_name(fmt_face(t, x), fmt_face(t, y));
}

/* a run's character format, in full */
static void w_char(WOUT *o, TS *t, WTAB *w, int idx)
{
    DWORD e = fmt_effects(t, idx);
    COLORREF c;
    LONG v;
    w_word(o, "plain", FALSE, 0);
    w_word(o, "f", TRUE, face_num(w, fmt_face(t, idx)));
    v = fmt_size(t, idx) / 10;
    w_word(o, "fs", TRUE, v > 0 ? v : 20);
    if (e & CFE_BOLD) w_word(o, "b", FALSE, 0);
    if (e & CFE_ITALIC) w_word(o, "i", FALSE, 0);
    if (e & CFE_UNDERLINE) w_word(o, "ul", FALSE, 0);
    if (e & CFE_STRIKEOUT) w_word(o, "strike", FALSE, 0);
    if (e & CFE_HIDDEN) w_word(o, "v", FALSE, 0);
    if (e & CFE_PROTECTED_) w_word(o, "protect", FALSE, 0);
    if (e & CFE_ALLCAPS) w_word(o, "caps", FALSE, 0);
    if (e & CFE_SMALLCAPS) w_word(o, "scaps", FALSE, 0);
    if (e & CFE_SUPERSCRIPT) w_word(o, "super", FALSE, 0);
    else if (e & CFE_SUBSCRIPT) w_word(o, "sub", FALSE, 0);
    if (!(e & CFE_AUTOCOLOR)) w_word(o, "cf", TRUE, color_num(w, fmt_color(t, idx, 0)));
    if (fmt_back(t, idx, &c)) w_word(o, "highlight", TRUE, color_num(w, c));
    if ((v = fmt_offset(t, idx)) != 0) w_word(o, v > 0 ? "up" : "dn", TRUE, (v > 0 ? v : -v) / 10);
    if ((v = fmt_spacing(t, idx)) != 0) w_word(o, "expndtw", TRUE, v);
}

/* the format of the paragraph holding @cp */
static void w_para(WOUT *o, TS *t, LONG cp)
{
    LONG v[NPARA];
    TABS ts;
    LISTFMT lf;
    int i, al = para_align(t, cp);
    w_word(o, "pard", FALSE, 0);
    if (al == PFA_CENTER) w_word(o, "qc", FALSE, 0);
    else if (al == PFA_RIGHT) w_word(o, "qr", FALSE, 0);
    else if (al == PFA_JUSTIFY) w_word(o, "qj", FALSE, 0);
    para_indents(t, cp, v);
    if (v[IND_START] + v[IND_OFFSET]) w_word(o, "li", TRUE, v[IND_START] + v[IND_OFFSET]);
    if (v[IND_OFFSET]) w_word(o, "fi", TRUE, -v[IND_OFFSET]);
    if (v[IND_RIGHT]) w_word(o, "ri", TRUE, v[IND_RIGHT]);
    if (v[IND_BEFORE]) w_word(o, "sb", TRUE, v[IND_BEFORE]);
    if (v[IND_AFTER]) w_word(o, "sa", TRUE, v[IND_AFTER]);
    switch (v[IND_RULE]) {
    case 1: w_word(o, "sl", TRUE, 360); w_word(o, "slmult", TRUE, 1); break;
    case 2: w_word(o, "sl", TRUE, 480); w_word(o, "slmult", TRUE, 1); break;
    case 3: if (v[IND_LINE]) { w_word(o, "sl", TRUE, v[IND_LINE]); w_word(o, "slmult", TRUE, 0); } break;
    case 4: if (v[IND_LINE]) { w_word(o, "sl", TRUE, -v[IND_LINE]); w_word(o, "slmult", TRUE, 0); } break;
    case 5: if (v[IND_LINE]) { w_word(o, "sl", TRUE, v[IND_LINE] * 12); w_word(o, "slmult", TRUE, 1); } break;
    }
    para_tabs(t, cp, &ts);
    for (i = 0; i < ts.n; i++) {
        static const char *const leaders[] = { 0, "tldot", "tlhyph", "tlul", "tlth", "tleq" };
        static const char *const aligns[] = { 0, "tqc", "tqr", "tqdec" };
        LONG pos = ts.pos[i] & 0x00ffffff;
        unsigned a = (ts.pos[i] >> 24) & 15, l = ((DWORD)ts.pos[i] >> 28) & 15;
        if (l && l <= 5) w_word(o, leaders[l], FALSE, 0);
        if (a == 4) { w_word(o, "tb", TRUE, pos); continue; }
        if (a && a <= 3) w_word(o, aligns[a], FALSE, 0);
        w_word(o, "tx", TRUE, pos);
    }
    para_list(t, cp, &lf);
    if (lf.type) {
        w_str(o, "{\\*");
        w_word(o, "pn", FALSE, 0);
        if (lf.type == PFN_BULLET) {
            w_word(o, "pnlvlblt", FALSE, 0);
            if (lf.tab) w_word(o, "pnindent", TRUE, lf.tab);
            w_str(o, "{\\pntxtb\\u8226?}}");
        } else {
            static const char *const kinds[] = { "pndec", "pndec", "pndec", "pnlcltr", "pnucltr", "pnlcrm", "pnucrm" };
            WORD st = lf.style & 0xff00;
            w_word(o, "pnlvlbody", FALSE, 0);
            w_word(o, kinds[lf.type <= PFN_UCROMAN ? lf.type : PFN_ARABIC], FALSE, 0);
            w_word(o, "pnstart", TRUE, lf.start ? lf.start : 1);
            if (lf.tab) w_word(o, "pnindent", TRUE, lf.tab);
            if (st == PFNS_PARENS) w_str(o, "{\\pntxtb (}");
            if (st == PFNS_PAREN || st == PFNS_PARENS) w_str(o, "{\\pntxta )}");
            else if (st == PFNS_PERIOD) w_str(o, "{\\pntxta .}");
            w_str(o, "}");
        }
    }
}

/* [a, b) as RTF: a string of @*n bytes (release()d by the caller), or null */
char *rtf_write(TS *t, LONG a, LONG b, LONG *n)
{
    WOUT body, o;
    WTAB *w = alloc(sizeof(WTAB));
    LONG i, run;
    int prev = -1;
    BOOL rich = RICH(t) && t->fmt;
    memset(&body, 0, sizeof(body));
    memset(&o, 0, sizeof(o));
    if (n) *n = 0;
    if (!w) return 0;
    memset(w, 0, sizeof(*w));
    if (a > b) { LONG x = a; a = b; b = x; }
    if (a < 0) a = 0;
    if (b > t->len) b = t->len;
    face_num(w, fmt_face(t, 0));                  /* (\f0: the default's, \deff0) */
    w_str(&body, "\\uc1");
    for (i = a, run = a; i < b; i++) {
        BOOL start = i == a || t->text[i - 1] == L'\r';
        int idx = rich ? fmt_at(t, i) : 0;
        BOOL look = same_char(t, idx, prev);
        if (!start && look) continue;
        w_text(&body, t->text + run, i - run);
        run = i;
        if (start) w_para(&body, t, i);
        if (!look) w_char(&body, t, w, prev = idx);
        w_end(&body);
    }
    if (a == b) {                                 /* (nothing: the paragraph's and the insertion's formats) */
        w_para(&body, t, a);
        w_char(&body, t, w, rich ? fmt_insertion(t, a, a) : 0);
        w_end(&body);
    }
    w_text(&body, t->text + run, b - run);
    w_str(&o, "{\\rtf1\\ansi\\ansicpg1252\\deff0\\nouicompat{\\fonttbl");
    for (i = 0; i < w->nfaces; i++) {
        w_str(&o, "{");
        w_word(&o, "f", TRUE, i);
        w_str(&o, "\\fnil\\fcharset0 ");
        for (run = 0; run < 31 && w->faces[i][run]; run++) ;
        w_text(&o, w->faces[i], run);
        w_str(&o, ";}");
    }
    w_str(&o, "}\r\n");
    if (w->ncolors) {
        w_str(&o, "{\\colortbl ;");
        for (i = 0; i < w->ncolors; i++) {
            w_word(&o, "red", TRUE, GetRValue(w->colors[i]));
            w_word(&o, "green", TRUE, GetGValue(w->colors[i]));
            w_word(&o, "blue", TRUE, GetBValue(w->colors[i]));
            w_str(&o, ";");
        }
        w_str(&o, "}\r\n");
    }
    if (body.s) w_put(&o, body.s, body.n);
    w_str(&o, "}\r\n");
    release(body.s);
    release(w);
    if (body.bad || o.bad) { release(o.s); return 0; }
    if (n) *n = o.n;
    return o.s;
}

/* [a, b) as plain text for EM_STREAMOUT's SF_TEXT: each paragraph mark
 * as CR LF, UTF-16 when @wide or else bytes in code page @cp.  @*n bytes
 * (release()d by the caller), or null */
char *text_write(TS *t, LONG a, LONG b, BOOL wide, UINT cp, LONG *n)
{
    WCHAR *w;
    LONG i, k = 0;
    char *s;
    if (n) *n = 0;
    if (a > b) { LONG x = a; a = b; b = x; }
    if (a < 0) a = 0;
    if (b > t->len) b = t->len;
    if (!(w = alloc((2 * (b - a) + 1) * sizeof(WCHAR)))) return 0;
    for (i = a; i < b; i++) {
        w[k++] = t->text[i];
        if (t->text[i] == L'\r') w[k++] = L'\n';
    }
    if (wide) {
        if (n) *n = k * (LONG)sizeof(WCHAR);
        return (char *)w;
    }
    i = k ? WideCharToMultiByte(cp, 0, w, (int)k, 0, 0, 0, 0) : 0;
    if (i < 0) i = 0;
    if ((s = alloc(i + 1)) != 0) {
        if (i) WideCharToMultiByte(cp, 0, w, (int)k, s, (int)i, 0, 0);
        s[i] = 0;
        if (n) *n = i;
    }
    release(w);
    return s;
}
