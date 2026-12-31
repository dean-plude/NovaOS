/*
 * pictures.c — novaui.dll's small pictures of PNG files (UiDrawPicture)
 *
 * Added, never removed (THUMBS_MAX of them at most).  The window's thread
 * asks for one (WANTED), a thread of its own makes it and hands it over
 * (READY or FAILED), and the app's windows are drawn again
 */
#include <novaui.h>
#include <stdio.h>
#include <string.h>
#include "surface.h"

#define THUMB_W    192
#define THUMB_H    108
#define THUMBS_MAX 96
#define PNG_MAX    (32u << 20)           /* bigger files are not decoded */

enum { T_FREE, T_WANTED, T_READY, T_FAILED };
typedef struct {
    char          path[UI_PATH_MAX];
    UINT32       *px;                    /* THUMB_W x THUMB_H */
    volatile int  state;
} Thumb;
static Thumb        g_thumbs[THUMBS_MAX];
static int          g_nthumbs;
static volatile int g_running;

/* @px (w x h) shrunk into a THUMB_W x THUMB_H picture, its middle cut to that shape */
static UINT32 *thumb_of(const UINT32 *px, int w, int h)
{
    UINT32 *t = nui_alloc(THUMB_W * THUMB_H * sizeof(*t), 0);
    if (!t) return NULL;
    int cw = w, ch = h;                                  /* the part used */
    if ((INT64)w * THUMB_H > (INT64)h * THUMB_W) cw = (int)((INT64)h * THUMB_W / THUMB_H);
    else                                         ch = (int)((INT64)w * THUMB_H / THUMB_W);
    int ox = (w - cw) / 2, oy = (h - ch) / 2;
    for (int y = 0; y < THUMB_H; y++) {
        int y0 = oy + y * ch / THUMB_H, y1 = oy + (y + 1) * ch / THUMB_H;
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < THUMB_W; x++) {
            int x0 = ox + x * cw / THUMB_W, x1 = ox + (x + 1) * cw / THUMB_W;
            if (x1 <= x0) x1 = x0 + 1;
            UINT32 r = 0, g = 0, b = 0, n = 0;
            int step = (x1 - x0) > 8 ? 2 : 1;            /* (every other pixel of big boxes: plenty) */
            for (int sy = y0; sy < y1; sy += step)
                for (int sx = x0; sx < x1; sx += step) {
                    UINT32 p = px[(size_t)sy * (size_t)w + (size_t)sx];
                    r += (p >> 16) & 0xFF; g += (p >> 8) & 0xFF; b += p & 0xFF; n++;
                }
            t[y * THUMB_W + x] = 0xFF000000u | (r / n) << 16 | (g / n) << 8 | (b / n);
        }
    }
    return t;
}

/* The picture in @path, decoded: the caller's to IconFree */
static GdiIcon *decoded(const char *path)
{
    UINT32 len = 0;
    void *png = UiFileLoad(path, PNG_MAX, &len);
    GdiIcon *ic = png ? IconFromPng(png, len) : NULL;
    UiFree(png);
    if (ic && IconDecode(ic, 0) && ic->img[0].pw > 0 && ic->img[0].ph > 0) return ic;
    if (ic) IconFree(ic);
    return NULL;
}

UINT32 *UiLoadPicture(const char *path, int *w, int *h)
{
    GdiIcon *ic = decoded(path);
    if (!ic) return NULL;
    UINT32 *px = ic->img[0].px;                          /* (taken out of it) */
    *w = ic->img[0].pw;
    *h = ic->img[0].ph;
    ic->img[0].px = NULL;
    IconFree(ic);
    return px;
}

static UINT32 *make(const char *path)
{
    int w, h;
    UINT32 *px = UiLoadPicture(path, &w, &h), *t = px ? thumb_of(px, w, h) : NULL;
    UiFree(px);
    return t;
}

static void thumbs(void *arg)
{
    (void)arg;
    for (;;) {
        bool any = false;
        int n = __atomic_load_n(&g_nthumbs, __ATOMIC_ACQUIRE);
        for (int i = 0; i < n; i++) {
            Thumb *t = &g_thumbs[i];
            if (__atomic_load_n(&t->state, __ATOMIC_ACQUIRE) != T_WANTED) continue;
            t->px = make(t->path);
            __atomic_store_n(&t->state, t->px ? T_READY : T_FAILED, __ATOMIC_RELEASE);
            nui_redraw();
            any = true;
        }
        if (any) continue;
        /* nothing left: stop, unless one was asked for meanwhile */
        __atomic_store_n(&g_running, 0, __ATOMIC_SEQ_CST);
        n = __atomic_load_n(&g_nthumbs, __ATOMIC_SEQ_CST);
        for (int i = 0; i < n && !any; i++) any = __atomic_load_n(&g_thumbs[i].state, __ATOMIC_SEQ_CST) == T_WANTED;
        if (!any || __atomic_exchange_n(&g_running, 1, __ATOMIC_SEQ_CST)) return;
    }
}

void UiDrawCover(GdiRect r, const UINT32 *px, int w, int h)
{
    int dw = r.w, dh = r.h;
    if ((INT64)w * r.h > (INT64)h * r.w) dw = (int)((INT64)w * r.h / h);
    else                                 dh = (int)((INT64)h * r.w / w);
    GdiRect old = GdiClipRect();
    int x0 = r.x > old.x ? r.x : old.x, y0 = r.y > old.y ? r.y : old.y;
    int x1 = r.x + r.w < old.x + old.w ? r.x + r.w : old.x + old.w;
    int y1 = r.y + r.h < old.y + old.h ? r.y + r.h : old.y + old.h;
    if (x1 <= x0 || y1 <= y0) return;
    GdiSetClip(RECT(x0, y0, x1 - x0, y1 - y0));
    GdiDrawImage(RECT(r.x - (dw - r.w) / 2, r.y - (dh - r.h) / 2, dw, dh), px, w, h);
    GdiSetClip(old);
}

bool UiDrawPicture(const char *path, GdiRect r)
{
    int i;
    for (i = 0; i < g_nthumbs; i++) if (!strcmp(g_thumbs[i].path, path)) break;
    if (i == g_nthumbs) {
        if (g_nthumbs == THUMBS_MAX) return false;
        Thumb *t = &g_thumbs[i];
        snprintf(t->path, sizeof(t->path), "%s", path);
        t->state = T_WANTED;
        __atomic_store_n(&g_nthumbs, i + 1, __ATOMIC_SEQ_CST);
        if (!__atomic_exchange_n(&g_running, 1, __ATOMIC_SEQ_CST) && !UiThread(thumbs, NULL))
            __atomic_store_n(&g_running, 0, __ATOMIC_SEQ_CST);
    }
    if (__atomic_load_n(&g_thumbs[i].state, __ATOMIC_ACQUIRE) != T_READY) return false;
    UiDrawCover(r, g_thumbs[i].px, THUMB_W, THUMB_H);
    return true;
}
