/* userland/programs/dwm.c with the kernel's half played here: windows that
 * move, change and close at random, on one or two monitors.  The screen only
 * gets the parts that dwm.exe says it drew, and must always be what drawing
 * everything anew gives.  argv: seed, steps, [a .ppm of the last screen] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define main dwm_main
#include "../../userland/programs/dwm.c"
#undef main
#include "../../userland/novaui/raster.c"
#include "../../userland/novaui/surface.c"
#include <stdlib.h>

void *nui_alloc(unsigned long long n, int zero) { return zero ? calloc(1, n) : malloc(n); }
void  nui_release(void *p) { free(p); }
void  nui_redraw(void) {}
void  nui_client_size(void *hwnd, int *w, int *h) { (void)hwnd; *w = *h = 1; }
unsigned nui_modifiers(void) { return 0; }
void  UiLog(const char *fmt, ...) { (void)fmt; }
void  SysUrgent(void) {}
void  SysWait(unsigned ms) { (void)ms; }
void  SysPointers(int scale, bool arrow) { (void)scale; (void)arrow; }
void *SysRoom(unsigned long long n) { return calloc(1, n); }
void  SysFree(void *p) { free(p); }

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static unsigned g_rand;
static int below(int n) { g_rand = g_rand * 1103515245u + 12345; return (int)((g_rand >> 12) % (unsigned)n); }

/* What a window's program drew: a colour of its own and a grid, at one or
 * two pixels per logical one; it has @w x @h of its client area so far */
static struct { int k, w, h; unsigned look; } g_prog[DWM_WINDOWS + 1];
static UINT32 *g_screen;
static int g_parts, g_wholes;

static UINT32 pixel(int i, int x, int y)
{
    UINT32 v = g_prog[i].look * 2654435761u ^ (UINT32)((x / 7 * 31 + y / 5 * 17) * 0x010305);
    if (!(g_scene.window[i].flags & DWM_W_GLASS)) return v;
    UINT32 a = v >> 24, c = 0;
    for (int b = 0; b < 24; b += 8) c |= (v >> b & 0xFF) * a / 255 << b;        /* (multiplied by its opacity) */
    return a << 24 | c;
}

unsigned long long SysDwm(unsigned long long arg, unsigned op, void *ptr)
{
    int i = 0;
    if (op != DWM_SHOW) for (; i < g_scene.windows && (unsigned)g_scene.window[i].id != arg; i++) {}
    CHECK(op == DWM_SHOW || i < g_scene.windows);
    if (op == DWM_PIXELS) {
        NovaDwmPixels *q = ptr;
        int k = g_prog[i].k;
        CHECK(q->part.x >= 0 && q->part.y >= 0 && q->part.w > 0 && q->part.h > 0);
        CHECK(q->part.x + q->part.w <= g_scene.window[i].client.w && q->part.y + q->part.h <= g_scene.window[i].client.h);
        if (q->part.w > g_prog[i].w - q->part.x) q->part.w = g_prog[i].w - q->part.x;
        if (q->part.h > g_prog[i].h - q->part.y) q->part.h = g_prog[i].h - q->part.y;
        if (q->part.w <= 0 || q->part.h <= 0) return 0;
        CHECK(q->part.w * k <= q->stride && q->part.h * k <= q->rows && (size_t)q->stride * q->rows <= STRIP_PX);
        UINT32 *out = (UINT32 *)(uintptr_t)q->out;
        for (int y = 0; y < q->part.h * k; y++)
            for (int x = 0; x < q->part.w * k; x++) out[(size_t)y * q->stride + x] = pixel(i, q->part.x * k + x, q->part.y * k + y);
        return (unsigned long long)k;
    }
    if (op == DWM_ICON) {
        for (int p = 0; p < DWM_ICON_PX * DWM_ICON_PX; p++) ((UINT32 *)ptr)[p] = 0xFF000000u | (UINT32)arg * 77;
        return 1;
    }
    if (op == DWM_TITLE) {
        NovaDwmTitle *t = ptr;
        t->w = 120; t->h = 32; t->scale = 2;
        for (int p = 0; p < t->w * t->h; p++) t->px[p] = (unsigned char)(p * 5);
        return 1;
    }
    CHECK(op == DWM_SHOW);
    const NovaDwmShow *s = ptr;
    CHECK(s->layout == g_scene.layout && (UINT32 *)(uintptr_t)s->px == g_px);
    int k = g_scene.scale, x0 = g_dev.x, y0 = g_dev.y, x1 = x0 + g_dev.w, y1 = y0 + g_dev.h;
    if (!s->all) {
        x0 = imax(x0, s->part.x * k); x1 = imin(x1, (s->part.x + s->part.w) * k);
        y0 = imax(y0, s->part.y * k); y1 = imin(y1, (s->part.y + s->part.h) * k);
    }
    *(s->all ? &g_wholes : &g_parts) += 1;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            size_t o = (size_t)(y - g_dev.y) * g_dev.w + (size_t)(x - g_dev.x);
            g_screen[o] = g_px[o];
        }
    return 1;
}

