/*
 * dwm.exe — draws the desktop: every window where it is, with its frame,
 * shadow and the frosted glass behind it (Windows' Desktop Window Manager)
 *
 * The desktop starts it first of all, and again if it ends (the screen
 * stays as it was meanwhile; kernel/wm/dwm.c).  The kernel has the windows,
 * their programs' pixels and the screens (novadwm.h): it says what there is
 * and what of it changed, this draws that into a picture of the whole
 * desktop, and the kernel puts it on the screens under the pointer.
 *
 * Each frame begins with what is under every window (LAYER_DESKTOP's:
 * novashell.exe's wallpaper and icons), which is kept between frames, and
 * then come the windows from the lowest to the topmost, each one's pixels
 * inside its client area (the dock and Start are LAYER_SHELL's).
 *
 * Window frames follow Windows 11 dark mode: rounded corners, a soft
 * shadow that is stronger on the focused window, and 46x32 caption buttons
 * with hover highlights (red for close).
 */
#include <novaui.h>
#include <novashell.h>
#include <string.h>
#include "dwm/sys.h"

/* Windows 11 dark palette */
/* The title bar is a step darker than toolbars (0x20) and content (0x27),
 * with a hairline under it, so the frame reads apart from the app */
#define TITLE_ACTIVE    GDI_C(0x1A, 0x1A, 0x1C)
#define TITLE_INACTIVE  GDI_C(0x26, 0x26, 0x28)
#define TEXT_ACTIVE     GDI_C(0xFF, 0xFF, 0xFF)
#define TEXT_INACTIVE   GDI_C(0x9A, 0x9A, 0x9A)
#define BTN_HOVER       GDI_C(0x3A, 0x3A, 0x3A)
#define CLOSE_HOVER     GDI_C(0xC4, 0x2B, 0x1C)

/* Behind the sign-in screen and UAC's prompt */
#define SECURE_COLOR    GDI_C(0x0B, 0x1E, 0x3A)
#define SECURE_DIM      150

#define CORNER     8
#define BTN_W      46
#define TITLEBAR_H 32

static NovaDwmScene g_scene;

/* The desktop as it was drawn last, in device pixels, and the same with
 * only what is under every window, as it was at g_back */
static UINT32  *g_px, *g_under;
static size_t   g_bytes;
static GdiRect  g_dev;                      /* where that is: device pixels from the primary monitor's top left */
static bool     g_kept;
static unsigned g_back, g_layout;

/* A strip of a window's pixels on their way (small enough to stay in
 * the processor's cache) */
#define STRIP_PX (256 * 1024)
static UINT32  *g_strip;

static GdiRect at(NovaLayerRect r) { return RECT(r.x, r.y, r.w, r.h); }
static unsigned long long id(const NovaDwmWindow *w) { return (unsigned long long)w->id; }

/* -----------------------------------------------------------------------
 * A window
 * ----------------------------------------------------------------------- */
static void draw_button(const NovaDwmWindow *w, int part, int slot, GdiColor title_bg, GdiColor fg)
{
    GdiRect b = RECT(w->frame.x + w->frame.w - slot * BTN_W, w->frame.y, BTN_W, TITLEBAR_H);
    int rad = w->flags & DWM_W_BACKDROP ? 16 : CORNER;
    bool hot = w->hot == part;
    GdiColor bg = title_bg;
    if (hot) {
        bg = (part == DWM_B_CLOSE) ? CLOSE_HOVER : BTN_HOVER;
        GdiRect hr = b;
        if (part == DWM_B_CLOSE && !(w->flags & DWM_W_MAXIMIZED)) {
            /* follow the window's rounded top-right corner */
            GdiRoundRect(RECT(hr.x, hr.y, hr.w, hr.h + rad), rad, bg, GDI_TRANSPARENT);
            GdiFillRect(RECT(hr.x, hr.y + rad, rad, hr.h - rad), bg);
            GdiFillRect(RECT(hr.x, hr.y, rad, rad), bg);
        } else {
            GdiFillRect(hr, bg);
        }
        if (part == DWM_B_CLOSE) fg = GDI_WHITE;
    }
    int cx = b.x + b.w / 2, cy = b.y + b.h / 2;

    switch (part) {
    case DWM_B_MIN:
        GdiFillRect(RECT(cx - 5, cy, 10, 1), fg);
        break;
    case DWM_B_MAX:
        if (w->flags & DWM_W_MAXIMIZED) {         /* "restore": two overlapping squares */
            GdiRoundRect(RECT(cx - 3, cy - 7, 10, 10), 2, GDI_TRANSPARENT, fg);
            GdiRoundRect(RECT(cx - 5, cy - 5, 10, 10), 2, bg, fg);
        } else {
            GdiRoundRect(RECT(cx - 5, cy - 5, 10, 10), 2, GDI_TRANSPARENT, fg);
        }
        break;
    case DWM_B_CLOSE: {
        int x0 = (cx - 5) * 16, y0 = (cy - 5) * 16, x1 = (cx + 5) * 16, y1 = (cy + 5) * 16;
        GdiLine((GdiPoint){ x0, y0 }, (GdiPoint){ x1, y1 }, 18, fg);
        GdiLine((GdiPoint){ x0, y1 }, (GdiPoint){ x1, y0 }, 18, fg);
        break; }
    }
}

