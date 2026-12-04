/* tsint.h — the windowless Rich Edit's object, shared by textserv.c (the
 * text services) and tom.c (the Text Object Model over the same text) */
#pragma once
#include <novatextserv.h>
#include <winstring.h>

void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);

#define UNDO_MAX    100
#define FR_DOWN_       1                          /* EM_FINDTEXT's flags */
#define FR_WHOLEWORD_  2
#define FR_MATCHCASE_  4
#define ENM_SCROLL_    0x00000004                 /* EN_HSCROLL and EN_VSCROLL */
#define SPI_GETWHEELSCROLLLINES_ 0x0068
#define CFE_LINK_ 0x00000020
#define CFM_LINK_ 0x00000020
#define ENM_LINK_ 0x04000000
#define EN_LINK_ 0x070b
#define EM_GETAUTOURLDETECT_ (WM_USER + 92)
#define CFE_PROTECTED_ 0x00000010                /* text the user's edits ask the host about first */
#define CFM_PROTECTED_ 0x00000010
#define ENM_PROTECTED_ 0x00200000
#define EN_PROTECTED_  0x0704
#define DEFAULT_MAX 32767                         /* Rich Edit's text limit until EM_EXLIMITTEXT */

/* a paragraph's indents in twips (XAML text input, part 8): the first
 * line's from the left (start), the right's, and the other lines' from the
 * first's (offset), as PARAFORMAT's; and its spacing (part 10): the space
 * before and after it in twips, and its lines' spacing, PARAFORMAT2's
 * bLineSpacingRule (0-5) and dyLineSpacing; set: which of them are its own
 * (IND_ bits), the rest being the default paragraph format's */
#define IND_START  0
#define IND_RIGHT  1
#define IND_OFFSET 2
#define IND_BEFORE 3
#define IND_AFTER  4
#define IND_RULE   5
#define IND_LINE   6
#define NPARA      7
#define IND_ALL    ((1u << NPARA) - 1)
typedef struct { BYTE set; LONG v[NPARA]; } INDENTS;
/* a paragraph's tab stops (XAML text input, part 12): PARAFORMAT's
 * rgxTabs, n of them in order, each its position in twips in the low 24
 * bits, its alignment in bits 24-27 (left, centred, right, decimal, part
 * 13, or bar: a line drawn, no tab goes to it, part 14) and its leader in
 * 28-31 (none, dots, dashes, a line, a thick line, a double line, drawn in
 * the tab's gap, part 14); set: its own, else the default paragraph
 * format's (TS.deftabs, and past its last stop every TS.tabstop) */
typedef struct { BYTE set, n; LONG pos[MAX_TAB_STOPS]; } TABS;
#define TAB_POS(v) ((v) & 0x00ffffff)
/* a paragraph's list (XAML text input, part 15): PARAFORMAT's wNumbering
 * (@type: 0 none, PFN_BULLET, PFN_ARABIC, PFN_LCLETTER, PFN_UCLETTER,
 * PFN_LCROMAN, PFN_UCROMAN), wNumberingStart, wNumberingStyle (PFNS_) and
 * wNumberingTab (twips); set: its own, else the default paragraph
 * format's (TS.deflist) */
typedef struct { BYTE set, type; WORD style; LONG start, tab; } LISTFMT;
#define LIST_TYPE  1
#define LIST_START 2
#define LIST_STYLE 4
#define LIST_TAB   8
#define LIST_ALL   15
typedef struct { WCHAR *text; BYTE *fmt; LONG len, anchor, active; int lastalign; INDENTS lastind; TABS lasttabs; LISTFMT lastlist; } SNAP;
/* a character format of rich text (runs.c): the default's properties that
 * it sets (mask: CFM_BOLD, CFM_ITALIC, CFM_UNDERLINE, CFM_STRIKEOUT,
 * CFM_COLOR, CFM_SIZE, CFM_FACE, CFM_BACKCOLOR) and their values (CFE_
 * bits, the same as the CFM_ ones; the size in twips, the face's name, the
 * highlight behind the text; part 18: CFM_OFFSET's yOffset, how far
 * above the baseline in twips, and CFM_SPACING's sSpacing, the room after
 * each character in twips); on a paragraph mark,
 * also its paragraph's alignment (PFA_, 0: the default's), indents, tab
 * stops and list */