/* The screens: @two: a smaller one left of the primary one, so that some of
 * the desktop is on neither */
static void screens(int scale, bool two, bool bgr)
{
    g_scene.layout++;
    g_scene.scale = scale;
    g_scene.bgr = bgr;
    g_scene.monitors = two ? 2 : 1;
    g_scene.monitor[0] = (NovaLayerRect){ 0, 0, 640, 400 };
    g_scene.monitor[1] = (NovaLayerRect){ -320, 60, 320, 240 };
    g_scene.desktop = two ? (NovaLayerRect){ -320, 0, 960, 400 } : g_scene.monitor[0];
    free(g_screen);
    g_screen = calloc((size_t)g_scene.desktop.w * g_scene.desktop.h * scale * scale, sizeof(*g_screen));
    CHECK(g_screen);
}

static void client_of(NovaDwmWindow *w)
{
    int top = w->flags & DWM_W_TITLEBAR ? TITLEBAR_H : 0, b = (w->flags & DWM_W_BORDER) && !(w->flags & DWM_W_MAXIMIZED) ? 1 : 0;
    w->client = (NovaLayerRect){ w->frame.x + b, w->frame.y + top, w->frame.w - 2 * b, w->frame.h - top - b };
}

/* (what changes beside glass, not under it, colours its edge a little: that
 * waits until the glass is drawn for another reason) */
static bool near(UINT32 a, UINT32 b)
{
    for (int k = 0; k < 24; k += 8) if (iabs((int)(a >> k & 0xFF) - (int)(b >> k & 0xFF)) > 8) return false;
    return true;
}

static int g_ids;
static void open_window(int i, int layer)
{
    NovaDwmWindow *w = &g_scene.window[i];
    memset(w, 0, sizeof(*w));
    w->id = ++g_ids;
    w->frame = (NovaLayerRect){ below(700) - 300, below(380) - 20, 60 + below(400), 50 + below(250) };
    w->ground = (unsigned)below(0x1000000);
    w->accent = 0xD47800;
    w->look.layer = layer;
    if (layer == LAYER_DESKTOP) w->frame = g_scene.monitor[0];
    else if (layer) {
        w->flags = DWM_W_GLASS;
        w->look.radius = 12;
        w->look.blur = below(2) * 18;
        w->look.tint = 0x1C1C20;
        w->look.tint_alpha = 120;
        w->look.nrect = below(3);
        w->look.rect[0] = (NovaLayerRect){ 4, 4, 40, 30 };
        w->look.rect[1] = (NovaLayerRect){ 20, 36, 30, 10 };
    } else if (!below(4)) w->flags = DWM_W_POPUP | DWM_W_SHADOW;
    else {
        w->flags = DWM_W_TITLEBAR | DWM_W_BORDER | DWM_W_SHADOW | DWM_W_TITLE | (below(2) ? DWM_W_ICON : 0);
        w->buttons = DWM_B_CLOSE | below(2) * DWM_B_MAX | below(2) * DWM_B_MIN;
        if (!below(3)) w->flags |= DWM_W_GLASS | DWM_W_BACKDROP;
    }
    client_of(w);
    g_prog[i].k = 1 + below(2);
    g_prog[i].w = w->client.w - below(2) * 9;
    g_prog[i].h = w->client.h - below(2) * 9;
    g_prog[i].look = (unsigned)g_ids;
}

