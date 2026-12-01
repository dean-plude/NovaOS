#include "theme_frame.h"
#include "theme_frame_dc.h"
#include "../../../kernel/gdi/raster.h"
#include <string.h>

/* Standard WINDOW parts from vsstyle.h. */
enum {
    WP_CAPTION = 1, WP_MAXCAPTION = 5, WP_FRAMELEFT = 7, WP_FRAMERIGHT = 8,
    WP_FRAMEBOTTOM = 9, WP_MINBUTTON = 15, WP_MAXBUTTON = 17, WP_CLOSEBUTTON = 18,
    WP_RESTOREBUTTON = 21,
};

typedef struct {
    void *theme;
    GdiRect client;
} FrameTheme;

static GdiRect intersection(GdiRect a, GdiRect b)
{
    int left = a.x > b.x ? a.x : b.x, top = a.y > b.y ? a.y : b.y;
    int right = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    int bottom = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    return RECT(left, top, right - left, bottom - top);
}

static NovaThemeRect translate(GdiRect bounds, GdiRect clip, int scale)
{
    int x = (bounds.x - clip.x) * scale, y = (bounds.y - clip.y) * scale;
    return (NovaThemeRect){x, y, x + bounds.w * scale, y + bounds.h * scale};
}

static bool draw_part(FrameTheme *theme, int part, int state, GdiRect bounds,
                      const char *title, GdiRect text)
{
    if (bounds.w <= 0 || bounds.h <= 0) return true;
    const GdiRenderTarget *target = GdiRasterGetTarget();
    int scale = target->scale;
    GdiRect screen = RECT(target->x0 / scale, target->y0 / scale,
                          (target->x1 - target->x0) / scale, (target->y1 - target->y0) / scale);
    GdiRect clip = intersection(intersection(bounds, GdiClipRect()), screen);
    if (clip.w <= 0 || clip.h <= 0) return true;
    int width = clip.w * scale, height = clip.h * scale, stride;
    UINT32 *dib = NovaWmFrameDib(width, height, &stride);
    if (!dib) return false;
    const UINT32 *src = target->base + (size_t)(clip.y * scale - target->y0) * target->stride +
                        clip.x * scale - target->x0;
    for (int y = 0; y < height; ++y) {
        const UINT32 *row = src + (size_t)y * target->stride;
        UINT32 *dest = dib + (size_t)y * stride;
        if (target->bgr) {
            for (int x = 0; x < width; ++x)
                dest[x] = ((row[x] & 0xFF) << 16) | (row[x] & 0xFF00) | ((row[x] >> 16) & 0xFF);
        } else memcpy(dest, row, (size_t)width * sizeof(*dest));
    }
    if (!NovaWmDrawFrameDib(theme->theme, part, state, translate(bounds, clip, scale),
                            width, height, title, translate(text, clip, scale))) return false;
    /* UXTheme draws into a Win32 DIB (AARRGGBB), while the kernel blitter's
     * BGRA input is swapped for the physical BGR framebuffer. Counter-swap
     * here so traffic-light PNGs retain their intended red/yellow/green. */
    if (target->bgr) {
        for (int y = 0; y < height; ++y) {
            UINT32 *row = dib + (size_t)y * stride;
            for (int x = 0; x < width; ++x)
                row[x] = (row[x] & 0xFF00FF00u) | ((row[x] & 0x00FF0000u) >> 16) |
                         ((row[x] & 0x000000FFu) << 16);
        }
    }
    GdiBlitBGRAScaled(clip, dib, stride, scale);
    return true;
}

static bool caption(void *context, const WmFrame *frame, GdiRect bounds, GdiRect text)
{
    int part = frame->maximized ? WP_MAXCAPTION : WP_CAPTION;
    return draw_part(context, part, frame->active ? 1 : 2, bounds, frame->title, text);
}

static bool button(void *context, const WmFrame *frame, int hit, GdiRect bounds)
{
    int part = hit == HT_CLOSE ? WP_CLOSEBUTTON : hit == HT_MIN ? WP_MINBUTTON :
               frame->maximized ? WP_RESTOREBUTTON : WP_MAXBUTTON;
    int state = frame->active ? 1 : 5;
    if (frame->hover == hit) state += frame->caption_pressed ? 2 : 1;
    return draw_part(context, part, state, bounds, NULL, (GdiRect){0});
}

static bool border(void *context, const WmFrame *frame)
{
    FrameTheme *style = context;
    GdiRect r = frame->rect, c = style->client;
    int state = frame->active ? 1 : 2;
    int bottom = r.y + r.h;
    int radius = frame->maximized || frame->popup ? 0 : frame->metrics.corner_radius;
    int side_bottom = bottom - radius;
    GdiRect left = RECT(r.x, c.y, c.x - r.x, side_bottom - c.y);
    GdiRect right = RECT(c.x + c.w, c.y, r.x + r.w - c.x - c.w, side_bottom - c.y);
    int foot_height = bottom - (c.y + c.h);
    GdiRect foot = RECT(r.x + radius, bottom - foot_height, r.w - 2 * radius, foot_height);
    bool drawn = draw_part(style, WP_FRAMELEFT, state, left, NULL, (GdiRect){0}) &&
                 draw_part(style, WP_FRAMERIGHT, state, right, NULL, (GdiRect){0}) &&
                 draw_part(style, WP_FRAMEBOTTOM, state, foot, NULL, (GdiRect){0});
    /* Rounded base fill is drawn before the client surface. Stop the themed
     * rails at the lower arc and let the frame's rounded outline finish it. */
    return drawn && radius == 0;
}

void NovaWmDrawFrame(const WmFrame *frame, GdiRect client, WmDrawFrameIcon icon, void *context)
{
    static const WmFramePainter painter = {caption, button, border};
    FrameTheme style = {.client = client};
    if (!frame->acrylic && (frame->style & WS_TITLEBAR))
        style.theme = NovaWmOpenFrameTheme(96 * GdiScale());
    WmDrawFrameWithPainter(frame, icon, context, style.theme ? &painter : NULL, &style);
    if (style.theme) NovaWmCloseFrameTheme(style.theme);
}