typedef struct { DWORD mask, effects; COLORREF color, back; LONG size, offset, spacing; WCHAR face[32]; int align; INDENTS ind; TABS tabs; LISTFMT list; } RUNFMT;
#define MAXFMT 255
#define FMT_MASK (CFM_BOLD | CFM_ITALIC | CFM_UNDERLINE | CFM_STRIKEOUT | CFM_COLOR | CFM_SIZE | CFM_FACE | CFM_BACKCOLOR | CFM_SUBSCRIPT | CFM_SMALLCAPS | CFM_ALLCAPS | CFM_HIDDEN | CFM_OFFSET | CFM_SPACING | CFM_LINK_ | CFM_PROTECTED_)
#define FMT_FX (CFE_BOLD | CFE_ITALIC | CFE_UNDERLINE | CFE_STRIKEOUT | CFE_SUBSCRIPT | CFE_SUPERSCRIPT | CFE_SMALLCAPS | CFE_ALLCAPS | CFE_HIDDEN | CFE_LINK_ | CFE_PROTECTED_)   /* (the on-or-off effects) */
/* the properties a CHARFORMAT carries: the highlight only in a CHARFORMAT2's */
#define CF_MASK(cf) ((cf)->dwMask & FMT_MASK & ((cf)->cbSize >= sizeof(CHARFORMAT2W) ? ~0u : ~(DWORD)(CFM_BACKCOLOR | CFM_SPACING)))
/* a laid-out line: [start, start+len), drawn @shift right (its indent and
 * alignment); @pad: its indents' width; @y its top from the text's, @h its
 * height and @asc its baseline from its top: its tallest font's (XAML text
 * input, part 9: fonts of their own sizes); @lead and @trail: the space
 * above and below it that is its own (part 10: its paragraph's space before
 * and after, and its line spacing's beyond its height); @list: the room
 * its paragraph's list marker takes before its text (part 15; 0: not in a
 * list) and @mark, on a list paragraph's first line, 1 + the number its
 * marker shows (0: it shows none) */
typedef struct { LONG start, len, width, shift, pad, y, h, asc, lead, trail, list, mark; } LINE;
/* a font rich text's formats use (runs.c): bold 1 and italic 2 (@bi), the
 * size in twips and the face; @h and @asc its height and ascent in pixels
 * once measured (0: not yet).  Font key 0 is always the default format's.
 * @script (part 16): 1 superscript, 2 subscript, its size two thirds of
 * the text's, drawn fmt_rise() pixels above (below) the baseline. */
#define MAXFONTS 16
typedef struct { BYTE bi, script; LONG size; WCHAR face[32]; LONG h, asc; } FONTKEY;