static void step(void)
{
    int n = g_scene.windows, i = 1 + below(n - 1);
    NovaDwmWindow *w = &g_scene.window[i];
    g_scene.all = 1;
    g_scene.part = (NovaLayerRect){ 0, 0, 0, 0 };
    switch (below(14)) {
    case 0:                                             /* a window goes, another comes */
        if (w->look.layer == LAYER_NORMAL) open_window(i, LAYER_NORMAL);
        break;
    case 1:                                             /* one moves */
        w->frame.x += below(61) - 30;
        w->frame.y += below(61) - 30;
        client_of(w);
        break;
    case 2: w->flags ^= DWM_W_ACTIVE; break;
    case 3: w->hot = w->buttons & (1 << below(3)); break;
    case 4: g_prog[0].look += 1000; g_scene.back++; break;      /* the wallpaper */
    case 5: g_scene.secure = below(3); break;
    case 6: g_scene.snap = below(2) ? (NovaLayerRect){ 8, 8, 300, 380 } : (NovaLayerRect){ 0, 0, 0, 0 }; break;
    default: {                                          /* its program draws: that part, the same elsewhere */
        unsigned was = g_prog[i].look;
        g_scene.all = 0;
        g_prog[i].look += 7777;
        g_scene.part = w->client;
        if (below(3)) break;
        g_prog[i].look = was;                           /* (or nothing new, and a part of no window in particular) */
        g_scene.part = (NovaLayerRect){ below(900) - 400, below(500) - 50, below(200), below(150) };
        break; }
    }
}

int main(int argc, char **argv)
{
    g_rand = argc > 1 ? (unsigned)atoi(argv[1]) * 7919u + 1 : 1;
    int steps = argc > 2 ? atoi(argv[2]) : 100;
    g_strip = SysRoom(STRIP_PX * sizeof(*g_strip));
    screens(1 + below(2), below(2), below(2));
    g_scene.windows = 7;
    for (int i = 0; i < 7; i++) open_window(i, i == 0 ? LAYER_DESKTOP : i == 5 ? LAYER_SHELL : i == 6 ? LAYER_SECURE : LAYER_NORMAL);
    for (int s = 0; s < steps; s++) {
        if (s && !below(40)) { screens(1 + below(2), below(2), below(2)); g_scene.window[0].frame = g_scene.monitor[0]; client_of(&g_scene.window[0]); g_prog[0].w = 640; g_prog[0].h = 400; }
        else if (s) step();
        frame();
        UINT32 *all = malloc(g_bytes), *kept = g_px, *under = g_under;
        bool was = g_kept;
        g_px = all;                                     /* drawn anew, on nothing */
        g_under = malloc(g_bytes);
        memset(g_px, 0, g_bytes);
        g_kept = false;
        UiSurface(g_px, g_dev, g_scene.scale, g_scene.bgr != 0);
        CHECK(draw(NULL));
        for (size_t p = 0; p < g_bytes / 4; p++) {
            if (near(g_screen[p], all[p])) continue;
            printf("FAIL step %d: the screen has %06x at (%d, %d), not %06x\n", s, g_screen[p],
                   (int)(p % g_dev.w) + g_dev.x, (int)(p / g_dev.w) + g_dev.y, all[p]);
            return 1;
        }
        free(g_under);
        free(all);
        g_px = kept; g_under = under; g_kept = was;
    }
    if (argc > 3) {
        FILE *f = fopen(argv[3], "wb");
        fprintf(f, "P6 %d %d 255\n", g_dev.w, g_dev.h);
        for (size_t p = 0; p < g_bytes / 4; p++) {
            UINT32 v = g_screen[p];
            if (g_scene.bgr) v = (v >> 16 & 0xFF) | (v & 0xFF00) | (v & 0xFF) << 16;
            fwrite(&v, 1, 3, f);
        }
        fclose(f);
    }
    printf("ok: %d parts, %d whole\n", g_parts, g_wholes);
    return 0;
}