/* What its program drew, where the clip lets it through.  A window that grew
 * shows its ground until the program has drawn the rest */
static void draw_pixels(const NovaDwmWindow *w)
{
    GdiRect cr = at(w->client);
    GdiSetClip(cr);
    GdiRect c = GdiClipRect();
    int x0 = c.x > cr.x ? c.x : cr.x, y0 = c.y > cr.y ? c.y : cr.y;
    int x1 = c.x + c.w < cr.x + cr.w ? c.x + c.w : cr.x + cr.w, y1 = c.y + c.h < cr.y + cr.h ? c.y + c.h : cr.y + cr.h;
    int stride = (x1 - x0) * GDI_MAX_SCALE, n = stride > 0 ? STRIP_PX / stride / GDI_MAX_SCALE : 0;
    for (int y = y0; n > 0 && y < y1; y += n) {
        NovaDwmPixels q = { { x0 - cr.x, y - cr.y, x1 - x0, n < y1 - y ? n : y1 - y }, (unsigned long long)(uintptr_t)g_strip, stride, n * GDI_MAX_SCALE };
        int k = (int)SysDwm(id(w), DWM_PIXELS, &q);
        if (!k) break;
        (w->flags & DWM_W_GLASS ? GdiBlendBGRAScaled : GdiBlitBGRAScaled)(RECT(x0, y, q.part.w, q.part.h), g_strip, stride, k);
    }
    GdiResetClip();
}

/* The parts of a layer's window with something of the desktop's behind its pixels */
static int glass_parts(const NovaDwmWindow *w, GdiRect out[2])
{
    const NovaLayer *k = &w->look;
    if (!k->tint_alpha) return 0;
    out[0] = at(w->frame);
    for (int i = 0; i < k->nrect; i++)
        out[i] = RECT(w->frame.x + k->rect[i].x, w->frame.y + k->rect[i].y, k->rect[i].w, k->rect[i].h);
    return k->nrect ? k->nrect : 1;
}

/* Where what is behind @w shows blurred */
static int blurred_parts(const NovaDwmWindow *w, GdiRect out[2])
{
    if (w->look.layer) return w->look.blur ? glass_parts(w, out) : 0;
    out[0] = at(w->frame);
    return w->flags & DWM_W_BACKDROP ? 1 : 0;
}

/* A window's frame with room for its drop shadow */
static GdiRect painted(const NovaDwmWindow *w)
{
    GdiRect f = at(w->frame);
    return w->look.layer ? f : RECT(f.x - 24, f.y - 24, f.w + 48, f.h + 48);
}

