/*
 * metafile.c — enhanced metafiles (EMF) and Windows metafiles (WMF)
 *
 * Recording.  CreateEnhMetaFile and CreateMetaFile make a memory DC whose
 * surface is a 32-bit DIB section the picture's size (the frame given, in
 * the reference DC's pixels; without one the screen's, or 2048 pixels
 * square for a Windows metafile), whose pixels start as "nothing drawn"
 * (white with an alpha of 0, which no drawing call writes: gdi32 writes
 * its pixels opaque).  Programs draw on it with everything gdi32 draws.
 * Closing it keeps the part that was drawn on as a picture: an EMF of one
 * EMR_STRETCHDIBITS (or EMR_ALPHABLEND, its undrawn pixels transparent),
 * or a WMF of META_DIBSTRETCHBLT (a mask blitted SRCAND, then the picture
 * SRCPAINT, where some was not drawn on), after the program's map mode,
 * window origin and extent.  So a metafile is a picture of what was drawn,
 * at the reference device's resolution, not the calls that drew it: it
 * plays back the same, in NovaOS or on Windows, and scales as a bitmap.
 *
 * Playing.  PlayEnhMetaFile, EnumEnhMetaFile and PlayEnhMetaFileRecord
 * play an EMF made anywhere: its pictures (EMR_STRETCHDIBITS,
 * EMR_ALPHABLEND, EMR_BITBLT, EMR_STRETCHBLT, EMR_SETDIBITSTODEVICE) and
 * its common drawing (lines, rectangles, ellipses, polygons and polylines,
 * Bezier curves, pens, brushes, fonts and text, colours, save and restore,
 * map modes with the window and viewport), mapped from its frame into
 * the rectangle given.  Other records are passed over.  PlayMetaFile does
 * the same for a WMF's records, mapped through the target DC's map mode
 * and viewport extent, which gdi32 keeps here for it (gdi32 itself draws
 * in MM_TEXT only).
 *
 * The rest: GetEnhMetaFileBits/SetEnhMetaFileBits, GetMetaFileBitsEx/
 * SetMetaFileBitsEx, the file readers and Copy*, GetEnhMetaFileHeader and
 * its description, and GetWinMetaFileBits/SetWinMetaFileBits, which
 * convert by playing one kind into a picture of the other.
 */
#define NOVA_BUILD_GDI32
#include "gdi_int.h"

GDIAPI BOOL PolyBezier(HDC h, const POINT *p, DWORD n);
GDIAPI BOOL PolyPolygon(HDC h, const POINT *pt, const INT *counts, int n);
GDIAPI HBRUSH CreateBrushIndirect(const LOGBRUSH *lb);
GDIAPI int SetROP2(HDC h, int m);
GDIAPI int SetPolyFillMode(HDC h, int m);
GDIAPI BOOL DeleteEnhMetaFile(HANDLE h);
GDIAPI BOOL DeleteMetaFile(HANDLE h);

#define OBJ_PEN_ 1
#define OBJ_BRUSH_ 2
#define OBJ_FONT_ 6
#define NOTHING 0x00FFFFFFu          /* a recording surface's undrawn pixel */
#define EMF_SIG 0x464D4520u          /* " EMF" */
#define MF_MAGIC 0x4D46564Eu         /* a metafile handle's */
#define MAXREC 8                     /* recordings at once */
#define MAXSIDE 4096                 /* a recording surface's largest side */

typedef struct { LONG l, t, r, b; } RL;

typedef struct {
    DWORD magic;
    int wmf;                         /* 0 an EMF, 1 a WMF */
    UINT n;
    BYTE *bytes;
} MF;

typedef struct {
    HDC dc;
    HBITMAP bmp, old;
    DWORD *bits;
    int w, h, wmf;
    int ox, oy;                      /* (EMF) the frame's top left, in reference pixels */
    int has_frame;
    RL frame;                        /* (EMF) .01 mm */
    int devw, devh, devmmw, devmmh;  /* the reference device: pixels and millimetres */
    WCHAR file[260];
    WCHAR desc[128];
    int ndesc;                       /* characters, both strings and their NULs */
    int map, worg_set, wext_set;     /* (WMF) the program's map mode, window origin and extent */
    POINT worg;
    SIZE wext;
} REC;

static REC g_rec[MAXREC];

static REC *rec_of(HDC h)
{
    for (int i = 0; i < MAXREC; i++) if (h && g_rec[i].dc == h) return &g_rec[i];
    return NULL;
}

/* -----------------------------------------------------------------------
 * The map mode and extents of DCs that are played onto (gdi32 draws in
 * MM_TEXT; a Windows metafile is scaled by them, as programs set them up
 * before PlayMetaFile)
 * ----------------------------------------------------------------------- */
#define MAXMAP 32
typedef struct { HDC dc; int map; SIZE vext, wext; int vset, wset; } MAPST;
static MAPST g_map[MAXMAP];
static int g_map_next;

static MAPST *map_of(HDC h, int make)
{
    for (int i = 0; i < MAXMAP; i++) if (g_map[i].dc == h) return &g_map[i];
    if (!make || !h) return NULL;
    MAPST *m = &g_map[g_map_next++ % MAXMAP];
    memset(m, 0, sizeof(*m));
    m->dc = h; m->map = 1;
    return m;
}

void mf_set_map(HDC h, int mode)
{
    REC *r = rec_of(h);
    if (r) { r->map = mode; return; }
    MAPST *m = map_of(h, mode != 1);
    if (m) m->map = mode;
}

void mf_set_wext(HDC h, int x, int y)
{
    REC *r = rec_of(h);
    if (r) { r->wext.cx = x; r->wext.cy = y; r->wext_set = 1; return; }
    MAPST *m = map_of(h, 1);
    if (m) { m->wext.cx = x; m->wext.cy = y; m->wset = 1; }
}

void mf_set_vext(HDC h, int x, int y)
{
    if (rec_of(h)) return;
    MAPST *m = map_of(h, 1);
    if (m) { m->vext.cx = x; m->vext.cy = y; m->vset = 1; }
}

void mf_set_worg(HDC h, int x, int y)
{
    REC *r = rec_of(h);
    if (r) { r->worg.x = x; r->worg.y = y; r->worg_set = 1; }
}

void mf_dc_gone(HDC h)
{
    MAPST *m = map_of(h, 0);
    if (m) m->dc = 0;
}

/* gdi32's DeleteDC: a recording deleted without being closed */
void mf_dc_deleted(HDC h)
{
    mf_dc_gone(h);
    REC *r = rec_of(h);
    if (!r) return;
    HBITMAP bmp = r->bmp;
    HGDIOBJ old = r->old;
    memset(r, 0, sizeof(*r));
    SelectObject(h, old);
    DeleteObject(bmp);
}


/* -----------------------------------------------------------------------
 * Handles and bytes
 * ----------------------------------------------------------------------- */
