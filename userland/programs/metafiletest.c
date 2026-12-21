/* Metafiles (gdi32's metafile.c): an enhanced metafile recorded from GDI
 * drawing and played back scaled, with what was not drawn on left
 * transparent; its bytes, header, file and copy; one written by hand
 * with vector records (a brush, a stock pen, a rectangle) played into a
 * rectangle; a Windows metafile recorded with a map mode and window
 * extent and played through the target's viewport extent, and one
 * written by hand; and the conversions between the two kinds. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef struct { LONG mm, xExt, yExt; HANDLE hMF; } MFPICT;
HDC WINAPI CreateEnhMetaFileW(HDC ref, LPCWSTR file, const RECT *rc, LPCWSTR desc);
HANDLE WINAPI CloseEnhMetaFile(HDC dc);
BOOL WINAPI DeleteEnhMetaFile(HANDLE h);
BOOL WINAPI PlayEnhMetaFile(HDC dc, HANDLE h, const RECT *rc);
UINT WINAPI GetEnhMetaFileBits(HANDLE h, UINT n, void *out);
HANDLE WINAPI SetEnhMetaFileBits(UINT n, const BYTE *bits);
UINT WINAPI GetEnhMetaFileHeader(HANDLE h, UINT n, void *out);
UINT WINAPI GetEnhMetaFileDescriptionW(HANDLE h, UINT n, LPWSTR out);
HANDLE WINAPI GetEnhMetaFileW(LPCWSTR file);
HANDLE WINAPI CopyEnhMetaFileW(HANDLE h, LPCWSTR file);
HDC WINAPI CreateMetaFileW(LPCWSTR file);
HANDLE WINAPI CloseMetaFile(HDC dc);
BOOL WINAPI DeleteMetaFile(HANDLE h);
BOOL WINAPI PlayMetaFile(HDC dc, HANDLE h);
UINT WINAPI GetMetaFileBitsEx(HANDLE h, UINT n, void *out);
HANDLE WINAPI SetMetaFileBitsEx(UINT n, const BYTE *bits);
UINT WINAPI GetWinMetaFileBits(HANDLE h, UINT n, BYTE *out, INT map, HDC ref);
HANDLE WINAPI SetWinMetaFileBits(UINT n, const BYTE *bits, HDC ref, const void *pict);
int WINAPI SetMapMode(HDC dc, int mode);
BOOL WINAPI SetWindowExtEx(HDC dc, int x, int y, LPSIZE old);
BOOL WINAPI SetViewportExtEx(HDC dc, int x, int y, LPSIZE old);
BOOL WINAPI SetWindowOrgEx(HDC dc, int x, int y, LPPOINT old);

static int passed, failed;
#define CHECK(name, ok) do { if (ok) passed++; else { failed++; printf("FAIL: %s\n", name); } } while (0)

#define RED 0xFF0000
#define GREEN 0x00FF00
#define BLUE 0x0000FF
#define WHITE 0xFFFFFF
#define YELLOW 0xFFFF00

typedef struct { HDC dc; HBITMAP bmp, old; DWORD *px; int w, h; } SURF;

/* a 32-bit top-down surface filled with @rgb (0xRRGGBB) */
static BOOL surf(SURF *s, int w, int h, DWORD rgb)
{
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    s->w = w; s->h = h; s->px = NULL;
    s->dc = CreateCompatibleDC(NULL);
    s->bmp = CreateDIBSection(s->dc, &bi, DIB_RGB_COLORS, (void **)&s->px, NULL, 0);
    if (!s->bmp || !s->px) return FALSE;
    s->old = SelectObject(s->dc, s->bmp);
    for (int i = 0; i < w * h; i++) s->px[i] = 0xFF000000u | rgb;
    return TRUE;
}

static DWORD at(SURF *s, int x, int y)
{
    GdiFlush();
    DWORD v = s->px[y * s->w + x] & 0xFFFFFF;
    static int shown;
    if (shown++ < 64) printf("  (%d, %d): %06lX\n", x, y, (unsigned long)v);   /* (what a failure saw) */
    return v;
}

static void unsurf(SURF *s)
{
    SelectObject(s->dc, s->old);
    DeleteObject(s->bmp);
    DeleteDC(s->dc);
}