static void draw_window(const NovaDwmWindow *w)
{
    GdiRect f = at(w->frame);
    if (w->look.layer) {
        const NovaLayer *k = &w->look;
        GdiRect r[2];
        for (int i = 0, n = glass_parts(w, r); i < n; i++) {
            if (k->blur) GdiBackdrop(r[i], k->radius, k->blur, (GdiColor)k->tint, k->tint_alpha);
            else GdiRoundAlpha(r[i], k->radius, (GdiColor)k->tint, k->tint_alpha);
        }
        draw_pixels(w);
        return;
    }
    bool acrylic = w->flags & DWM_W_BACKDROP, active = w->flags & DWM_W_ACTIVE, maximized = w->flags & DWM_W_MAXIMIZED;
    int  rad = maximized || (w->flags & DWM_W_POPUP) ? 0 : acrylic ? 16 : CORNER;
    GdiColor title_bg = active ? TITLE_ACTIVE : TITLE_INACTIVE;
    GdiColor title_fg = active ? TEXT_ACTIVE  : TEXT_INACTIVE;
    if (acrylic) title_bg = active ? GDI_C(25, 32, 54) : GDI_C(19, 25, 42);

    if ((w->flags & DWM_W_SHADOW) && !maximized)       /* under the frame, drawn next */
        GdiDropShadowAround(RECT(f.x, f.y + 3, f.w, f.h), rad,
                            active ? 18 : 10, active ? 90 : 45,
                            w->ground == GDI_TRANSPARENT ? RECT(0, 0, 0, 0) : f, rad);

    if (acrylic) GdiBackdrop(f, rad, 28, GDI_C(19, 25, 42), 194);
    else GdiRoundRect(f, rad, w->ground, GDI_TRANSPARENT);

    if (w->flags & DWM_W_TITLEBAR) {
        /* Title strip with rounded top corners and a square bottom */
        GdiRoundRect(RECT(f.x, f.y, f.w, TITLEBAR_H + rad), rad, title_bg,
                     GDI_TRANSPARENT);
        GdiFillRect(RECT(f.x, f.y + TITLEBAR_H, f.w, rad), w->ground);

        static const int order[3] = { DWM_B_CLOSE, DWM_B_MAX, DWM_B_MIN };     /* from the right edge */
        int btns = 0;
        for (int i = 0; i < 3; i++) btns += (w->buttons & order[i]) != 0;

        /* App mark + title, clipped so it never runs under the buttons */
        GdiSetClip(RECT(f.x, f.y, f.w - btns * BTN_W, TITLEBAR_H));
        static UINT32 icon[DWM_ICON_PX * DWM_ICON_PX];
        static NovaDwmTitle title;
        bool seen = GdiInClip(RECT(f.x, f.y, f.w, TITLEBAR_H));
        if (seen && (w->flags & DWM_W_ICON) && SysDwm(id(w), DWM_ICON, icon)) GdiDrawImage(RECT(f.x + 10, f.y + 8, 16, 16), icon, DWM_ICON_PX, DWM_ICON_PX);
        else GdiFillCircle(f.x + 17, f.y + 15, 4, w->accent);
        if (seen && (w->flags & DWM_W_TITLE) && SysDwm(id(w), DWM_TITLE, &title))
            GdiDrawMask(f.x + 34 - SHELL_TITLE_LEFT, f.y + (TITLEBAR_H - SHELL_TITLE_H) / 2, title.px, title.w, title.h, title.scale, title_fg);
        GdiResetClip();

        for (int i = 0, slot = 0; i < 3; i++) if (w->buttons & order[i]) draw_button(w, order[i], ++slot, title_bg, title_fg);
        GdiAlphaFill(RECT(f.x, f.y + TITLEBAR_H - 1, f.w, 1), GDI_WHITE, 20);   /* ~8% white */
    }

    /* A light hairline edge: separates the window from dark wallpapers
     * and from windows behind it */
    if ((w->flags & DWM_W_BORDER) && !maximized)
        GdiRoundBorderAlpha(f, rad, GDI_WHITE, active ? 40 : 24);

    draw_pixels(w);
}

/* -----------------------------------------------------------------------
 * A frame
 * ----------------------------------------------------------------------- */