typedef struct TS {
    IUnknown inner;                               /* the object's own IUnknown (aggregation) */
    ITextServices2 iface;
    LONG ref;
    IUnknown *outer;
    ITextHost *host;                              /* not AddRef'd, as Windows' isn't */
    WCHAR *text;
    BYTE *fmt;                                    /* each character's format (runs.c), an index into fmts */
    LONG len, cap;
    LONG anchor, active;                          /* the selection: active end has the caret */
    DWORD bits;                                   /* TXTBIT_* from the host */
    DWORD maxlen, mask, options, editstyle, langopts, textmode;
    WCHAR pwch;                                   /* the password character */
    BOOL modified, focus, inplace, dragging, typing, caret;
    SNAP undo[UNDO_MAX], redo[UNDO_MAX];
    int nundo, nredo, undolimit;
    CHARFORMAT2W cf;                              /* the default character format */
    HFONT font;
    LONG lineh, ascent;
    LINE *lines;
    int nlines, linecap;
    LONG layoutw;                                 /* the width laid out for (0: no wrap) */
    LONG alignw;                                  /* the width lines were aligned in */
    BOOL aligned;                                 /* a line is centred or right-aligned */
    BOOL dirty;
    LONG scrollx, scrolly;
    LONG targetx;                                 /* Up and Down keep to this x */
    RECT client;
    HDC drawdc, memdc;
    int mono;                                     /* TxDrawD2D's passes: 1 colour on black, 2 all white */
    /* the Text Object Model (tom.c) */
    ITextDocument2 doc;                           /* (QueryInterface on the text services) */
    IRichEditOle_ reole;                          /* (EM_GETOLEINTERFACE) */
    struct RANGE *ranges;                         /* the live ranges, which follow edits */
    struct RANGE *selobj;                         /* the selection's object, made when asked */
    LONG frozen;                                  /* ITextDocument::Freeze count: no drawing */
    BOOL undooff, undosuspend;                    /* Undo(tomFalse), Undo(tomSuspend) */
    float tabstop;                                /* the default tab stops' interval in points (ITextDocument's) */
    LONG carettype, notifymode, typography;
    const void *wdoc;                             /* Microsoft.UI.Text's ITextDocument (winrtdoc.c) */
    /* DirectWrite's fonts (dwtext.c), when the host gives them (IProvideFontInfo) */
    void *fontinfo;                               /* (the host's, held without a reference, as the host) */
    BOOL fontinfo_asked;
    IUnknown *face;                               /* the default format's IDWriteFontFace, or none: GDI */
    float emsize;                                 /* its size in pixels */
    /* rich text's character formats (runs.c) */
    RUNFMT fmts[MAXFMT];                          /* (fmts[0]: the default's, nothing set) */
    int nfmts;
    int insfmt;                                   /* the format typing at the caret takes, or -1 */
    DWORD accels;                                 /* the formatting keys allowed (EM_SETFORMATACCELERATORS) */
    FONTKEY fkeys[MAXFONTS];                      /* the fonts in use, by key (XAML text input, part 9) */
    int nfkeys;
    BYTE keyof[MAXFMT];                           /* each format's font key + 1 (0: not yet found) */
    BYTE smallof[MAXFMT];                         /* (part 17) its small capitals' font key + 1 (0: not yet found) */
    HFONT fonts[MAXFONTS];                        /* GDI's fonts by key */
    IUnknown *faces[MAXFONTS];                    /* DirectWrite's faces by key */
    LONG careth;                                  /* the caret's height as made */
    /* the context menu (XAML text input, part 6) */
    IRichEditOleCallback_ *olecb;                 /* EM_SETOLECALLBACK's, held */
    DWORD touchopts;                              /* EM_SETTOUCHOPTIONS' (RTO_DISABLECONTEXTMENU) */
    /* paragraph alignment (runs.c; XAML text input, part 7) */
    int defalign;                                 /* the default paragraph format's (PFA_), the host's or SPF_SETDEFAULT's */
    int lastalign;                                /* the final paragraph's, or (plain text) every paragraph's; 0: the default */
    /* paragraph indents (runs.c; XAML text input, part 8) */
    LONG defind[NPARA];                           /* the default paragraph format's (twips, IND_) */
    INDENTS lastind;                              /* the final paragraph's, or (plain text) every paragraph's */
    TABS deftabs;                                 /* the default paragraph format's tab stops (part 12) */
    TABS lasttabs;                                /* the final paragraph's, or (plain text) every paragraph's */
    LISTFMT deflist;                              /* the default paragraph format's list (part 15) */
    LISTFMT lastlist;                             /* the final paragraph's, or (plain text) every paragraph's */
    LONG leadp, leadx;                            /* (layout: the paragraph at leadp's list room, while it is laid out) */
    LONG texth;                                   /* the laid-out text's height, its spacing's with it (part 10) */
    /* links (EM_AUTOURLDETECT; the Rich Edit window, part 2) */
    LONG urls;                                    /* EM_AUTOURLDETECT's wParam: 0 off */
    LONG *links;                                  /* the URLs found in the text: [start, end) pairs */
    int nlinks, linkcap;
    /* protected text (CFE_PROTECTED): the message being handled while it
     * is one of the user's edits (the keys, the clipboard's, EM_REPLACESEL),
     * which asks the host (EN_PROTECTED) before it changes any */
    UINT emsg;                                    /* 0: none */
    WPARAM ewp;
    LPARAM elp;
} TS;

