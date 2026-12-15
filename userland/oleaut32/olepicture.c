/*
 * olepicture.c — the standard picture object (IPicture with IPersistStream):
 * OleCreatePictureIndirect, OleLoadPicture and OleLoadPictureEx.
 *
 * .NET's WinForms makes every Cursor read from a stream with one: an empty
 * picture from OleCreatePictureIndirect(NULL), filled through
 * IPersistStream::Load, then the HICON from get_Handle.  It holds an icon
 * (.ico), a cursor (.cur) or a bitmap (.bmp); other formats are refused.
 */
#define NOVA_BUILD_OLEAUT32
#include <windows.h>
#include <oleauto.h>
#include <stdlib.h>
#include <string.h>

#define OLEAUTAPI __declspec(dllexport)

DEFINE_GUID(IID_IPicture_O,       0x7BF80980, 0xBF32, 0x101A, 0x8B, 0xBB, 0x00, 0xAA, 0x00, 0x30, 0x0C, 0xAB);
DEFINE_GUID(IID_IPersistStream_O, 0x00000109, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
DEFINE_GUID(IID_IPersist_O,       0x0000010C, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
DEFINE_GUID(CLSID_StdPicture_O,   0x0BE35204, 0x8F91, 0x11CE, 0x9D, 0xE3, 0x00, 0xAA, 0x00, 0x4B, 0xB8, 0x51);

enum { PICTYPE_UNINITIALIZED = -1, PICTYPE_NONE = 0, PICTYPE_BITMAP = 1, PICTYPE_METAFILE = 2,
       PICTYPE_ICON = 3, PICTYPE_ENHMETAFILE = 4 };
#define CTL_E_INVALIDPICTURE ((HRESULT)0x800A01E1)
#define PICTURE_SCALABLE    1
#define PICTURE_TRANSPARENT 2

typedef struct {
    UINT cbSizeofstruct, picType;
    union {
        struct { HBITMAP hbitmap; HPALETTE hpal; } bmp;
        struct { HANDLE hmeta; int xExt, yExt; } wmf;
        struct { HICON hicon; } icon;
        struct { HANDLE hemf; } emf;
    };
} PICTDESC;

typedef struct Picture {
    const void **vtbl;              /* IPicture */
    const void **persist_vtbl;      /* IPersistStream */
    LONG refs;
    int type, own;
    HANDLE handle;                  /* HBITMAP, HICON, ... */
    HPALETTE pal;
    int w, h;                       /* pixels */
    BOOL keep;                      /* KeepOriginalFormat */
    BYTE *data;                     /* what Load read, for Save and SaveAsFile */
    DWORD size;
    HDC dc;                         /* SelectPicture's DC */
} Picture;

static Picture *of_persist(void *p) { return (Picture *)((BYTE *)p - offsetof(Picture, persist_vtbl)); }

static LONG himetric(int px) { return MulDiv(px, 2540, 96); }

static void release_content(Picture *p)
{
    if (p->own && p->handle) {
        if (p->type == PICTYPE_ICON) DestroyIcon((HICON)p->handle);
        else if (p->type == PICTYPE_BITMAP) DeleteObject(p->handle);
    }
    p->handle = 0;
    free(p->data);
    p->data = NULL;
    p->size = 0;
}

static void measure(Picture *p)
{
    p->w = p->h = 0;
    if (p->type == PICTYPE_BITMAP && p->handle) {
        BITMAP bm;
        if (GetObjectW(p->handle, sizeof(bm), &bm)) { p->w = abs(bm.bmWidth); p->h = abs(bm.bmHeight); }
    } else if (p->type == PICTYPE_ICON && p->handle) {
        ICONINFO ii;
        if (GetIconInfo((HICON)p->handle, &ii)) {
            BITMAP bm;
            if (ii.hbmColor && GetObjectW(ii.hbmColor, sizeof(bm), &bm)) { p->w = abs(bm.bmWidth); p->h = abs(bm.bmHeight); }
            if (ii.hbmColor) DeleteObject(ii.hbmColor);
            if (ii.hbmMask) DeleteObject(ii.hbmMask);
        }
    }
}

/* ---- IPicture ---- */
static HRESULT STDMETHODCALLTYPE pic_qi(Picture *p, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IPicture_O)) *ppv = p;
    else if (IsEqualIID(riid, &IID_IPersistStream_O) || IsEqualIID(riid, &IID_IPersist_O)) *ppv = &p->persist_vtbl;
    else { *ppv = NULL; return E_NOINTERFACE; }
    InterlockedIncrement(&p->refs);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE pic_addref(Picture *p) { return (ULONG)InterlockedIncrement(&p->refs); }
static ULONG STDMETHODCALLTYPE pic_release(Picture *p)
{
    LONG r = InterlockedDecrement(&p->refs);
    if (!r) { release_content(p); free(p); }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE pic_get_Handle(Picture *p, UINT *h)
{
    if (!h) return E_POINTER;
    *h = (UINT)(ULONG_PTR)p->handle;    /* OLE_HANDLE: USER and GDI handles fit in 32 bits */
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE pic_get_hPal(Picture *p, UINT *h)
{
    if (!h) return E_POINTER;
    *h = (UINT)(ULONG_PTR)p->pal;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE pic_get_Type(Picture *p, SHORT *t)
{
    if (!t) return E_POINTER;
    *t = (SHORT)p->type;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE pic_get_Width(Picture *p, LONG *w)
{
    if (!w) return E_POINTER;
    *w = himetric(p->w);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE pic_get_Height(Picture *p, LONG *h)
{
    if (!h) return E_POINTER;
    *h = himetric(p->h);
    return S_OK;
}
/* The source is in HIMETRIC with y up: callers pass (0, height, width, -height) for all of it */
static HRESULT STDMETHODCALLTYPE pic_Render(Picture *p, HDC dc, LONG x, LONG y, LONG cx, LONG cy, LONG xs, LONG ys,
                                            LONG cxs, LONG cys, const RECT *bounds)
{
    (void)bounds;
    if (!dc || !cx || !cy) return E_INVALIDARG;
    if (p->type == PICTYPE_ICON) {
        if (!DrawIconEx(dc, x, y, (HICON)p->handle, cx, cy, 0, NULL, DI_NORMAL)) return E_FAIL;
        return S_OK;
    }
    if (p->type != PICTYPE_BITMAP) return p->type == PICTYPE_NONE ? S_OK : E_NOTIMPL;
    LONG hw = himetric(p->w), hh = himetric(p->h);
    if (!hw || !hh) return S_OK;
    int sx = MulDiv(xs, p->w, hw), sw = MulDiv(cxs, p->w, hw);
    int sy = p->h - MulDiv(ys, p->h, hh), sh = -MulDiv(cys, p->h, hh);
    HDC mem = CreateCompatibleDC(dc);
    HGDIOBJ old = SelectObject(mem, p->handle);
    BOOL ok = StretchBlt(dc, x, y, cx, cy, mem, sx, sy, sw, sh, SRCCOPY);
    SelectObject(mem, old);
    DeleteDC(mem);
    return ok ? S_OK : E_FAIL;
}
static HRESULT STDMETHODCALLTYPE pic_set_hPal(Picture *p, UINT h) { p->pal = (HPALETTE)(ULONG_PTR)h; return S_OK; }
static HRESULT STDMETHODCALLTYPE pic_get_CurDC(Picture *p, HDC *dc)
{
    if (!dc) return E_POINTER;
    *dc = p->dc;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE pic_SelectPicture(Picture *p, HDC in, HDC *out, UINT *bmp)
{
    if (p->type != PICTYPE_BITMAP) return E_FAIL;
    HGDIOBJ old = SelectObject(in, p->handle);
    if (out) *out = p->dc;
    if (bmp) *bmp = (UINT)(ULONG_PTR)old;
    p->dc = in;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE pic_get_Keep(Picture *p, BOOL *k)
{
    if (!k) return E_POINTER;
    *k = p->keep;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE pic_put_Keep(Picture *p, BOOL k) { p->keep = k; return S_OK; }
static HRESULT STDMETHODCALLTYPE pic_PictureChanged(Picture *p) { (void)p; return S_OK; }
static HRESULT STDMETHODCALLTYPE pic_SaveAsFile(Picture *p, IStream *s, BOOL save_mem, LONG *written)
{
    (void)save_mem;
    if (!s) return E_POINTER;
    if (!p->data) return E_NOTIMPL;      /* made from a handle: no file image kept */
    ULONG n = 0;
    HRESULT hr = s->lpVtbl->Write(s, p->data, p->size, &n);
    if (written) *written = (LONG)n;
    return hr;
}
static HRESULT STDMETHODCALLTYPE pic_get_Attributes(Picture *p, DWORD *a)
{
    if (!a) return E_POINTER;
    *a = p->type == PICTYPE_ICON ? PICTURE_TRANSPARENT : 0;
    return S_OK;
}

static const void *g_pic_vtbl[] = {
    pic_qi, pic_addref, pic_release, pic_get_Handle, pic_get_hPal, pic_get_Type, pic_get_Width, pic_get_Height,
    pic_Render, pic_set_hPal, pic_get_CurDC, pic_SelectPicture, pic_get_Keep, pic_put_Keep, pic_PictureChanged,
    pic_SaveAsFile, pic_get_Attributes,
};

/* ---- decoding a file image ---- */

/* An .ico or .cur: the image nearest the system size, made an HICON (a cursor keeps its hot spot) */
static HICON load_icon_file(const BYTE *d, DWORD size)
{
    if (size < 6) return 0;
    int cursor = *(const WORD *)(d + 2) == 2, n = *(const WORD *)(d + 4);
    if (!n || 6 + (DWORD)n * 16 > size) return 0;
    int want = GetSystemMetrics(cursor ? SM_CXCURSOR : SM_CXICON);
    if (want <= 0) want = 32;
    int best = -1, bestd = 1 << 30, bestbpp = -1;
    for (int i = 0; i < n; i++) {
        const BYTE *e = d + 6 + i * 16;
        DWORD len = *(const DWORD *)(e + 8), off = *(const DWORD *)(e + 12);
        if (off >= size || len > size - off) continue;
        int w = e[0] ? e[0] : 256, bpp = cursor ? 0 : *(const WORD *)(e + 6);
        int dist = abs(w - want);
        if (dist < bestd || (dist == bestd && bpp > bestbpp)) { best = i; bestd = dist; bestbpp = bpp; }
    }
    if (best < 0) return 0;
    const BYTE *e = d + 6 + best * 16;
    DWORD len = *(const DWORD *)(e + 8), off = *(const DWORD *)(e + 12);
    if (!cursor) return CreateIconFromResourceEx((PBYTE)d + off, len, TRUE, 0x00030000, 0, 0, 0);
    BYTE *res = malloc((size_t)len + 4);           /* a cursor resource starts with its hot spot */
    if (!res) return 0;
    *(WORD *)res = *(const WORD *)(e + 4);
    *(WORD *)(res + 2) = *(const WORD *)(e + 6);
    memcpy(res + 4, d + off, len);
    HICON h = CreateIconFromResourceEx(res, len + 4, FALSE, 0x00030000, 0, 0, 0);
    free(res);
    return h;
}

/* A .bmp: a DIB section holding its pixels */
static HBITMAP load_bmp_file(const BYTE *d, DWORD size)
{
    if (size < 14 + sizeof(BITMAPINFOHEADER)) return 0;
    DWORD bits_off = *(const DWORD *)(d + 10);
    const BITMAPINFO *bi = (const BITMAPINFO *)(d + 14);
    if (bi->bmiHeader.biSize < sizeof(BITMAPINFOHEADER) || bits_off >= size) return 0;
    LONG w = bi->bmiHeader.biWidth, h = bi->bmiHeader.biHeight;
    int bpp = bi->bmiHeader.biBitCount;
    if (w <= 0 || !h || !bpp || (bi->bmiHeader.biCompression != BI_RGB && bi->bmiHeader.biCompression != 3)) return 0;
    size_t stride = (((size_t)w * bpp + 31) / 32) * 4, bytes = stride * (size_t)(h < 0 ? -h : h);
    if (bytes > size - bits_off) return 0;
    void *bits;
    HBITMAP b = CreateDIBSection(NULL, bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (b && bits) memcpy(bits, d + bits_off, bytes);
    return b;
}

/* Read all of @s (a picture's persisted form may start with "lt\0\0" and its length) */
static HRESULT read_stream(IStream *s, BYTE **out, DWORD *outlen)
{
    size_t cap = 4096, len = 0;
    BYTE *buf = malloc(cap);
    if (!buf) return E_OUTOFMEMORY;
    for (;;) {
        if (cap - len < 4096) {
            if (cap > 0x10000000) { free(buf); return E_OUTOFMEMORY; }
            BYTE *nb = realloc(buf, cap * 2);
            if (!nb) { free(buf); return E_OUTOFMEMORY; }
            buf = nb; cap *= 2;
        }
        ULONG got = 0;
        HRESULT hr = s->lpVtbl->Read(s, buf + len, (ULONG)(cap - len), &got);
        if (FAILED(hr)) { free(buf); return hr; }
        len += got;
        if (!got) break;
    }
    if (len >= 8 && !memcmp(buf, "lt\0\0", 4)) {
        DWORD n = *(DWORD *)(buf + 4);
        if (n > len - 8) n = (DWORD)(len - 8);
        memmove(buf, buf + 8, n);
        len = n;
    }
    *out = buf;
    *outlen = (DWORD)len;
    return S_OK;
}

static HRESULT load(Picture *p, IStream *s)
{
    BYTE *d;
    DWORD n;
    HRESULT hr = read_stream(s, &d, &n);
    if (FAILED(hr)) return hr;
    release_content(p);
    if (n >= 6 && !d[0] && !d[1] && (d[2] == 1 || d[2] == 2) && !d[3]) {
        p->handle = load_icon_file(d, n);
        p->type = PICTYPE_ICON;
    } else if (n >= 2 && d[0] == 'B' && d[1] == 'M') {
        p->handle = load_bmp_file(d, n);
        p->type = PICTYPE_BITMAP;
    }
    if (!p->handle) {
        free(d);
        p->type = PICTYPE_NONE;
        p->w = p->h = 0;
        return CTL_E_INVALIDPICTURE;
    }
    p->own = TRUE;
    p->data = d;
    p->size = n;
    measure(p);
    return S_OK;
}

/* ---- IPersistStream ---- */
static HRESULT STDMETHODCALLTYPE ps_qi(void *t, REFIID riid, void **ppv) { return pic_qi(of_persist(t), riid, ppv); }
static ULONG STDMETHODCALLTYPE ps_addref(void *t) { return pic_addref(of_persist(t)); }
static ULONG STDMETHODCALLTYPE ps_release(void *t) { return pic_release(of_persist(t)); }
static HRESULT STDMETHODCALLTYPE ps_GetClassID(void *t, CLSID *c)
{
    (void)t;
    if (!c) return E_POINTER;
    *c = CLSID_StdPicture_O;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ps_IsDirty(void *t) { (void)t; return S_FALSE; }
static HRESULT STDMETHODCALLTYPE ps_Load(void *t, IStream *s)
{
    if (!s) return E_POINTER;
    return load(of_persist(t), s);
}
static HRESULT STDMETHODCALLTYPE ps_Save(void *t, IStream *s, BOOL clear)
{
    (void)clear;
    Picture *p = of_persist(t);
    if (!s) return E_POINTER;
    if (!p->data) return E_NOTIMPL;
    DWORD hdr[2] = { 0x0000746C, p->size };
    HRESULT hr = s->lpVtbl->Write(s, hdr, sizeof(hdr), NULL);
    return FAILED(hr) ? hr : s->lpVtbl->Write(s, p->data, p->size, NULL);
}
static HRESULT STDMETHODCALLTYPE ps_GetSizeMax(void *t, ULARGE_INTEGER *n)
{
    if (!n) return E_POINTER;
    n->QuadPart = of_persist(t)->size + 8;
    return S_OK;
}

static const void *g_persist_vtbl[] = {
    ps_qi, ps_addref, ps_release, ps_GetClassID, ps_IsDirty, ps_Load, ps_Save, ps_GetSizeMax,
};

static Picture *new_picture(void)
{
    Picture *p = calloc(1, sizeof(Picture));
    if (!p) return NULL;
    p->vtbl = g_pic_vtbl;
    p->persist_vtbl = g_persist_vtbl;
    p->refs = 1;
    p->type = PICTYPE_UNINITIALIZED;
    return p;
}

OLEAUTAPI HRESULT WINAPI OleCreatePictureIndirect(PICTDESC *desc, REFIID riid, BOOL own, void **ppv)
{
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (desc && desc->cbSizeofstruct < 8) return E_INVALIDARG;
    Picture *p = new_picture();
    if (!p) return E_OUTOFMEMORY;
    if (desc) {
        p->type = (int)desc->picType;
        p->own = own;
        switch (p->type) {
        case PICTYPE_BITMAP: p->handle = desc->bmp.hbitmap; p->pal = desc->bmp.hpal; break;
        case PICTYPE_ICON: p->handle = desc->icon.hicon; break;
        case PICTYPE_METAFILE: p->handle = desc->wmf.hmeta; p->w = MulDiv(desc->wmf.xExt, 96, 2540);
                               p->h = MulDiv(desc->wmf.yExt, 96, 2540); break;
        case PICTYPE_ENHMETAFILE: p->handle = desc->emf.hemf; break;
        case PICTYPE_NONE: case PICTYPE_UNINITIALIZED: break;
        default: free(p); return E_INVALIDARG;
        }
        if (p->type == PICTYPE_BITMAP || p->type == PICTYPE_ICON) measure(p);
    }
    HRESULT hr = pic_qi(p, riid, ppv);
    pic_release(p);
    return hr;
}

OLEAUTAPI HRESULT WINAPI OleLoadPictureEx(IStream *s, LONG size, BOOL runmode, REFIID riid, DWORD x, DWORD y,
                                          DWORD flags, void **ppv)
{
    (void)size; (void)runmode; (void)x; (void)y; (void)flags;
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!s) return E_POINTER;
    Picture *p = new_picture();
    if (!p) return E_OUTOFMEMORY;
    HRESULT hr = load(p, s);
    if (SUCCEEDED(hr)) hr = pic_qi(p, riid, ppv);
    pic_release(p);
    return hr;
}

OLEAUTAPI HRESULT WINAPI OleLoadPicture(IStream *s, LONG size, BOOL runmode, REFIID riid, void **ppv)
{
    return OleLoadPictureEx(s, size, runmode, riid, 0, 0, 0, ppv);
}