static void fill(HDC dc, int l, int t, int r, int b, COLORREF c)
{
    RECT rc = { l, t, r, b };
    HBRUSH br = CreateSolidBrush(c);
    FillRect(dc, &rc, br);
    DeleteObject(br);
}

static BYTE *put32(BYTE *p, DWORD v) { memcpy(p, &v, 4); return p + 4; }
static BYTE *put16(BYTE *p, WORD v) { memcpy(p, &v, 2); return p + 2; }
static DWORD get32(const BYTE *p) { DWORD v; memcpy(&v, p, 4); return v; }

int main(void)
{
    /* the reference device: the screen */
    int hres = GetDeviceCaps(NULL, HORZRES), vres = GetDeviceCaps(NULL, VERTRES);
    int hmm = GetDeviceCaps(NULL, HORZSIZE), vmm = GetDeviceCaps(NULL, VERTSIZE);
    CHECK("the screen's size", hres > 0 && vres > 0 && hmm > 0 && vmm > 0);

    /* ---- an enhanced metafile of GDI drawing, 100 x 80 pixels ---- */
    RECT frame = { 0, 0, (LONG)(100LL * hmm * 100 / hres), (LONG)(80LL * vmm * 100 / vres) };
    WCHAR tmp[MAX_PATH], file[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    wsprintfW(file, L"%smetafiletest.emf", tmp);
    HDC rec = CreateEnhMetaFileW(NULL, file, &frame, L"metafiletest\0two rectangles\0");
    CHECK("CreateEnhMetaFile", rec != NULL);
    fill(rec, 10, 10, 50, 40, RGB(255, 0, 0));
    fill(rec, 60, 10, 90, 40, RGB(0, 255, 0));
    HANDLE emf = CloseEnhMetaFile(rec);
    CHECK("CloseEnhMetaFile gives a metafile", emf != NULL);
    UINT n = GetEnhMetaFileBits(emf, 0, NULL);
    BYTE *bytes = n ? HeapAlloc(GetProcessHeap(), 0, n) : NULL;
    CHECK("its bytes", bytes && GetEnhMetaFileBits(emf, n, bytes) == n);
    CHECK("it starts with an EMF header", bytes && get32(bytes) == 1 && get32(bytes + 40) == 0x464D4520);
    CHECK("its size is in its header", bytes && get32(bytes + 48) == n);
    CHECK("a header, a picture and the end", bytes && get32(bytes + 52) == 3);
    BYTE hd[108];
    CHECK("GetEnhMetaFileHeader", GetEnhMetaFileHeader(emf, sizeof(hd), hd) == sizeof(hd));
    LONG *bounds = (LONG *)(hd + 8);
    CHECK("its bounds are what was drawn", bounds[0] == 10 && bounds[1] == 10 && bounds[2] == 89 && bounds[3] == 39);
    WCHAR desc[64];
    UINT nd = GetEnhMetaFileDescriptionW(emf, 64, desc);
    CHECK("its description", nd > 12 && !lstrcmpW(desc, L"metafiletest") && !lstrcmpW(desc + 13, L"two rectangles"));

    /* played twice the size: what was not drawn on stays as it was */
    SURF s;
    CHECK("a surface", surf(&s, 200, 160, BLUE));
    RECT big = { 0, 0, 200, 160 };
    CHECK("PlayEnhMetaFile", PlayEnhMetaFile(s.dc, emf, &big));
    CHECK("the red rectangle, scaled", at(&s, 60, 50) == RED);
    CHECK("the green rectangle, scaled", at(&s, 150, 50) == GREEN);
    CHECK("between them, not drawn on", at(&s, 110, 50) == BLUE);
    CHECK("its corner, not drawn on", at(&s, 4, 4) == BLUE);
    CHECK("below, not drawn on", at(&s, 60, 120) == BLUE);
    unsurf(&s);

    /* the same bytes, the file and a copy play the same */
    HANDLE again = bytes ? SetEnhMetaFileBits(n, bytes) : NULL;
    HANDLE fromfile = GetEnhMetaFileW(file);
    HANDLE copy = CopyEnhMetaFileW(emf, NULL);
    CHECK("SetEnhMetaFileBits", again != NULL);
    CHECK("GetEnhMetaFile reads the file it wrote", fromfile && GetEnhMetaFileBits(fromfile, 0, NULL) == n);
    CHECK("CopyEnhMetaFile", copy && GetEnhMetaFileBits(copy, 0, NULL) == n);
    CHECK("a surface", surf(&s, 100, 80, WHITE));
    RECT same = { 0, 0, 100, 80 };
    CHECK("PlayEnhMetaFile from its bytes", again && PlayEnhMetaFile(s.dc, again, &same));
    CHECK("the red rectangle, at its size", at(&s, 30, 25) == RED && at(&s, 75, 25) == GREEN && at(&s, 55, 25) == WHITE);
    unsurf(&s);
    CHECK("DeleteEnhMetaFile", DeleteEnhMetaFile(again) && DeleteEnhMetaFile(fromfile) && DeleteEnhMetaFile(copy));
    DeleteFileW(file);

    /* ---- an EMF written by hand: a yellow brush, the null pen, a rectangle ---- */
    BYTE v[512], *p = v;
    memset(v, 0, sizeof(v));
    p = put32(p, 1); p = put32(p, 108);
    p = put32(p, 0); p = put32(p, 0); p = put32(p, 49); p = put32(p, 49);          /* bounds */
    p = put32(p, 0); p = put32(p, 0); p = put32(p, 1000); p = put32(p, 1000);      /* frame: 10 x 10 mm */
    p = put32(p, 0x464D4520); p = put32(p, 0x10000);
    BYTE *sizes = p; p += 8;
    p = put16(p, 2); p = put16(p, 0);
    p += 12;                                                                        /* description, palette */
    p = put32(p, 1000); p = put32(p, 1000); p = put32(p, 100); p = put32(p, 100);  /* 10 pixels a millimetre */
    p += 20;
    p = put32(p, 39); p = put32(p, 24); p = put32(p, 1); p = put32(p, 0); p = put32(p, RGB(255, 255, 0)); p = put32(p, 0);
    p = put32(p, 37); p = put32(p, 12); p = put32(p, 1);
    p = put32(p, 37); p = put32(p, 12); p = put32(p, 0x80000008);                   /* NULL_PEN */
    p = put32(p, 43); p = put32(p, 24); p = put32(p, 0); p = put32(p, 0); p = put32(p, 50); p = put32(p, 50);
    p = put32(p, 14); p = put32(p, 20); p = put32(p, 0); p = put32(p, 20); p = put32(p, 20);
    put32(sizes, (DWORD)(p - v)); put32(sizes + 4, 6);
    HANDLE vec = SetEnhMetaFileBits((UINT)(p - v), v);
    CHECK("SetEnhMetaFileBits of a hand-written EMF", vec != NULL);
    CHECK("a surface", surf(&s, 100, 100, WHITE));
    RECT whole = { 0, 0, 100, 100 };
    CHECK("PlayEnhMetaFile of vector records", vec && PlayEnhMetaFile(s.dc, vec, &whole));
    CHECK("its rectangle, filled by its brush", at(&s, 25, 25) == YELLOW);
    CHECK("outside its rectangle", at(&s, 75, 75) == WHITE);
    unsurf(&s);
    DeleteEnhMetaFile(vec);

    /* ---- a Windows metafile: a window of 100 x 100, the left half red ---- */
    HDC wrec = CreateMetaFileW(NULL);
    CHECK("CreateMetaFile", wrec != NULL);
    SetMapMode(wrec, MM_ANISOTROPIC);
    SetWindowOrgEx(wrec, 0, 0, NULL);
    SetWindowExtEx(wrec, 100, 100, NULL);
    fill(wrec, 0, 0, 50, 100, RGB(255, 0, 0));
    HANDLE wmf = CloseMetaFile(wrec);
    CHECK("CloseMetaFile gives a metafile", wmf != NULL);
    UINT wn = GetMetaFileBitsEx(wmf, 0, NULL);
    BYTE *wbytes = wn ? HeapAlloc(GetProcessHeap(), 0, wn) : NULL;
    CHECK("its bytes", wbytes && GetMetaFileBitsEx(wmf, wn, wbytes) == wn);
    CHECK("a WMF header", wbytes && *(WORD *)wbytes == 1 && *(WORD *)(wbytes + 2) == 9 && *(WORD *)(wbytes + 4) == 0x300);
    CHECK("its size in words", wbytes && get32(wbytes + 6) * 2 == wn);
    CHECK("a surface", surf(&s, 200, 200, BLUE));
    SetMapMode(s.dc, MM_ANISOTROPIC);
    SetViewportExtEx(s.dc, 200, 200, NULL);
    CHECK("PlayMetaFile", PlayMetaFile(s.dc, wmf));
    CHECK("the left half, scaled to the viewport", at(&s, 50, 100) == RED && at(&s, 95, 190) == RED);
    CHECK("the right half, not drawn on", at(&s, 150, 100) == BLUE);
    unsurf(&s);

    /* a WMF written by hand: a green brush, a rectangle */
    BYTE w[128];
    WORD *q = (WORD *)w;
    memset(w, 0, sizeof(w));
    q[0] = 1; q[1] = 9; q[2] = 0x300; q += 9;                                       /* (sizes below) */
    q[0] = 7; q[1] = 0; q[2] = 0x02FC; q[3] = 0; q[4] = 0xFF00; q[5] = 0; q[6] = 0; q += 7;   /* green: 0x0000FF00 */
    q[0] = 4; q[1] = 0; q[2] = 0x012D; q[3] = 0; q += 4;
    q[0] = 7; q[1] = 0; q[2] = 0x041B; q[3] = 30; q[4] = 30; q[5] = 10; q[6] = 10; q += 7;
    q[0] = 3; q[1] = 0; q[2] = 0; q += 3;
    UINT wlen = (UINT)((BYTE *)q - w);
    put32(w + 6, wlen / 2); *(WORD *)(w + 10) = 1; put32(w + 12, 7);
    HANDLE hand = SetMetaFileBitsEx(wlen, w);
    CHECK("SetMetaFileBitsEx", hand != NULL);
    CHECK("a surface", surf(&s, 50, 50, WHITE));
    CHECK("PlayMetaFile of vector records", hand && PlayMetaFile(s.dc, hand));
    CHECK("its rectangle, filled green", at(&s, 20, 20) == GREEN);
    CHECK("outside it", at(&s, 40, 40) == WHITE);
    unsurf(&s);
    CHECK("DeleteMetaFile", DeleteMetaFile(hand));

    /* ---- the conversions ---- */
    UINT cn = GetWinMetaFileBits(emf, 0, NULL, MM_ANISOTROPIC, NULL);
    BYTE *conv = cn ? HeapAlloc(GetProcessHeap(), 0, cn) : NULL;
    CHECK("GetWinMetaFileBits", conv && GetWinMetaFileBits(emf, cn, conv, MM_ANISOTROPIC, NULL) == cn);
    HANDLE cw = conv ? SetMetaFileBitsEx(cn, conv) : NULL;
    CHECK("... gives a Windows metafile", cw != NULL);
    CHECK("a surface", surf(&s, 80, 30, BLUE));
    SetMapMode(s.dc, MM_ANISOTROPIC);
    SetViewportExtEx(s.dc, 80, 30, NULL);
    CHECK("PlayMetaFile of the converted EMF", cw && PlayMetaFile(s.dc, cw));
    CHECK("its red rectangle", at(&s, 20, 15) == RED && at(&s, 65, 15) == GREEN && at(&s, 45, 15) == BLUE);
    unsurf(&s);
    MFPICT pict = { MM_ANISOTROPIC, (LONG)(100LL * hmm * 100 / hres), (LONG)(100LL * vmm * 100 / vres), NULL };
    HANDLE ce = wbytes ? SetWinMetaFileBits(wn, wbytes, NULL, &pict) : NULL;
    CHECK("SetWinMetaFileBits", ce != NULL);
    CHECK("a surface", surf(&s, 100, 100, BLUE));
    RECT r100 = { 0, 0, 100, 100 };
    CHECK("PlayEnhMetaFile of the converted WMF", ce && PlayEnhMetaFile(s.dc, ce, &r100));
    CHECK("its left half red", at(&s, 25, 50) == RED && at(&s, 75, 50) == BLUE);
    unsurf(&s);
    if (cw) DeleteMetaFile(cw);
    if (ce) DeleteEnhMetaFile(ce);

    CHECK("DeleteEnhMetaFile", DeleteEnhMetaFile(emf));
    CHECK("DeleteMetaFile of the recording", DeleteMetaFile(wmf));
    printf("metafiletest: %d passed, %d failed\n", passed, failed);
    return failed != 0;
}