#define FROM_IFACE(p) ((TS *)((char *)(p) - __builtin_offsetof(TS, iface)))
#define FROM_INNER(p) ((TS *)((char *)(p) - __builtin_offsetof(TS, inner)))


#define HOST(t) ((t)->host->lpVtbl)

static inline LONG selmin(TS *t) { return t->anchor < t->active ? t->anchor : t->active; }
static inline LONG selmax(TS *t) { return t->anchor < t->active ? t->active : t->anchor; }

/* textserv.c */
void *alloc(SIZE_T n);
void release(void *p);
void ensure_layout(TS *t);
int line_of(TS *t, LONG cp);
LONG x_of(TS *t, LONG cp);
LONG cp_at_x(TS *t, int l, LONG x);
LONG hit(TS *t, LONG x, LONG y);
void client_rect(TS *t, RECT *rc);
void scroll_to(TS *t, LONG cp);
void redraw(TS *t);
void selection_changed(TS *t);
void set_sel(TS *t, LONG anchor, LONG active);
void changed(TS *t);
BOOL undo_redo(TS *t, BOOL redo);
void save_undo(TS *t);
void set_default_format(TS *t, const CHARFORMATW *cf);
void measure(TS *t, HDC dc, LONG start, LONG n, int *dx, SIZE *sz);
void clear_undo(TS *t);
LONG splice(TS *t, LONG a, LONG b, const WCHAR *s, LONG n, BOOL undoable, BOOL typed);
LONG replace_sel(TS *t, const WCHAR *s, LONG n, BOOL undoable, BOOL typed);
void set_text(TS *t, const WCHAR *s, LONG n);
BOOL is_word(WCHAR c);
BOOL copy_range(TS *t, LONG a, LONG b);
BOOL can_paste(TS *t);
WCHAR *clipboard_text(TS *t);
HWND host_window(TS *t);
/* WinUIEdit's requests to the host: a cut, copy or paste the user asked for
 * (data: a bool the host sets when it handled it) */
#define EN_PASTEREQUESTED_  0x0730
#define EN_COPYREQUESTED_   0x0731
#define EN_CUTREQUESTED_    0x0732
BOOL host_handles(TS *t, DWORD code);

/* dwtext.c */
void dw_refresh(TS *t);
void dw_free(TS *t);
BOOL dw_measure(TS *t, int key, const WCHAR *s, LONG n, int *dx, SIZE *sz);
HRESULT dw_draw(TS *t, void *rt, const RECT *rc, BOOL opaque);
IUnknown *dw_face(TS *t, int key);                /* the face of a font key (fmt_key), or null */
BOOL dw_metrics(TS *t, int key, LONG *h, LONG *asc);   /* its height and ascent, when the host's faces are used */
float dw_emsize(TS *t, int key);                  /* its size in pixels */

/* tom.c */
void tom_init(TS *t);
void tom_free(TS *t);
HRESULT tom_qi(TS *t, REFIID iid, void **out);
void tom_edited(TS *t, LONG a, LONG b, LONG k);   /* [a, b) became k characters */
void tom_clamp(TS *t);                            /* the text was replaced */

/* winrtdoc.c */
void *wdoc_qi(TS *t, REFIID iid);                 /* the Windows Runtime document, or null */
HRESULT make_hstring(const WCHAR *s, UINT32 n, HSTRING *out);
BSTR hstring_bstr(HSTRING h);                     /* (for TOM) */

/* winrtfmt.c */
HRESULT wfmt_wrap(void *tomfont, void **out);     /* Microsoft.UI.Text's ITextCharacterFormat over a TOM font */
void *wfmt_tom(void *format);                     /* the TOM font of one of ours, or null */
HRESULT wpara_wrap(void *tompara, void **out);    /* Microsoft.UI.Text's ITextParagraphFormat over a TOM paragraph */
void *wpara_tom(void *format);                    /* the TOM paragraph of one of ours, or null */