static bool meets(GdiRect a, GdiRect b)
{
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

/* @r grown until it holds all that an acrylic window it meets blurs (its
 * backdrop reads what is under the window and somewhat around it) */
static GdiRect with_backdrops(GdiRect r)
{
    for (bool grew = true; grew; ) {
        grew = false;
        for (int i = 0; i < g_scene.windows; i++) {
            const NovaDwmWindow *w = &g_scene.window[i];
            GdiRect p[2];
            for (int k = 0, n = blurred_parts(w, p); k < n; k++) {
                GdiRect f = p[k], b = RECT(f.x - 40, f.y - 40, f.w + 80, f.h + 80);
                if (!meets(r, w->look.layer ? f : painted(w)) ||
                    (r.x <= b.x && r.y <= b.y && r.x + r.w >= b.x + b.w && r.y + r.h >= b.y + b.h)) continue;
                int x0 = r.x < b.x ? r.x : b.x, y0 = r.y < b.y ? r.y : b.y;
                int x1 = r.x + r.w > b.x + b.w ? r.x + r.w : b.x + b.w, y1 = r.y + r.h > b.y + b.h ? r.y + r.h : b.y + b.h;
                r = RECT(x0, y0, x1 - x0, y1 - y0);
                grew = true;
            }
        }
    }
    return r;
}

/* The sign-in screen or UAC's prompt, over everything.  While it has no
 * window yet, what is behind it is covered */
static void draw_secure(void)
{
    const NovaDwmWindow *up = NULL;
    for (int i = 0; i < g_scene.windows; i++) if (g_scene.window[i].look.layer == LAYER_SECURE) up = &g_scene.window[i];
    for (int i = 1; i < g_scene.monitors; i++) GdiFillRect(at(g_scene.monitor[i]), SECURE_COLOR);
    if (!up && g_scene.secure == DWM_SECURE_HIDE) GdiFillRect(at(g_scene.monitor[0]), SECURE_COLOR);
    else if (!up) GdiAlphaFill(at(g_scene.monitor[0]), GDI_BLACK, SECURE_DIM);
    else if (GdiInClip(painted(up))) draw_window(up);
}

/* What is under every window, back where @part (NULL: all) is drawn */
static void put_back(const GdiRect *part)
{
    int s = g_scene.scale, x0 = g_dev.x, y0 = g_dev.y, x1 = x0 + g_dev.w, y1 = y0 + g_dev.h;
    if (part) {
        if (part->x * s > x0) x0 = part->x * s;
        if (part->y * s > y0) y0 = part->y * s;
        if ((part->x + part->w) * s < x1) x1 = (part->x + part->w) * s;
        if ((part->y + part->h) * s < y1) y1 = (part->y + part->h) * s;
    }
    for (int y = y0; y < y1 && x0 < x1; y++) {
        size_t o = (size_t)(y - g_dev.y) * g_dev.w + (size_t)(x0 - g_dev.x);
        memcpy(g_px + o, g_under + o, (size_t)(x1 - x0) * sizeof(*g_px));
    }
}

/* Draws the scene, or only @part of it; false when that part cannot be
 * drawn alone */
static bool draw(const GdiRect *part)
{
    if (!GdiSetBounds(part)) return true;                                  /* (off the screens) */
    int n = g_scene.windows, back = 0;
    while (back < n && g_scene.window[back].look.layer == LAYER_DESKTOP) back++;
    if (g_kept) put_back(part);
    else {
        if (part) return false;                                            /* (what is kept is of a whole frame) */
        GdiFillRect(at(g_scene.desktop), SECURE_COLOR);                    /* (no shell yet, and where no monitor is) */
        for (int i = 0; i < back; i++) draw_window(&g_scene.window[i]);
        memcpy(g_under, g_px, g_bytes);
        g_kept = true;
        g_back = g_scene.back;
    }
    for (int i = back; i < n; i++) {
        const NovaDwmWindow *w = &g_scene.window[i];
        if (w->look.layer != LAYER_SECURE && GdiInClip(painted(w))) draw_window(w);
    }

    /* Where a window being dragged to a screen edge would be tiled */
    if (g_scene.snap.w) {
        GdiRoundAlpha(at(g_scene.snap), 10, GDI_C(0x9A, 0xC8, 0xF0), 70);
        GdiRoundRect(at(g_scene.snap), 10, GDI_TRANSPARENT, GDI_C(0xC8, 0xE4, 0xFF));
    }
    if (g_scene.secure) draw_secure();
    return !part || !GdiBoundsSpoiled();
}

/* Room for the desktop as the screens are now */
static bool room(void)
{
    int s = g_scene.scale;
    GdiRect d = at(g_scene.desktop);
    SysFree(g_px);
    SysFree(g_under);
    g_dev = RECT(d.x * s, d.y * s, d.w * s, d.h * s);
    g_bytes = (size_t)g_dev.w * (size_t)g_dev.h * sizeof(*g_px);
    g_px = SysRoom(g_bytes);
    g_under = SysRoom(g_bytes);
    g_kept = false;
    g_layout = g_px && g_under ? g_scene.layout : 0;
    if (!g_layout) UiLog("[DWM] No memory for a desktop of %d x %d\n", g_dev.w, g_dev.h);
    return g_layout != 0;
}

/* Draws only what changed since the last frame when that is a part of the
 * screen (most frames: a program drew in its window), so the windows
 * elsewhere and the blurs under them cost nothing; the whole otherwise */
static void frame(void)
{
    if (!g_scene.layout) return;                                           /* (no screen) */
    bool fresh = g_scene.layout != g_layout, all = g_scene.all || fresh, twice = false;
    if (fresh && !room()) { SysWait(500); return; }
    if (g_scene.back != g_back) g_kept = false;
    UiSurface(g_px, g_dev, g_scene.scale, g_scene.bgr != 0);

    /* (more than half the screen: the whole of it costs about the same) */
    GdiRect part = at(g_scene.part), screen = at(g_scene.monitor[0]);
    if ((long long)part.w * part.h * 2 > (long long)screen.w * screen.h) all = true;
    if (!all) {
        part = with_backdrops(part);
        twice = !draw(&part);
    }
    if (all || twice) draw(NULL);
    NovaDwmShow s = { g_scene.layout, all || twice, { part.x, part.y, part.w, part.h }, twice, (unsigned long long)(uintptr_t)g_px };
    /* (the arrow is there with the first frame, the others a moment later) */
    static int pointers;                    /* the kernel has them all up to this scale */
    for (int k = pointers + 1; k <= g_scene.scale; k++) SysPointers(k, true);
    SysDwm(0, DWM_SHOW, &s);
    for (; pointers < g_scene.scale; pointers++) SysPointers(pointers + 1, false);
}

int main(void)
{
    SysUrgent();
    g_strip = SysRoom(STRIP_PX * sizeof(*g_strip));
    while (g_strip && SysDwm(0, DWM_WAIT, &g_scene)) frame();
    UiLog("[DWM] Only the one that the desktop starts draws it\n");
    return 1;
}