static void *alloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1); }
static void release(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

static MF *mf_of(HANDLE h, int wmf)
{
    MF *m = (MF *)h;
    if (!m || m->magic != MF_MAGIC || m->wmf != wmf) { SetLastError(ERROR_INVALID_HANDLE); return NULL; }
    return m;
}

static HANDLE mf_new(int wmf, const BYTE *bytes, UINT n)
{
    MF *m = alloc(sizeof(MF));
    BYTE *b = alloc(n);
    if (!m || !b) { release(m); release(b); SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    memcpy(b, bytes, n);
    m->magic = MF_MAGIC; m->wmf = wmf; m->n = n; m->bytes = b;
    return (HANDLE)m;
}

static BOOL emf_valid(const BYTE *b, UINT n)
{
    return b && n >= 88 && *(const DWORD *)b == 1 && *(const DWORD *)(b + 40) == EMF_SIG;
}

static BOOL wmf_valid(const BYTE *b, UINT n)
{
    return b && n >= 18 && (*(const WORD *)b == 1 || *(const WORD *)b == 2) && *(const WORD *)(b + 2) == 9;
}

static BOOL write_file(const WCHAR *name, const BYTE *b, UINT n)
{
    HANDLE f = CreateFileW(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    DWORD done = 0;
    BOOL ok = WriteFile(f, b, n, &done, NULL) && done == n;
    CloseHandle(f);
    return ok;
}

static BYTE *read_file(const WCHAR *name, UINT *n)
{
    HANDLE f = CreateFileW(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    DWORD size = GetFileSize(f, NULL), done = 0;
    BYTE *b = size && size != INVALID_FILE_SIZE && size < 0x10000000 ? alloc(size) : NULL;
    if (b && !(ReadFile(f, b, size, &done, NULL) && done == size)) { release(b); b = NULL; }
    CloseHandle(f);
    *n = b ? size : 0;
    return b;
}

static void a2w(LPCSTR a, WCHAR *w, int cap)
{
    int i = 0;
    if (a) for (; a[i] && i < cap - 1; i++) w[i] = (BYTE)a[i];
    w[i] = 0;
}

/* A growing byte buffer */
typedef struct { BYTE *b; UINT n, cap; int bad; } BUF;

static void *buf_add(BUF *o, UINT n)
{
    if (o->bad) return NULL;
    if (o->n + n > o->cap) {
        UINT cap = o->cap ? o->cap * 2 : 4096;
        while (cap < o->n + n) cap *= 2;
        BYTE *nb = alloc(cap);
        if (!nb) { o->bad = 1; return NULL; }
        if (o->b) { memcpy(nb, o->b, o->n); release(o->b); }
        o->b = nb; o->cap = cap;
    }
    void *p = o->b + o->n;
    memset(p, 0, n);
    o->n += n;
    return p;
}

static void put32(BYTE *p, DWORD v) { memcpy(p, &v, 4); }
static DWORD get32(const BYTE *p) { DWORD v; memcpy(&v, p, 4); return v; }
static WORD get16(const BYTE *p) { WORD v; memcpy(&v, p, 2); return v; }
static LONG gets32(const BYTE *p) { return (LONG)get32(p); }
static SHORT gets16(const BYTE *p) { return (SHORT)get16(p); }

/* -----------------------------------------------------------------------
 * Recording
 * ----------------------------------------------------------------------- */
static HDC rec_start(HDC ref, int wmf, const RECT *frame, const WCHAR *file, const WCHAR *desc, int ndesc)
{
    REC *r = NULL;
    for (int i = 0; i < MAXREC && !r; i++) if (!g_rec[i].dc) r = &g_rec[i];
    if (!r) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    memset(r, 0, sizeof(*r));
    r->devw = GetDeviceCaps(ref, 8); r->devh = GetDeviceCaps(ref, 10);      /* (NULL: the screen) */
    r->devmmw = GetDeviceCaps(ref, 4); r->devmmh = GetDeviceCaps(ref, 6);
    if (r->devw <= 0) r->devw = 1280;
    if (r->devh <= 0) r->devh = 800;
    if (r->devmmw <= 0) r->devmmw = r->devw * 254 / 960;
    if (r->devmmh <= 0) r->devmmh = r->devh * 254 / 960;
    int w, h;
    if (wmf) w = h = 2048;
    else if (frame && frame->right > frame->left && frame->bottom > frame->top) {
        r->has_frame = 1;
        r->frame.l = frame->left; r->frame.t = frame->top; r->frame.r = frame->right; r->frame.b = frame->bottom;
        r->ox = (int)((LONGLONG)frame->left * r->devw / (r->devmmw * 100));
        r->oy = (int)((LONGLONG)frame->top * r->devh / (r->devmmh * 100));
        w = (int)((LONGLONG)(frame->right - frame->left) * r->devw / (r->devmmw * 100)) + 1;
        h = (int)((LONGLONG)(frame->bottom - frame->top) * r->devh / (r->devmmh * 100)) + 1;
    } else { w = r->devw; h = r->devh; }
    if (w > MAXSIDE) w = MAXSIDE;
    if (h > MAXSIDE) h = MAXSIDE;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    void *bits = NULL;
    HDC dc = CreateCompatibleDC(ref);
    HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
    if (!bmp || !bits) {
        if (dc) DeleteDC(dc);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    DWORD *p = bits;
    for (SIZE_T i = 0; i < (SIZE_T)w * h; i++) p[i] = NOTHING;
    r->old = SelectObject(dc, bmp);
    r->dc = dc; r->bmp = bmp; r->bits = bits; r->w = w; r->h = h; r->wmf = wmf;
    if (r->ox || r->oy) SetViewportOrgEx(dc, -r->ox, -r->oy, NULL);
    if (file) { int i = 0; for (; file[i] && i < 259; i++) r->file[i] = file[i]; r->file[i] = 0; }
    if (desc && ndesc > 0) {
        if (ndesc > 127) ndesc = 127;
        memcpy(r->desc, desc, ndesc * sizeof(WCHAR));
        r->ndesc = ndesc;
    }
    return dc;
}

/* The part of the surface that was drawn on: false when none */
static BOOL drawn_box(REC *r, RECT *box, BOOL *clear)
{
    int x0 = r->w, y0 = r->h, x1 = -1, y1 = -1;
    *clear = FALSE;
    for (int y = 0; y < r->h; y++) {
        const DWORD *row = r->bits + (SIZE_T)y * r->w;
        for (int x = 0; x < r->w; x++) {
            if (row[x] == NOTHING) { *clear = TRUE; continue; }
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            y1 = y;
        }
    }
    if (x1 < 0) return FALSE;
    box->left = x0; box->top = y0; box->right = x1 + 1; box->bottom = y1 + 1;
    if (*clear) {          /* is anything inside the box undrawn? */
        *clear = FALSE;
        for (int y = y0; y <= y1 && !*clear; y++)
            for (int x = x0; x <= x1; x++) if (r->bits[(SIZE_T)y * r->w + x] == NOTHING) { *clear = TRUE; break; }
    }
    return TRUE;
}

/* A bottom-up 32-bit DIB (BITMAPINFOHEADER and rows) of the box, into @at:
 * mode 0 opaque, 1 premultiplied with undrawn pixels transparent, 2 the
 * picture for SRCPAINT (undrawn black), 3 its mask for SRCAND (undrawn
 * white, drawn black) */
static void put_dib(REC *r, const RECT *box, BYTE *at, int mode)
{
    int w = box->right - box->left, h = box->bottom - box->top;
    BITMAPINFOHEADER bh;
    memset(&bh, 0, sizeof(bh));
    bh.biSize = sizeof(bh); bh.biWidth = w; bh.biHeight = h; bh.biPlanes = 1; bh.biBitCount = 32;
    bh.biSizeImage = (DWORD)w * h * 4;
    memcpy(at, &bh, sizeof(bh));
    DWORD *o = (DWORD *)(at + sizeof(bh));
    for (int y = 0; y < h; y++) {
        const DWORD *row = r->bits + (SIZE_T)(box->top + h - 1 - y) * r->w + box->left;
        for (int x = 0; x < w; x++) {
            DWORD p = row[x];
            int none = p == NOTHING;
            DWORD v;
            switch (mode) {
            case 1: v = none ? 0 : (p & 0xFFFFFF) | 0xFF000000u; break;
            case 2: v = none ? 0 : p & 0xFFFFFF; break;
            case 3: v = none ? 0xFFFFFF : 0; break;
            default: v = 0xFF000000u | (none ? 0xFFFFFF : p & 0xFFFFFF); break;
            }
            o[(SIZE_T)y * w + x] = v;
        }
    }
}

static HANDLE close_emf(REC *r)
{
    RECT box;
    BOOL clear = FALSE, any = drawn_box(r, &box, &clear);
    BUF o = { 0 };
    UINT ndesc = (UINT)r->ndesc, descb = (ndesc * 2 + 3) & ~3u;
    BYTE *hd = buf_add(&o, 108 + descb);
    if (!hd) return NULL;
    put32(hd, 1); put32(hd + 4, 108 + descb);
    RL bounds = { 0, 0, -1, -1 };
    if (any) { bounds.l = box.left + r->ox; bounds.t = box.top + r->oy; bounds.r = box.right - 1 + r->ox; bounds.b = box.bottom - 1 + r->oy; }
    memcpy(hd + 8, &bounds, 16);
    RL frame = r->frame;
    if (!r->has_frame) {
        if (any) {
            frame.l = (LONG)((LONGLONG)bounds.l * r->devmmw * 100 / r->devw);
            frame.t = (LONG)((LONGLONG)bounds.t * r->devmmh * 100 / r->devh);
            frame.r = (LONG)((LONGLONG)(bounds.r + 1) * r->devmmw * 100 / r->devw);
            frame.b = (LONG)((LONGLONG)(bounds.b + 1) * r->devmmh * 100 / r->devh);
        } else memset(&frame, 0, sizeof(frame));
    }
    memcpy(hd + 24, &frame, 16);
    put32(hd + 40, EMF_SIG); put32(hd + 44, 0x10000);
    *(WORD *)(hd + 56) = 1;                                  /* nHandles: the table's slot 0 */
    put32(hd + 60, ndesc); put32(hd + 64, ndesc ? 108 : 0);
    put32(hd + 72, r->devw); put32(hd + 76, r->devh);
    put32(hd + 80, r->devmmw); put32(hd + 84, r->devmmh);
    put32(hd + 100, r->devmmw * 1000); put32(hd + 104, r->devmmh * 1000);
    if (ndesc) memcpy(hd + 108, r->desc, ndesc * 2);
    UINT records = 1;
    if (any) {
        int w = box.right - box.left, h = box.bottom - box.top;
        UINT dib = sizeof(BITMAPINFOHEADER) + (UINT)w * h * 4;
        UINT head = clear ? 108 : 80;
        BYTE *e = buf_add(&o, head + dib);
        if (!e) { release(o.b); return NULL; }
        put32(e + 4, head + dib);
        memcpy(e + 8, &bounds, 16);
        if (clear) {                                         /* EMR_ALPHABLEND */
            put32(e, 114);
            put32(e + 24, bounds.l); put32(e + 28, bounds.t); put32(e + 32, w); put32(e + 36, h);
            put32(e + 40, AC_SRC_OVER | 255 << 16 | AC_SRC_ALPHA << 24);
            float one = 1.0f;
            memcpy(e + 52, &one, 4); memcpy(e + 64, &one, 4);  /* xformSrc: identity */
            put32(e + 84, sizeof(BITMAPINFOHEADER)); put32(e + 88, 108);
            put32(e + 92, 108 + sizeof(BITMAPINFOHEADER)); put32(e + 96, (DWORD)w * h * 4);
            put32(e + 100, w); put32(e + 104, h);
            put_dib(r, &box, e + 108, 1);
        } else {                                             /* EMR_STRETCHDIBITS */
            put32(e, 81);
            put32(e + 24, bounds.l); put32(e + 28, bounds.t);
            put32(e + 40, w); put32(e + 44, h);
            put32(e + 48, 80); put32(e + 52, sizeof(BITMAPINFOHEADER));
            put32(e + 56, 80 + sizeof(BITMAPINFOHEADER)); put32(e + 60, (DWORD)w * h * 4);
            put32(e + 68, SRCCOPY); put32(e + 72, w); put32(e + 76, h);
            put_dib(r, &box, e + 80, 0);
        }
        records++;
    }
    BYTE *eof = buf_add(&o, 20);
    if (!eof) { release(o.b); return NULL; }
    put32(eof, 14); put32(eof + 4, 20); put32(eof + 16, 20);
    records++;
    hd = o.b;
    put32(hd + 48, o.n); put32(hd + 52, records);
    HANDLE m = mf_new(0, o.b, o.n);
    if (m && r->file[0] && !write_file(r->file, o.b, o.n)) { DeleteEnhMetaFile(m); m = NULL; }
    release(o.b);
    return m;
}

/* A WMF record of @words parameter words */
static WORD *wrec(BUF *o, WORD fn, UINT words, UINT *maxrec)
{
    BYTE *p = buf_add(o, 6 + words * 2);
    if (!p) return NULL;
    put32(p, 3 + words);
    *(WORD *)(p + 4) = fn;
    if (3 + words > *maxrec) *maxrec = 3 + words;
    return (WORD *)(p + 6);
}

static void wdibblt(BUF *o, REC *r, const RECT *box, DWORD rop, int mode, int dx, int dy, UINT *maxrec)
{
    int w = box->right - box->left, h = box->bottom - box->top;
    UINT dib = sizeof(BITMAPINFOHEADER) + (UINT)w * h * 4;
    WORD *p = wrec(o, 0x0B41, 10 + (dib + 1) / 2, maxrec);
    if (!p) return;
    p[0] = (WORD)rop; p[1] = (WORD)(rop >> 16);
    p[2] = (WORD)h; p[3] = (WORD)w; p[4] = 0; p[5] = 0;
    p[6] = (WORD)h; p[7] = (WORD)w; p[8] = (WORD)dy; p[9] = (WORD)dx;
    put_dib(r, box, (BYTE *)(p + 10), mode);
}

static HANDLE close_wmf(REC *r)
{
    RECT box;
    BOOL clear = FALSE, any = drawn_box(r, &box, &clear);
    BUF o = { 0 };
    UINT maxrec = 0;
    if (!buf_add(&o, 18)) return NULL;
    WORD *p;
    if (r->map > 1 && (p = wrec(&o, 0x0103, 1, &maxrec))) p[0] = (WORD)r->map;
    if (r->worg_set && (p = wrec(&o, 0x020B, 2, &maxrec))) { p[0] = (WORD)r->worg.y; p[1] = (WORD)r->worg.x; }
    if (r->wext_set && (p = wrec(&o, 0x020C, 2, &maxrec))) { p[0] = (WORD)r->wext.cy; p[1] = (WORD)r->wext.cx; }
    if (any) {
        /* surface pixel (0, 0) is the window origin: SetWindowOrgEx moved
         * the drawing there */
        int dx = box.left + (r->worg_set ? r->worg.x : 0), dy = box.top + (r->worg_set ? r->worg.y : 0);
        if (clear) {
            wdibblt(&o, r, &box, SRCAND, 3, dx, dy, &maxrec);
            wdibblt(&o, r, &box, SRCPAINT, 2, dx, dy, &maxrec);
        } else wdibblt(&o, r, &box, SRCCOPY, 0, dx, dy, &maxrec);
    }
    wrec(&o, 0x0000, 0, &maxrec);
    if (o.bad) { release(o.b); return NULL; }
    BYTE *h = o.b;
    *(WORD *)h = 1; *(WORD *)(h + 2) = 9; *(WORD *)(h + 4) = 0x300;
    put32(h + 6, o.n / 2);
    *(WORD *)(h + 10) = 0;
    put32(h + 12, maxrec);
    HANDLE m = mf_new(1, o.b, o.n);
    if (m && r->file[0]) {
        *(WORD *)o.b = 2;
        if (!write_file(r->file, o.b, o.n)) { DeleteMetaFile(m); m = NULL; }
    }
    release(o.b);
    return m;
}

static HANDLE rec_close(HDC h, int wmf)
{
    REC *r = rec_of(h);
    if (!r || r->wmf != wmf) {
        if (h) DeleteDC(h);
        SetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }
    GdiFlush();
    HANDLE m = wmf ? close_wmf(r) : close_emf(r);
    SelectObject(r->dc, r->old);
    DeleteObject(r->bmp);
    HDC dc = r->dc;
    memset(r, 0, sizeof(*r));
    DeleteDC(dc);
    if (!m) SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return m;
}

GDIAPI HDC CreateEnhMetaFileW(HDC ref, LPCWSTR file, const RECT *rc, LPCWSTR desc)
{
    int n = 0;
    if (desc) {                       /* "application\0picture\0\0" */
        while (desc[n] || desc[n + 1]) n++;
        n += 2;
    }
    return rec_start(ref, 0, rc, file, desc, n);
}

GDIAPI HDC CreateEnhMetaFileA(HDC ref, LPCSTR file, const RECT *rc, LPCSTR desc)
{
    WCHAR f[260], d[128];
    int n = 0;
    a2w(file, f, 260);
    if (desc) {
        while ((desc[n] || desc[n + 1]) && n < 125) { d[n] = (BYTE)desc[n]; n++; }
        d[n] = d[n + 1] = 0;
        n += 2;
    }
    return rec_start(ref, 0, rc, file ? f : NULL, desc ? d : NULL, n);
}

GDIAPI HDC CreateMetaFileW(LPCWSTR file) { return rec_start(NULL, 1, NULL, file, NULL, 0); }
GDIAPI HDC CreateMetaFileA(LPCSTR file) { WCHAR f[260]; a2w(file, f, 260); return rec_start(NULL, 1, NULL, file ? f : NULL, NULL, 0); }
GDIAPI HANDLE CloseEnhMetaFile(HDC h) { return rec_close(h, 0); }
GDIAPI HANDLE CloseMetaFile(HDC h) { return rec_close(h, 1); }

GDIAPI BOOL DeleteEnhMetaFile(HANDLE h)
{
    MF *m = mf_of(h, 0);
    if (!m) return FALSE;
    m->magic = 0;
    release(m->bytes); release(m);
    return TRUE;
}

GDIAPI BOOL DeleteMetaFile(HANDLE h)
{
    MF *m = mf_of(h, 1);
    if (!m) return FALSE;
    m->magic = 0;
    release(m->bytes); release(m);
    return TRUE;
}

/* -----------------------------------------------------------------------
 * Bytes and files
 * ----------------------------------------------------------------------- */
GDIAPI UINT GetEnhMetaFileBits(HANDLE h, UINT n, void *out)
{
    MF *m = mf_of(h, 0);
    if (!m) return 0;
    if (!out) return m->n;
    if (n < m->n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    memcpy(out, m->bytes, m->n);
    return m->n;
}

GDIAPI HANDLE SetEnhMetaFileBits(UINT n, const BYTE *bits)
{
    if (!emf_valid(bits, n)) { SetLastError(ERROR_INVALID_DATA); return NULL; }
    UINT size = get32(bits + 48);
    return mf_new(0, bits, size && size <= n ? size : n);
}

GDIAPI UINT GetEnhMetaFileHeader(HANDLE h, UINT n, void *out)
{
    MF *m = mf_of(h, 0);
    if (!m) return 0;
    UINT size = get32(m->bytes + 4);
    if (size > m->n) size = m->n;
    if (!out) return size;
    if (n > size) n = size;
    memcpy(out, m->bytes, n);
    return n;
}

GDIAPI UINT GetEnhMetaFileDescriptionW(HANDLE h, UINT n, LPWSTR out)
{
    MF *m = mf_of(h, 0);
    if (!m) return GDI_ERROR;
    UINT nd = get32(m->bytes + 60), off = get32(m->bytes + 64);
    if (!nd || off + nd * 2 > m->n) return 0;
    if (!out) return nd;
    if (n > nd) n = nd;
    memcpy(out, m->bytes + off, n * 2);
    return n;
}

GDIAPI UINT GetEnhMetaFileDescriptionA(HANDLE h, UINT n, LPSTR out)
{
    MF *m = mf_of(h, 0);
    if (!m) return GDI_ERROR;
    UINT nd = get32(m->bytes + 60), off = get32(m->bytes + 64);
    if (!nd || off + nd * 2 > m->n) return 0;
    if (!out) return nd;
    if (n > nd) n = nd;
    for (UINT i = 0; i < n; i++) { WCHAR c = get16(m->bytes + off + i * 2); out[i] = c < 256 ? (char)c : '?'; }
    return n;
}

GDIAPI UINT GetEnhMetaFilePaletteEntries(HANDLE h, UINT n, void *out)
{
    (void)n; (void)out;
    MF *m = mf_of(h, 0);
    return m ? get32(m->bytes + 68) : GDI_ERROR;
}

GDIAPI HANDLE CopyEnhMetaFileW(HANDLE h, LPCWSTR file)
{
    MF *m = mf_of(h, 0);
    if (!m) return NULL;
    if (file && !write_file(file, m->bytes, m->n)) return NULL;
    return mf_new(0, m->bytes, m->n);
}

GDIAPI HANDLE CopyEnhMetaFileA(HANDLE h, LPCSTR file) { WCHAR f[260]; a2w(file, f, 260); return CopyEnhMetaFileW(h, file ? f : NULL); }

GDIAPI HANDLE GetEnhMetaFileW(LPCWSTR file)
{
    UINT n = 0;
    BYTE *b = read_file(file, &n);
    if (!b) return NULL;
    HANDLE m = SetEnhMetaFileBits(n, b);
    release(b);
    return m;
}

GDIAPI HANDLE GetEnhMetaFileA(LPCSTR file) { WCHAR f[260]; a2w(file, f, 260); return GetEnhMetaFileW(f); }

GDIAPI UINT GetMetaFileBitsEx(HANDLE h, UINT n, void *out)
{
    MF *m = mf_of(h, 1);
    if (!m) return 0;
    if (!out) return m->n;
    if (n < m->n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    memcpy(out, m->bytes, m->n);
    return m->n;
}

GDIAPI HANDLE SetMetaFileBitsEx(UINT n, const BYTE *bits)
{
    if (!wmf_valid(bits, n)) { SetLastError(ERROR_INVALID_DATA); return NULL; }
    UINT size = get32(bits + 6) * 2;
    HANDLE m = mf_new(1, bits, size >= 18 && size <= n ? size : n);
    if (m) *(WORD *)((MF *)m)->bytes = 1;       /* a memory metafile now */
    return m;
}

GDIAPI HANDLE CopyMetaFileW(HANDLE h, LPCWSTR file)
{
    MF *m = mf_of(h, 1);
    if (!m) return NULL;
    if (file) {
        BYTE *b = alloc(m->n);
        if (!b) return NULL;
        memcpy(b, m->bytes, m->n);
        *(WORD *)b = 2;
        BOOL ok = write_file(file, b, m->n);
        release(b);
        if (!ok) return NULL;
    }
    return mf_new(1, m->bytes, m->n);
}

GDIAPI HANDLE CopyMetaFileA(HANDLE h, LPCSTR file) { WCHAR f[260]; a2w(file, f, 260); return CopyMetaFileW(h, file ? f : NULL); }

GDIAPI HANDLE GetMetaFileW(LPCWSTR file)
{
    UINT n = 0;
    BYTE *b = read_file(file, &n);
    if (!b) return NULL;
    const BYTE *s = b;
    if (n >= 22 && get32(b) == 0x9AC6CDD7u) { s += 22; n -= 22; }   /* a placeable metafile's header */
    HANDLE m = SetMetaFileBitsEx(n, s);
    release(b);
    return m;
}

GDIAPI HMETAFILE GetMetaFileA(LPCSTR file) { WCHAR f[260]; a2w(file, f, 260); return GetMetaFileW(f); }

/* -----------------------------------------------------------------------
 * Playing: the coordinates
 * ----------------------------------------------------------------------- */
#define MAXSAVE 16
typedef struct {
    int map;
    POINT worg, vorg;
    SIZE wext, vext;
} XST;

typedef struct {
    HDC dc;
    XST x, stack[MAXSAVE];
    int depth;
    double sx, sy, tx, ty;           /* the metafile's device pixels to the target's */
    HGDIOBJ *objs;                   /* the handle table */
    UINT nobjs;
    HGDIOBJ pen0, brush0, font0;
    int cx, cy;                      /* the current position, logical */
    const BYTE *mask;                /* (WMF) a DIBSTRETCHBLT SRCAND waiting for its SRCPAINT */
    UINT masksize;
} PLAYER;

static void xst_init(XST *x)
{
    memset(x, 0, sizeof(*x));
    x->map = 1;
    x->wext.cx = x->wext.cy = x->vext.cx = x->vext.cy = 1;
}

/* the metafile's logical point to the target's */
static POINT xy(PLAYER *p, LONG lx, LONG ly)
{
    double dx, dy;
    const XST *x = &p->x;
    if (x->map == 7 || x->map == 8) {                         /* MM_ISOTROPIC, MM_ANISOTROPIC */
        dx = (double)(lx - x->worg.x) * x->vext.cx / (x->wext.cx ? x->wext.cx : 1) + x->vorg.x;
        dy = (double)(ly - x->worg.y) * x->vext.cy / (x->wext.cy ? x->wext.cy : 1) + x->vorg.y;
    } else {
        dx = (double)(lx - x->worg.x) + x->vorg.x;
        dy = (double)(ly - x->worg.y) + x->vorg.y;
    }
    double tx = dx * p->sx + p->tx, ty = dy * p->sy + p->ty;
    POINT r = { (LONG)(tx < 0 ? tx - 0.5 : tx + 0.5), (LONG)(ty < 0 ? ty - 0.5 : ty + 0.5) };
    return r;
}

/* a logical length (a pen's width, a font's height) on the target */
static int len_x(PLAYER *p, LONG v)
{
    double k = p->sx;
    if (p->x.map == 7 || p->x.map == 8) k *= (double)p->x.vext.cx / (p->x.wext.cx ? p->x.wext.cx : 1);
    double r = v * k;
    if (r < 0) r = -r;
    return (int)(r + 0.5);
}

static int len_y(PLAYER *p, LONG v)
{
    double k = p->sy;
    if (p->x.map == 7 || p->x.map == 8) k *= (double)p->x.vext.cy / (p->x.wext.cy ? p->x.wext.cy : 1);
    double r = v * k;
    if (r < 0) r = -r;
    return (int)(r + 0.5);
}

static void obj_put(PLAYER *p, UINT i, HGDIOBJ o)
{
    if (i < p->nobjs) {
        if (p->objs[i]) DeleteObject(p->objs[i]);
        p->objs[i] = o;
    } else if (o) DeleteObject(o);
}

static void obj_select(PLAYER *p, DWORD i)
{
    HGDIOBJ o = i & 0x80000000u ? GetStockObject((int)(i & 0x7FFFFFFF)) : i < p->nobjs ? p->objs[i] : NULL;
    if (o) SelectObject(p->dc, o);
}

static void obj_delete(PLAYER *p, DWORD i)
{
    if (i & 0x80000000u || i >= p->nobjs || !p->objs[i]) return;
    /* a selected object is put back to the defaults first */
    HGDIOBJ o = p->objs[i];
    if (GetCurrentObject(p->dc, OBJ_PEN_) == o) SelectObject(p->dc, p->pen0);
    if (GetCurrentObject(p->dc, OBJ_BRUSH_) == o) SelectObject(p->dc, p->brush0);
    if (GetCurrentObject(p->dc, OBJ_FONT_) == o) SelectObject(p->dc, p->font0);
    DeleteObject(o);
    p->objs[i] = NULL;
}

/* A device-independent bitmap of a record, drawn into the target's
 * rectangle @d from the source's @s (in the bitmap's pixels) */
static void play_dib(PLAYER *p, const BYTE *rec, UINT size, UINT offbmi, UINT cbbmi, UINT offbits, UINT cbbits,
                     RECT d, int sx, int sy, int sw, int sh, DWORD rop, int alpha, BYTE constant)
{
    if (!cbbmi || offbmi + cbbmi > size || offbits + cbbits > size || offbmi + sizeof(BITMAPINFOHEADER) > size) {
        if (rop != SRCCOPY && rop != SRCAND && rop != SRCPAINT) PatBlt(p->dc, d.left, d.top, d.right - d.left, d.bottom - d.top, rop);
        return;
    }
    const BITMAPINFO *bi = (const BITMAPINFO *)(rec + offbmi);
    if (!offbits) {                      /* (a Windows metafile's DIB: its bits follow its colour table) */
        const BITMAPINFOHEADER *bh = &bi->bmiHeader;
        UINT colors = bh->biClrUsed ? bh->biClrUsed : bh->biBitCount <= 8 ? 1u << bh->biBitCount : 0;
        if (bh->biCompression == 3 /* BI_BITFIELDS */ && bh->biSize == 40) colors = 3;
        offbits = offbmi + bh->biSize + colors * 4;
        if (offbits > size) return;
        cbbits = size - offbits;
    }
    const void *bits = rec + offbits;
    if (!alpha) {
        StretchDIBits(p->dc, d.left, d.top, d.right - d.left, d.bottom - d.top, sx, sy, sw, sh, bits, bi, DIB_RGB_COLORS, rop);
        return;
    }
    /* per-pixel alpha: through a 32-bit section and AlphaBlend */
    int w = bi->bmiHeader.biWidth, h = bi->bmiHeader.biHeight < 0 ? -bi->bmiHeader.biHeight : bi->bmiHeader.biHeight;
    if (w <= 0 || h <= 0) return;
    BITMAPINFO b32;
    memset(&b32, 0, sizeof(b32));
    b32.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    b32.bmiHeader.biWidth = w; b32.bmiHeader.biHeight = -h;
    b32.bmiHeader.biPlanes = 1; b32.bmiHeader.biBitCount = 32;
    void *px = NULL;
    HDC mem = CreateCompatibleDC(p->dc);
    HBITMAP bmp = mem ? CreateDIBSection(mem, &b32, DIB_RGB_COLORS, &px, NULL, 0) : NULL;
    if (bmp && px) {
        HGDIOBJ old = SelectObject(mem, bmp);
        if (bi->bmiHeader.biBitCount == 32 && bi->bmiHeader.biCompression == BI_RGB) {
            /* keep the source's alpha (StretchDIBits would drop it) */
            const DWORD *s = bits;
            DWORD *o = px;
            for (int y = 0; y < h; y++) {
                int row = bi->bmiHeader.biHeight > 0 ? h - 1 - y : y;
                if ((SIZE_T)(row + 1) * w * 4 > cbbits) continue;
                memcpy(o + (SIZE_T)y * w, s + (SIZE_T)row * w, (SIZE_T)w * 4);
            }
        } else StretchDIBits(mem, 0, 0, w, h, 0, 0, w, h, bits, bi, DIB_RGB_COLORS, SRCCOPY);
        BLENDFUNCTION bf = { AC_SRC_OVER, 0, constant, AC_SRC_ALPHA };
        AlphaBlend(p->dc, d.left, d.top, d.right - d.left, d.bottom - d.top, mem, sx, sy, sw, sh, bf);
        SelectObject(mem, old);
    }
    if (bmp) DeleteObject(bmp);
    if (mem) DeleteDC(mem);
}

static RECT dest_rect(PLAYER *p, LONG x, LONG y, LONG w, LONG h)
{
    POINT a = xy(p, x, y), b = xy(p, x + w, y + h);
    RECT r = { a.x, a.y, b.x, b.y };
    return r;
}

/* polygons and polylines: @n points of 16 or 32 bits at @pts */
static POINT *points(PLAYER *p, const BYTE *pts, UINT n, int wide, const BYTE *end)
{
    if (!n || pts + (SIZE_T)n * (wide ? 8 : 4) > end) return NULL;
    POINT *o = alloc(sizeof(POINT) * n);
    if (!o) return NULL;
    for (UINT i = 0; i < n; i++)
        o[i] = wide ? xy(p, gets32(pts + i * 8), gets32(pts + i * 8 + 4)) : xy(p, gets16(pts + i * 4), gets16(pts + i * 4 + 2));
    return o;
}

static void font_from(PLAYER *p, const BYTE *lf, int wide, UINT i)
{
    LOGFONTW f;
    memset(&f, 0, sizeof(f));
    f.lfHeight = gets32(lf); f.lfWidth = gets32(lf + 4);
    f.lfEscapement = gets32(lf + 8); f.lfOrientation = gets32(lf + 12); f.lfWeight = gets32(lf + 16);
    f.lfItalic = lf[20]; f.lfUnderline = lf[21]; f.lfStrikeOut = lf[22]; f.lfCharSet = lf[23];
    f.lfOutPrecision = lf[24]; f.lfClipPrecision = lf[25]; f.lfQuality = lf[26]; f.lfPitchAndFamily = lf[27];
    for (int k = 0; k < 31; k++) {
        WCHAR c = wide ? get16(lf + 28 + k * 2) : lf[28 + k];
        f.lfFaceName[k] = c;
        if (!c) break;
    }
    int hgt = len_y(p, f.lfHeight);
    f.lfHeight = f.lfHeight < 0 ? -hgt : hgt;
    f.lfWidth = len_x(p, f.lfWidth);
    obj_put(p, i, CreateFontIndirectW(&f));
}

static void text_at(PLAYER *p, LONG x, LONG y, UINT opts, const RL *clip, const WCHAR *s, UINT n, const BYTE *dx, int dx32)
{
    POINT at = xy(p, x, y);
    RECT rc, *prc = NULL;
    if (clip && (opts & (ETO_OPAQUE | ETO_CLIPPED))) {
        POINT a = xy(p, clip->l, clip->t), b = xy(p, clip->r, clip->b);
        rc.left = a.x; rc.top = a.y; rc.right = b.x; rc.bottom = b.y;
        prc = &rc;
    }
    INT *adv = NULL;
    if (dx && n) {
        adv = alloc(sizeof(INT) * n);
        if (adv) for (UINT i = 0; i < n; i++) adv[i] = len_x(p, dx32 ? gets32(dx + i * 4) : gets16(dx + i * 2));
    }
    ExtTextOutW(p->dc, at.x, at.y, opts & (ETO_OPAQUE | ETO_CLIPPED), prc, s, n, adv);
    release(adv);
}

static void save(PLAYER *p)
{
    if (p->depth < MAXSAVE) p->stack[p->depth] = p->x;
    p->depth++;
    SaveDC(p->dc);
}

static void restore(PLAYER *p, int rel)
{
    int to = rel < 0 ? p->depth + rel : rel - 1;
    if (to < 0 || to >= p->depth) return;
    if (to < MAXSAVE) p->x = p->stack[to];
    RestoreDC(p->dc, rel < 0 ? rel : -(p->depth - to));
    p->depth = to;
}

/* -----------------------------------------------------------------------
 * Playing an EMF
 * ----------------------------------------------------------------------- */
static BOOL emf_record(PLAYER *p, const BYTE *r, UINT size)
{
    if (size < 8) return FALSE;
    DWORD type = get32(r);
    const BYTE *end = r + size;
#define NEED(n) do { if (size < (n)) return TRUE; } while (0)
    switch (type) {
    case 9: NEED(16); p->x.wext.cx = gets32(r + 8); p->x.wext.cy = gets32(r + 12); break;      /* SETWINDOWEXTEX */
    case 10: NEED(16); p->x.worg.x = gets32(r + 8); p->x.worg.y = gets32(r + 12); break;      /* SETWINDOWORGEX */
    case 11: NEED(16); p->x.vext.cx = gets32(r + 8); p->x.vext.cy = gets32(r + 12); break;    /* SETVIEWPORTEXTEX */
    case 12: NEED(16); p->x.vorg.x = gets32(r + 8); p->x.vorg.y = gets32(r + 12); break;      /* SETVIEWPORTORGEX */
    case 17: NEED(12); p->x.map = gets32(r + 8); break;                                       /* SETMAPMODE */
    case 18: NEED(12); SetBkMode(p->dc, gets32(r + 8)); break;
    case 19: NEED(12); SetPolyFillMode(p->dc, gets32(r + 8)); break;
    case 20: NEED(12); SetROP2(p->dc, gets32(r + 8)); break;
    case 22: NEED(12); SetTextAlign(p->dc, get32(r + 8)); break;
    case 24: NEED(12); SetTextColor(p->dc, get32(r + 8)); break;
    case 25: NEED(12); SetBkColor(p->dc, get32(r + 8)); break;
    case 27: NEED(16); { POINT a = xy(p, gets32(r + 8), gets32(r + 12)); MoveToEx(p->dc, a.x, a.y, NULL); } break;
    case 33: save(p); break;                                                                  /* SAVEDC */
    case 34: NEED(12); restore(p, gets32(r + 8)); break;                                      /* RESTOREDC */
    case 37: NEED(12); obj_select(p, get32(r + 8)); break;                                    /* SELECTOBJECT */
    case 38: NEED(28); {                                                                      /* CREATEPEN */
        int w = len_x(p, gets32(r + 16));
        obj_put(p, get32(r + 8), CreatePen(gets32(r + 12), w, get32(r + 24)));
    } break;
    case 39: NEED(24); {                                                                      /* CREATEBRUSHINDIRECT */
        LOGBRUSH lb = { get32(r + 12), get32(r + 16), get32(r + 20) };
        obj_put(p, get32(r + 8), CreateBrushIndirect(&lb));
    } break;
    case 40: NEED(12); obj_delete(p, get32(r + 8)); break;                                    /* DELETEOBJECT */
    case 42: NEED(24); {                                                                      /* ELLIPSE */
        POINT a = xy(p, gets32(r + 8), gets32(r + 12)), b = xy(p, gets32(r + 16), gets32(r + 20));
        Ellipse(p->dc, a.x, a.y, b.x, b.y);
    } break;
    case 43: NEED(24); {                                                                      /* RECTANGLE */
        POINT a = xy(p, gets32(r + 8), gets32(r + 12)), b = xy(p, gets32(r + 16), gets32(r + 20));
        Rectangle(p->dc, a.x, a.y, b.x, b.y);
    } break;
    case 44: NEED(32); {                                                                      /* ROUNDRECT */
        POINT a = xy(p, gets32(r + 8), gets32(r + 12)), b = xy(p, gets32(r + 16), gets32(r + 20));
        RoundRect(p->dc, a.x, a.y, b.x, b.y, len_x(p, gets32(r + 24)), len_y(p, gets32(r + 28)));
    } break;
    case 54: NEED(16); { POINT a = xy(p, gets32(r + 8), gets32(r + 12)); LineTo(p->dc, a.x, a.y); } break;   /* LINETO */
    case 2: case 3: case 4: case 6:                                                           /* POLYBEZIER, POLYGON, POLYLINE, POLYLINETO */
    case 85: case 86: case 87: case 89: {                                                     /* ... 16 */
        NEED(28);
        int wide = type < 85;
        UINT n = get32(r + 24);
        POINT *pt = points(p, r + 28, n, wide, end);
        if (!pt) break;
        int kind = wide ? (int)type : (int)type - 83;                                         /* 2 bezier, 3 polygon, 4 polyline, 6 lineto */
        if (kind == 2) PolyBezier(p->dc, pt, n);
        else if (kind == 3) Polygon(p->dc, pt, (int)n);
        else if (kind == 4) Polyline(p->dc, pt, (int)n);
        else for (UINT i = 0; i < n; i++) LineTo(p->dc, pt[i].x, pt[i].y);
        release(pt);
    } break;
    case 8: case 91: {                                                                        /* POLYPOLYGON(16) */
        NEED(32);
        int wide = type == 8;
        UINT np = get32(r + 24), n = get32(r + 28);
        if (np > 65536 || r + 32 + (SIZE_T)np * 4 > end) break;
        POINT *pt = points(p, r + 32 + np * 4, n, wide, end);
        INT *cnt = alloc(sizeof(INT) * (np ? np : 1));
        if (pt && cnt) {
            for (UINT i = 0; i < np; i++) cnt[i] = (INT)get32(r + 32 + i * 4);
            PolyPolygon(p->dc, pt, cnt, (int)np);
        }
        release(pt); release(cnt);
    } break;
    case 82: NEED(12 + 92); font_from(p, r + 12, 1, get32(r + 8)); break;                    /* EXTCREATEFONTINDIRECTW */
    case 83: case 84: {                                                                       /* EXTTEXTOUTA, EXTTEXTOUTW */
        NEED(76);
        UINT n = get32(r + 44), off = get32(r + 48), opts = get32(r + 52), offdx = get32(r + 72), cw = type == 84 ? 2 : 1;
        if (n > 0x100000 || off + (SIZE_T)n * cw > size) break;
        WCHAR *s = alloc(sizeof(WCHAR) * (n + 1));
        if (!s) break;
        for (UINT i = 0; i < n; i++) s[i] = cw == 2 ? get16(r + off + i * 2) : r[off + i];
        RL clip = { gets32(r + 56), gets32(r + 60), gets32(r + 64), gets32(r + 68) };
        text_at(p, gets32(r + 36), gets32(r + 40), opts, &clip, s, n,
                offdx && offdx + (SIZE_T)n * 4 <= size ? r + offdx : NULL, 1);
        release(s);
    } break;
    case 81: NEED(80); {                                                                      /* STRETCHDIBITS */
        RECT d = dest_rect(p, gets32(r + 24), gets32(r + 28), gets32(r + 72), gets32(r + 76));
        play_dib(p, r, size, get32(r + 48), get32(r + 52), get32(r + 56), get32(r + 60), d,
                 gets32(r + 32), gets32(r + 36), gets32(r + 40), gets32(r + 44), get32(r + 68), 0, 255);
    } break;
    case 80: NEED(76); {                                                                      /* SETDIBITSTODEVICE */
        LONG w = gets32(r + 40), h = gets32(r + 44);
        RECT d = dest_rect(p, gets32(r + 24), gets32(r + 28), w, h);
        play_dib(p, r, size, get32(r + 48), get32(r + 52), get32(r + 56), get32(r + 60), d,
                 gets32(r + 32), gets32(r + 36), w, h, SRCCOPY, 0, 255);
    } break;
    case 76: case 77: NEED(100); {                                                            /* BITBLT, STRETCHBLT */
        LONG w = gets32(r + 32), h = gets32(r + 36);
        RECT d = dest_rect(p, gets32(r + 24), gets32(r + 28), w, h);
        LONG sw = type == 77 && size >= 108 ? gets32(r + 100) : w, sh = type == 77 && size >= 108 ? gets32(r + 104) : h;
        play_dib(p, r, size, get32(r + 84), get32(r + 88), get32(r + 92), get32(r + 96), d,
                 gets32(r + 44), gets32(r + 48), sw, sh, get32(r + 40), 0, 255);
    } break;
    case 114: NEED(108); {                                                                    /* ALPHABLEND */
        RECT d = dest_rect(p, gets32(r + 24), gets32(r + 28), gets32(r + 32), gets32(r + 36));
        DWORD bf = get32(r + 40);
        play_dib(p, r, size, get32(r + 84), get32(r + 88), get32(r + 92), get32(r + 96), d,
                 gets32(r + 44), gets32(r + 48), gets32(r + 100), gets32(r + 104), SRCCOPY,
                 1, (BYTE)(bf >> 16));
    } break;
    case 14: return FALSE;                                                                    /* EOF */
    default: break;                                                                           /* not drawn */
    }
#undef NEED
    return TRUE;
}

static BOOL player_begin(PLAYER *p, HDC dc, const BYTE *emf, const RECT *rc)
{
    memset(p, 0, sizeof(*p));
    p->dc = dc;
    xst_init(&p->x);
    p->nobjs = *(const WORD *)(emf + 56);
    if (p->nobjs < 1) p->nobjs = 1;
    p->objs = alloc(sizeof(HGDIOBJ) * p->nobjs);
    if (!p->objs) return FALSE;
    /* the frame (.01 mm) in the metafile's device pixels */
    LONG fl = gets32(emf + 24), ft = gets32(emf + 28), fr = gets32(emf + 32), fb = gets32(emf + 36);
    LONG dw = gets32(emf + 72), dh = gets32(emf + 76), mw = gets32(emf + 80), mh = gets32(emf + 84);
    double kx = mw > 0 && dw > 0 ? (double)dw / (mw * 100.0) : 96.0 / 2540.0;
    double ky = mh > 0 && dh > 0 ? (double)dh / (mh * 100.0) : 96.0 / 2540.0;
    double px0 = fl * kx, py0 = ft * ky, pw = (fr - fl) * kx, ph = (fb - ft) * ky;
    if (pw <= 0 || ph <= 0) {                   /* no frame: the bounds */
        px0 = gets32(emf + 8); py0 = gets32(emf + 12);
        pw = gets32(emf + 16) - px0 + 1; ph = gets32(emf + 20) - py0 + 1;
    }
    if (pw <= 0) pw = 1;
    if (ph <= 0) ph = 1;
    p->sx = (rc->right - rc->left) / pw; p->sy = (rc->bottom - rc->top) / ph;
    p->tx = rc->left - px0 * p->sx; p->ty = rc->top - py0 * p->sy;
    p->pen0 = GetCurrentObject(dc, OBJ_PEN_);
    p->brush0 = GetCurrentObject(dc, OBJ_BRUSH_);
    p->font0 = GetCurrentObject(dc, OBJ_FONT_);
    SaveDC(dc);
    return TRUE;
}

static void player_end(PLAYER *p)
{
    while (p->depth > 0) restore(p, -1);
    RestoreDC(p->dc, -1);
    for (UINT i = 0; i < p->nobjs; i++) if (p->objs[i]) DeleteObject(p->objs[i]);
    release(p->objs);
}

static PLAYER *g_playing;              /* EnumEnhMetaFile's, for PlayEnhMetaFileRecord */

GDIAPI BOOL PlayEnhMetaFile(HDC h, HANDLE mf, const RECT *rc)
{
    MF *m = mf_of(mf, 0);
    if (!m || !dc_of(h) || !rc) { if (m) SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    PLAYER p;
    if (!player_begin(&p, h, m->bytes, rc)) return FALSE;
    UINT at = get32(m->bytes + 4);
    while (at + 8 <= m->n) {
        UINT size = get32(m->bytes + at + 4);
        if (size < 8 || at + size > m->n) break;
        if (!emf_record(&p, m->bytes + at, size)) break;
        at += size;
    }
    player_end(&p);
    return TRUE;
}

typedef int (CALLBACK *EMF_PROC)(HDC, void *, const void *, int, LPARAM);

GDIAPI BOOL EnumEnhMetaFile(HDC h, HANDLE mf, void *proc, LPVOID data, const RECT *rc)
{
    MF *m = mf_of(mf, 0);
    if (!m || !proc) return FALSE;
    RECT whole = { 0, 0, 1, 1 };
    PLAYER p;
    if (!player_begin(&p, h, m->bytes, rc ? rc : &whole)) return FALSE;
    PLAYER *was = g_playing;
    g_playing = &p;
    BOOL ok = TRUE;
    UINT at = 0;
    while (at + 8 <= m->n) {
        UINT size = get32(m->bytes + at + 4);
        if (size < 8 || at + size > m->n) break;
        if (!((EMF_PROC)proc)(h, p.objs, m->bytes + at, (int)p.nobjs, (LPARAM)data)) { ok = FALSE; break; }
        if (get32(m->bytes + at) == 14) break;
        at += size;
    }
    g_playing = was;
    player_end(&p);
    return ok;
}

GDIAPI BOOL PlayEnhMetaFileRecord(HDC h, void *table, const void *rec, UINT n)
{
    (void)table; (void)n;
    if (!rec || !g_playing || g_playing->dc != h) return FALSE;
    const BYTE *r = rec;
    if (get32(r) == 1) return TRUE;      /* the header */
    emf_record(g_playing, r, get32(r + 4));
    return TRUE;
}

/* -----------------------------------------------------------------------
 * Playing a WMF
 * ----------------------------------------------------------------------- */
static UINT wobj_slot(PLAYER *p)
{
    for (UINT i = 0; i < p->nobjs; i++) if (!p->objs[i]) return i;
    return p->nobjs;
}

static RECT wdest(PLAYER *p, int x, int y, int w, int h) { return dest_rect(p, x, y, w, h); }

/* A DIBSTRETCHBLT record's source rectangle as 0x00RRGGBB pixels, @w x @h */
static DWORD *wdib_pixels(const BYTE *r, UINT size, int sx, int sy, int w, int h)
{
    UINT off = 6 + 20;
    if (size < off + sizeof(BITMAPINFOHEADER) || w <= 0 || h <= 0 || w > MAXSIDE || h > MAXSIDE) return NULL;
    const BITMAPINFO *bi = (const BITMAPINFO *)(r + off);
    const BITMAPINFOHEADER *bh = &bi->bmiHeader;
    UINT colors = bh->biClrUsed ? bh->biClrUsed : bh->biBitCount <= 8 ? 1u << bh->biBitCount : 0;
    if (bh->biCompression == 3 && bh->biSize == 40) colors = 3;
    UINT offbits = off + bh->biSize + colors * 4;
    if (offbits >= size) return NULL;
    BITMAPINFO b32;
    memset(&b32, 0, sizeof(b32));
    b32.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    b32.bmiHeader.biWidth = w; b32.bmiHeader.biHeight = -h;
    b32.bmiHeader.biPlanes = 1; b32.bmiHeader.biBitCount = 32;
    void *px = NULL;
    DWORD *out = NULL;
    HDC mem = CreateCompatibleDC(NULL);
    HBITMAP bmp = mem ? CreateDIBSection(mem, &b32, DIB_RGB_COLORS, &px, NULL, 0) : NULL;
    if (bmp && px) {
        HGDIOBJ old = SelectObject(mem, bmp);
        StretchDIBits(mem, 0, 0, w, h, sx, sy, w, h, r + offbits, bi, DIB_RGB_COLORS, SRCCOPY);
        GdiFlush();
        out = alloc((SIZE_T)w * h * 4);
        if (out) for (SIZE_T i = 0; i < (SIZE_T)w * h; i++) out[i] = ((DWORD *)px)[i] & 0xFFFFFF;
        SelectObject(mem, old);
    }
    if (bmp) DeleteObject(bmp);
    if (mem) DeleteDC(mem);
    return out;
}

/* A mask blitted SRCAND and then its picture SRCPAINT, as one transparent
 * picture: where the mask is black the picture shows, elsewhere nothing
 * is drawn (so a recording keeps those pixels undrawn) */
static BOOL wmf_masked(PLAYER *p, const BYTE *m, UINT msize, const BYTE *r, UINT size)
{
    if (msize < 26 || size < 26 || memcmp(m + 10, r + 10, 16)) return FALSE;   /* the same rectangles */
    const BYTE *a = r + 6;
    int sh = gets16(a + 4), sw = gets16(a + 6), sy = gets16(a + 8), sx = gets16(a + 10);
    RECT d = wdest(p, gets16(a + 18), gets16(a + 16), gets16(a + 14), gets16(a + 12));
    DWORD *mk = wdib_pixels(m, msize, sx, sy, sw, sh), *im = wdib_pixels(r, size, sx, sy, sw, sh);
    BOOL ok = FALSE;
    if (mk && im) {
        BITMAPINFO b32;
        memset(&b32, 0, sizeof(b32));
        b32.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        b32.bmiHeader.biWidth = sw; b32.bmiHeader.biHeight = -sh;
        b32.bmiHeader.biPlanes = 1; b32.bmiHeader.biBitCount = 32;
        void *px = NULL;
        HDC mem = CreateCompatibleDC(p->dc);
        HBITMAP bmp = mem ? CreateDIBSection(mem, &b32, DIB_RGB_COLORS, &px, NULL, 0) : NULL;
        if (bmp && px) {
            HGDIOBJ old = SelectObject(mem, bmp);
            DWORD *o = px;
            for (SIZE_T i = 0; i < (SIZE_T)sw * sh; i++) o[i] = mk[i] == 0 ? 0xFF000000u | im[i] : 0;
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            AlphaBlend(p->dc, d.left, d.top, d.right - d.left, d.bottom - d.top, mem, 0, 0, sw, sh, bf);
            SelectObject(mem, old);
            ok = TRUE;
        }
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
    }
    release(mk); release(im);
    return ok;
}

static BOOL wmf_one(PLAYER *p, const BYTE *r, UINT size);

static BOOL wmf_record(PLAYER *p, const BYTE *r, UINT size)
{
    if (size < 6) return FALSE;
    WORD fn = get16(r + 4);
    DWORD rop = size >= 10 ? get16(r + 6) | (DWORD)get16(r + 8) << 16 : 0;
    if (p->mask) {
        const BYTE *m = p->mask;
        UINT ms = p->masksize;
        p->mask = NULL;
        if (fn == 0x0B41 && rop == SRCPAINT && wmf_masked(p, m, ms, r, size)) return TRUE;
        wmf_one(p, m, ms);
    }
    if (fn == 0x0B41 && rop == SRCAND) { p->mask = r; p->masksize = size; return TRUE; }
    return wmf_one(p, r, size);
}

static BOOL wmf_one(PLAYER *p, const BYTE *r, UINT size)
{
    WORD fn = get16(r + 4);
    const BYTE *a = r + 6;               /* parameters (in reverse order of the call's) */
    UINT na = (size - 6) / 2;
#define W(i) gets16(a + (i) * 2)
#define UW(i) get16(a + (i) * 2)
#define NEED(n) do { if (na < (n)) return TRUE; } while (0)
    switch (fn) {
    case 0x0000: return FALSE;                                                               /* EOF */
    case 0x0103: NEED(1); p->x.map = UW(0); break;                                           /* SETMAPMODE */
    case 0x020B: NEED(2); p->x.worg.y = W(0); p->x.worg.x = W(1); break;                     /* SETWINDOWORG */
    case 0x020C: NEED(2); p->x.wext.cy = W(0); p->x.wext.cx = W(1); break;                   /* SETWINDOWEXT */
    case 0x020D: NEED(2); p->x.vorg.y = W(0); p->x.vorg.x = W(1); break;                     /* SETVIEWPORTORG */
    case 0x020E: NEED(2); p->x.vext.cy = W(0); p->x.vext.cx = W(1); break;                   /* SETVIEWPORTEXT */
    case 0x0102: NEED(1); SetBkMode(p->dc, UW(0)); break;
    case 0x0104: NEED(1); SetROP2(p->dc, UW(0)); break;
    case 0x0106: NEED(1); SetPolyFillMode(p->dc, UW(0)); break;
    case 0x012E: NEED(1); SetTextAlign(p->dc, UW(0)); break;
    case 0x0209: NEED(2); SetTextColor(p->dc, UW(0) | (DWORD)UW(1) << 16); break;
    case 0x0201: NEED(2); SetBkColor(p->dc, UW(0) | (DWORD)UW(1) << 16); break;
    case 0x001E: save(p); break;
    case 0x0127: NEED(1); restore(p, W(0)); break;
    case 0x0214: NEED(2); { POINT q = xy(p, W(1), W(0)); MoveToEx(p->dc, q.x, q.y, NULL); } break;
    case 0x0213: NEED(2); { POINT q = xy(p, W(1), W(0)); LineTo(p->dc, q.x, q.y); } break;
    case 0x041B: case 0x0418: NEED(4); {                                                     /* RECTANGLE, ELLIPSE: bottom right left top */
        POINT t = xy(p, W(3), W(2)), b = xy(p, W(1), W(0));
        if (fn == 0x041B) Rectangle(p->dc, t.x, t.y, b.x, b.y); else Ellipse(p->dc, t.x, t.y, b.x, b.y);
    } break;
    case 0x061C: NEED(6); {                                                                  /* ROUNDRECT */
        POINT t = xy(p, W(5), W(4)), b = xy(p, W(3), W(2));
        RoundRect(p->dc, t.x, t.y, b.x, b.y, len_x(p, W(1)), len_y(p, W(0)));
    } break;
    case 0x0324: case 0x0325: NEED(1); {                                                     /* POLYGON, POLYLINE */
        UINT n = UW(0);
        POINT *pt = points(p, a + 2, n, 0, r + size);
        if (!pt) break;
        if (fn == 0x0324) Polygon(p->dc, pt, (int)n); else Polyline(p->dc, pt, (int)n);
        release(pt);
    } break;
    case 0x0538: NEED(1); {                                                                  /* POLYPOLYGON */
        UINT np = UW(0), n = 0;
        if (na < 1 + np) break;
        INT *cnt = alloc(sizeof(INT) * (np ? np : 1));
        if (!cnt) break;
        for (UINT i = 0; i < np; i++) n += cnt[i] = UW(1 + i);
        POINT *pt = points(p, a + 2 + np * 2, n, 0, r + size);
        if (pt) PolyPolygon(p->dc, pt, cnt, (int)np);
        release(pt); release(cnt);
    } break;
    case 0x02FA: NEED(5); {                                                                  /* CREATEPENINDIRECT */
        HPEN pen = CreatePen(UW(0), len_x(p, W(1)), UW(3) | (DWORD)UW(4) << 16);
        UINT i = wobj_slot(p);
        obj_put(p, i, pen);
    } break;
    case 0x02FC: NEED(4); {                                                                  /* CREATEBRUSHINDIRECT */
        LOGBRUSH lb = { UW(0), UW(1) | (DWORD)UW(2) << 16, UW(3) };
        UINT i = wobj_slot(p);
        obj_put(p, i, CreateBrushIndirect(&lb));
    } break;
    case 0x02FB: NEED(9); {                                                                  /* CREATEFONTINDIRECT (a LOGFONT16) */
        BYTE lf[28 + 32];
        memset(lf, 0, sizeof(lf));
        put32(lf, (DWORD)(LONG)W(0)); put32(lf + 4, (DWORD)(LONG)W(1));
        put32(lf + 8, (DWORD)(LONG)W(2)); put32(lf + 12, (DWORD)(LONG)W(3)); put32(lf + 16, (DWORD)(LONG)W(4));
        memcpy(lf + 20, a + 10, (na * 2 > 10 ? (na * 2 - 10 < 8 + 32 ? na * 2 - 10 : 8 + 32) : 0));
        lf[28 + 31] = 0;
        font_from(p, lf, 0, wobj_slot(p));
    } break;
    case 0x012D: NEED(1); obj_select(p, UW(0)); break;                                       /* SELECTOBJECT */
    case 0x01F0: NEED(1); obj_delete(p, UW(0)); break;                                       /* DELETEOBJECT */
    case 0x0521: NEED(1); {                                                                  /* TEXTOUT: count, string, y, x */
        UINT n = UW(0), sw = (n + 1) / 2;
        if (na < 1 + sw + 2) break;
        WCHAR *s = alloc(sizeof(WCHAR) * (n + 1));
        if (!s) break;
        for (UINT i = 0; i < n; i++) s[i] = a[2 + i];
        text_at(p, W(1 + sw + 1), W(1 + sw), 0, NULL, s, n, NULL, 0);
        release(s);
    } break;
    case 0x0A32: NEED(4); {                                                                  /* EXTTEXTOUT: y, x, count, options, [rect], string, [dx] */
        UINT n = UW(2), opts = UW(3), at = 4;
        RL clip = { 0 };
        if (opts & (ETO_OPAQUE | ETO_CLIPPED)) {
            NEED(8);
            clip.l = W(4); clip.t = W(5); clip.r = W(6); clip.b = W(7);
            at = 8;
        }
        if ((at + (n + 1) / 2) * 2 > na * 2) break;
        WCHAR *s = alloc(sizeof(WCHAR) * (n + 1));
        if (!s) break;
        for (UINT i = 0; i < n; i++) s[i] = a[at * 2 + i];
        UINT dxat = at + (n + 1) / 2;
        text_at(p, W(1), W(0), opts, &clip, s, n, na >= dxat + n ? a + dxat * 2 : NULL, 0);
        release(s);
    } break;
    case 0x0B41: NEED(10); {                                                                 /* DIBSTRETCHBLT */
        DWORD rop = UW(0) | (DWORD)UW(1) << 16;
        RECT d = wdest(p, W(9), W(8), W(7), W(6));
        UINT off = 6 + 20;
        play_dib(p, r, size, off, size > off ? size - off : 0, 0, 0, d, W(5), W(4), W(3), W(2), rop, 0, 255);
    } break;
    case 0x0940: NEED(8); {                                                                  /* DIBBITBLT */
        DWORD rop = UW(0) | (DWORD)UW(1) << 16;
        RECT d = wdest(p, W(7), W(6), W(5), W(4));
        UINT off = 6 + 16;
        play_dib(p, r, size, off, size > off ? size - off : 0, 0, 0, d, W(3), W(2), W(5), W(4), rop, 0, 255);
    } break;
    case 0x0F43: NEED(11); {                                                                 /* STRETCHDIB: rop, usage, src h w y x, dest h w y x, DIB */
        DWORD rop = UW(0) | (DWORD)UW(1) << 16;
        RECT d = wdest(p, W(10), W(9), W(8), W(7));
        UINT off = 6 + 22;
        play_dib(p, r, size, off, size > off ? size - off : 0, 0, 0, d, W(6), W(5), W(4), W(3), rop, 0, 255);
    } break;
    default: break;
    }
#undef W
#undef UW
#undef NEED
    return TRUE;
}

GDIAPI BOOL PlayMetaFile(HDC h, HANDLE mf)
{
    MF *m = mf_of(mf, 1);
    if (!m || !dc_of(h)) return FALSE;
    PLAYER p;
    memset(&p, 0, sizeof(p));
    p.dc = h;
    xst_init(&p.x);
    /* the target's own map mode and viewport extent scale the metafile's
     * window: the metafile sets the window, the program the viewport */
    MAPST *t = map_of(h, 0);
    p.sx = p.sy = 1;
    if (t && (t->map == 7 || t->map == 8)) {
        p.x.map = t->map;
        if (t->vset) p.x.vext = t->vext;
        if (t->wset) p.x.wext = t->wext;
    }
    p.nobjs = *(const WORD *)(m->bytes + 10);
    if (p.nobjs < 16) p.nobjs = 16;
    if (p.nobjs > 4096) p.nobjs = 4096;
    p.objs = alloc(sizeof(HGDIOBJ) * p.nobjs);
    if (!p.objs) return FALSE;
    p.pen0 = GetCurrentObject(h, OBJ_PEN_);
    p.brush0 = GetCurrentObject(h, OBJ_BRUSH_);
    p.font0 = GetCurrentObject(h, OBJ_FONT_);
    SaveDC(h);
    UINT at = get16(m->bytes + 2) * 2;
    while (at + 6 <= m->n) {
        UINT size = get32(m->bytes + at) * 2;
        if (size < 6 || at + size > m->n) break;
        if (!wmf_record(&p, m->bytes + at, size)) break;
        at += size;
    }
    if (p.mask) wmf_one(&p, p.mask, p.masksize);
    while (p.depth > 0) restore(&p, -1);
    RestoreDC(h, -1);
    for (UINT i = 0; i < p.nobjs; i++) if (p.objs[i]) DeleteObject(p.objs[i]);
    release(p.objs);
    return TRUE;
}

typedef int (CALLBACK *WMF_PROC)(HDC, void *, void *, int, LPARAM);

GDIAPI BOOL EnumMetaFile(HDC h, HANDLE mf, void *proc, LPARAM data)
{
    MF *m = mf_of(mf, 1);
    if (!m || !proc) return FALSE;
    HGDIOBJ table[64];
    memset(table, 0, sizeof(table));
    UINT at = get16(m->bytes + 2) * 2;
    while (at + 6 <= m->n) {
        UINT size = get32(m->bytes + at) * 2;
        if (size < 6 || at + size > m->n) break;
        if (!((WMF_PROC)proc)(h, table, m->bytes + at, 64, data)) return FALSE;
        if (get16(m->bytes + at + 4) == 0) break;
        at += size;
    }
    return TRUE;
}

/* -----------------------------------------------------------------------
 * Conversions: one kind played into a picture of the other
 * ----------------------------------------------------------------------- */
GDIAPI UINT GetWinMetaFileBits(HANDLE h, UINT n, BYTE *out, INT map, HDC ref)
{
    (void)map;
    MF *m = mf_of(h, 0);
    if (!m) return 0;
    LONG bl = gets32(m->bytes + 8), bt = gets32(m->bytes + 12), br = gets32(m->bytes + 16), bb = gets32(m->bytes + 20);
    int w = br - bl + 1, hh = bb - bt + 1;
    if (w < 1) w = 1;
    if (hh < 1) hh = 1;
    if (w > MAXSIDE) w = MAXSIDE;
    if (hh > MAXSIDE) hh = MAXSIDE;
    HDC dc = CreateMetaFileW(NULL);
    REC *r = rec_of(dc);
    if (!r) return 0;
    (void)ref;
    RECT rc = { 0, 0, w, hh };
    /* the EMF's bounds drawn at the WMF's origin, in the EMF's pixels */
    LONG dw = gets32(m->bytes + 72), dh = gets32(m->bytes + 76), mw = gets32(m->bytes + 80), mh = gets32(m->bytes + 84);
    LONG fl = gets32(m->bytes + 24), ft = gets32(m->bytes + 28), fr = gets32(m->bytes + 32), fb = gets32(m->bytes + 36);
    if (dw > 0 && mw > 0 && fr > fl && fb > ft) {
        rc.left = (LONG)((double)fl * dw / (mw * 100.0)) - bl;
        rc.top = (LONG)((double)ft * dh / (mh * 100.0)) - bt;
        rc.right = rc.left + (LONG)((double)(fr - fl) * dw / (mw * 100.0));
        rc.bottom = rc.top + (LONG)((double)(fb - ft) * dh / (mh * 100.0));
    }
    PlayEnhMetaFile(dc, h, &rc);
    mf_set_map(dc, 8);
    mf_set_worg(dc, 0, 0);
    mf_set_wext(dc, w, hh);
    HANDLE wm = CloseMetaFile(dc);
    if (!wm) return 0;
    UINT size = GetMetaFileBitsEx(wm, 0, NULL);
    UINT got = out ? (n >= size ? GetMetaFileBitsEx(wm, n, out) : 0) : size;
    DeleteMetaFile(wm);
    return got;
}

typedef struct { LONG mm, xExt, yExt; HANDLE hMF; } MFPICT;

GDIAPI HANDLE SetWinMetaFileBits(UINT n, const BYTE *bits, HDC ref, const void *pict)
{
    HANDLE wm = SetMetaFileBitsEx(n, bits);
    if (!wm) return NULL;
    /* the picture's size: the metafile's window extent, or the picture's
     * (HIMETRIC for MM_ANISOTROPIC) */
    int w = 0, h = 0;
    const MF *m = (const MF *)wm;
    UINT at = 18;
    while (at + 6 <= m->n) {
        UINT size = get32(m->bytes + at) * 2;
        if (size < 6 || at + size > m->n) break;
        if (get16(m->bytes + at + 4) == 0x020C && size >= 10) { h = gets16(m->bytes + at + 6); w = gets16(m->bytes + at + 8); }
        at += size;
    }
    const MFPICT *mp = pict;
    int dw = GetDeviceCaps(ref, 8), dh = GetDeviceCaps(ref, 10), mw = GetDeviceCaps(ref, 4), mh = GetDeviceCaps(ref, 6);
    int pw = w < 0 ? -w : w, ph = h < 0 ? -h : h;
    if (mp && mp->xExt > 0 && mp->yExt > 0 && mw > 0 && mh > 0) {
        pw = (int)((LONGLONG)mp->xExt * dw / (mw * 100));
        ph = (int)((LONGLONG)mp->yExt * dh / (mh * 100));
    }
    if (pw <= 0 || pw > MAXSIDE) pw = pw <= 0 ? 256 : MAXSIDE;
    if (ph <= 0 || ph > MAXSIDE) ph = ph <= 0 ? 256 : MAXSIDE;
    RECT frame = { 0, 0, (LONG)((LONGLONG)pw * mw * 100 / (dw ? dw : 1)), (LONG)((LONGLONG)ph * mh * 100 / (dh ? dh : 1)) };
    HDC dc = CreateEnhMetaFileW(ref, NULL, &frame, NULL);
    if (!dc) { DeleteMetaFile(wm); return NULL; }
    MAPST *t = map_of(dc, 1);
    if (t) { t->map = 8; t->vext.cx = pw; t->vext.cy = ph; t->vset = 1; }
    PlayMetaFile(dc, wm);
    mf_dc_gone(dc);
    DeleteMetaFile(wm);
    return CloseEnhMetaFile(dc);
}