TS *tom_range_ts(ITextRange2 *r);                 /* a range's text services (null once gone, or not ours) */

/* tomfmt.c */
HRESULT tom_format(BOOL font, ITextRange2 *range, void **out);   /* a range's ITextFont2 (or ITextPara2) */
HRESULT tom_set_font(ITextRange2 *range, void *font);            /* ITextRange::SetFont */
HRESULT tom_set_para(ITextRange2 *range, void *para);            /* ITextRange::SetPara */

/* runs.c */
#define RICH(t) (((t)->bits & TXTBIT_RICHTEXT) != 0)
BOOL fmt_reserve(TS *t, LONG cap);                /* the formats' room, as the text's */
int fmt_at(TS *t, LONG cp);
int fmt_insertion(TS *t, LONG a, LONG b);         /* what text put in place of [a, b) takes */
int fmt_key(TS *t, int idx);                      /* its font's key (TS.fkeys; 0: the default's) */
LONG fmt_size(TS *t, int idx);                    /* its size in twips, the default's under it */
const WCHAR *fmt_face(TS *t, int idx);            /* its face's name, the default's under it */
void fmt_metrics(TS *t, HDC dc, int key, LONG *h, LONG *asc);   /* a font key's height and ascent in pixels */
LONG fmt_rise(TS *t, int key);
int char_key(TS *t, LONG cp);
BOOL hidden(TS *t, LONG cp);                   /* (part 19: rich text's hidden character, none shown) */
LONG fmt_offset(TS *t, int idx);
LONG fmt_spacing(TS *t, int idx);
LONG fmt_lift(TS *t, int idx);
LONG fmt_gap(TS *t, int idx);
WCHAR shown(TS *t, LONG i);                    /* how far its baseline is above the line's (part 16: a superscript's; a subscript's below)  */
DWORD fmt_effects(TS *t, int idx);                /* its CFE_ bits, the default's under it */
COLORREF fmt_color(TS *t, int idx, COLORREF autocolor);
BOOL fmt_back(TS *t, int idx, COLORREF *c);   /* FALSE: no highlight (automatic) */
BOOL fmt_apply(TS *t, LONG a, LONG b, DWORD mask, DWORD effects, COLORREF color);
BOOL fmt_apply_cf(TS *t, LONG a, LONG b, const CHARFORMATW *cf);   /* (the size and face too: cf's dwMask) */
void fmt_query(TS *t, LONG a, LONG b, CHARFORMAT2W *out);   /* dwMask: what is the same over [a, b) */
BOOL fmt_toggle(TS *t, DWORD effect);             /* Ctrl+B, Ctrl+I, Ctrl+U */
HFONT fmt_font(TS *t, int key);
void fmt_free_fonts(TS *t);
/* paragraphs' alignment (PFA_LEFT, PFA_RIGHT, PFA_CENTER, PFA_JUSTIFY) */
int para_align(TS *t, LONG cp);                   /* that of the paragraph holding @cp */
int para_own(TS *t, LONG cp);                     /* its own (0: the default's) */
int para_query(TS *t, LONG a, LONG b);            /* that of the paragraphs [a, b) touches, or 0 when they differ */
BOOL para_apply(TS *t, LONG a, LONG b, int align);
int fmt_with_align(TS *t, int idx, int align);    /* format @idx as a paragraph mark aligned @align */
void para_refresh(TS *t);                         /* the host's default paragraph format (TxGetParaFormat) */
/* paragraphs' indents and spacing (by IND_) */
int fmt_with_para(TS *t, int idx, LONG cp);       /* format @idx as a mark of the paragraph holding @cp's format */
void para_indents(TS *t, LONG cp, LONG v[NPARA]);     /* those of the paragraph holding @cp */
DWORD para_query_ind(TS *t, LONG a, LONG b, LONG v[NPARA]);   /* those of the paragraphs [a, b) touches: IND_ bits of those the same */
BOOL para_apply_ind(TS *t, LONG a, LONG b, DWORD set, const LONG v[NPARA]);   /* set those @set (IND_ bits) names */
/* paragraphs' tab stops (XAML text input, part 12) */
void para_tabs(TS *t, LONG cp, TABS *out);        /* those of the paragraph holding @cp (its own or the default's) */
BOOL para_query_tabs(TS *t, LONG a, LONG b, TABS *out);   /* those of the paragraphs [a, b) touches: FALSE where they differ */
BOOL para_apply_tabs(TS *t, LONG a, LONG b, const TABS *tabs);
/* the first stop past @x, both in pixels from the paragraph's left, its
 * alignment (1 centred, 2 right, 3 decimal; else 0, a left one) and (when
 * @leader) its leader (1 dots, 2 dashes, 3 a line, 4 a thick line, 5 a
 * double line); bar stops are passed over (part 14) */
LONG tab_next(TS *t, const TABS *tabs, LONG x, int *align, int *leader);
void tabs_from(TABS *out, LONG n, const LONG *v);   /* PARAFORMAT's cTabCount and rgxTabs as a paragraph's own */
/* underline and strikethrough of a run in font @key on the baseline @base */
void fmt_decorate(TS *t, int key, DWORD effects, LONG x0, LONG x1, LONG base, void (*bar)(void *, LONG, LONG, LONG, LONG), void *ctx);
/* (textserv.c, part 14) tab @i of the line at @start's leader over the gap
 * it leaves, and the bar stops of that line's paragraph, each as @bar fills */
void tab_leader(TS *t, int key, LONG start, LONG i, const int *dx, LONG x0, LONG base, void (*bar)(void *, LONG, LONG, LONG, LONG), void *ctx);
void tab_bars(TS *t, LONG start, LONG x0, LONG y, LONG h, void (*bar)(void *, LONG, LONG, LONG, LONG), void *ctx);
int line_at_y(TS *t, LONG y);
/* paragraphs' lists (XAML text input, part 15) */
void para_list(TS *t, LONG cp, LISTFMT *out);     /* that of the paragraph holding @cp (its own or the default's) */
DWORD para_query_list(TS *t, LONG a, LONG b, LISTFMT *out);   /* that of the paragraphs [a, b) touches: LIST_ bits of what is the same */
BOOL para_apply_list(TS *t, LONG a, LONG b, DWORD set, const LISTFMT *v);   /* set what @set (LIST_ bits) names */
void list_from(LISTFMT *out, const PARAFORMAT *pf);   /* (its PFM_NUMBERING* fields: PARAFORMAT2's the rest) */
int list_text(const LISTFMT *l, LONG n, WCHAR *buf);   /* the marker of number @n, at most 15 characters */
/* (textserv.c) line @l's list marker: its text (16 characters of room)
 * and the format it is drawn in, or 0 when the line shows none */
int line_marker(TS *t, int l, WCHAR *buf, int *fmt);                     /* (textserv.c) the line at @y from the text's top */

/* rtf.c (XAML text input, part 20) */
BOOL rtf_is(const void *s, LONG n, BOOL wide);    /* @s begins "{\rtf" */
/* @s (@n units, or to its end when n < 0; UTF-16 when @wide, else bytes,
 * text in code page @cp) in place of the selection or (@all) all the
 * text, RTF read as RTF when @rtf; the number of characters put in */
LONG rtf_put(TS *t, BOOL all, const void *s, LONG n, BOOL wide, UINT cp, BOOL undoable, BOOL rtf);
/* the RTF @s (@n UTF-16 units) in place of [a, b), one undo step: the
 * number of characters put in, or -1 when nothing changed */
LONG rtf_replace(TS *t, LONG a, LONG b, const WCHAR *s, LONG n);
char *rtf_write(TS *t, LONG a, LONG b, LONG *n);   /* (part 21) [a, b) as RTF: @*n bytes, release()d by the caller */
char *text_write(TS *t, LONG a, LONG b, BOOL wide, UINT cp, LONG *n);   /* as EM_STREAMOUT's SF_TEXT */
HRESULT tom_set_rtf(ITextRange2 *range, const WCHAR *s, LONG n);   /* (tom.c) a range's text from RTF, as SetText */
