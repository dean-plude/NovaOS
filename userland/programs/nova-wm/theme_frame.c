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
    void *theme, *dwm;
    bool dwm_caption;
    GdiRect frame, client;
    int top_radius;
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

static void preserve_top_corners(const FrameTheme *style, const GdiRenderTarget *target,
                                 GdiRect clip, UINT32 *dib, int stride, const UINT32 *src)
{
    int scale = target->scale;
    int radius = style->top_radius * scale;
    int top = (clip.y - style->frame.y) * scale;
    if (radius <= 0 || top < 0 || top >= radius) return;
    int left = (clip.x - style->frame.x) * scale;
    int frame_width = style->frame.w * scale;
    int width = clip.w * scale;
    for (int y = 0; y < clip.h * scale && top + y < radius; ++y) {
        int dy = 2 * (radius - top - y) - 1;
        int inset = 0;
        for (; inset < radius; ++inset) {
            int dx = 2 * (radius - inset) - 1;
            if (dx * dx + dy * dy <= 4 * radius * radius) break;
        }
        UINT32 *row = dib + (size_t)y * stride;
        const UINT32 *background = src + (size_t)y * target->stride;
        for (int x = 0; x < width; ++x) {
            if (left + x >= inset && left + x < frame_width - inset) continue;
            UINT32 pixel = background[x];
            /* The subsequent blit swaps channels when the target is BGR. */
            row[x] = target->bgr ? ((pixel & 0xFF) << 16) | (pixel & 0xFF00) |
                                   ((pixel >> 16) & 0xFF) : pixel;
        }
    }
}

static bool draw_part(const FrameTheme *style, void *theme, bool dwm,
                      int part, int state, int glyph, GdiRect bounds,
                      const char *title, GdiRect text)
{
    if (!theme) return false;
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
    NovaThemeRect destination = translate(bounds, clip, scale);
    NovaThemeRect label = translate(text, clip, scale);
    bool drawn = dwm ? NovaWmDrawDwmFrameDib(theme, part, state, glyph, destination,
                                            width, height, title, label)
                     : NovaWmDrawFrameDib(theme, part, state, destination,
                                          width, height, title, label);
    if (!drawn) return false;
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
    preserve_top_corners(style, target, clip, dib, stride, src);
    GdiBlitBGRAScaled(clip, dib, stride, scale);
    return true;
}

static bool caption(void *context, const WmFrame *frame, GdiRect bounds, GdiRect text)
{
    FrameTheme *style = context;
    int state = frame->active ? 1 : 2;
    int dwm_part = frame->maximized ? DWM_TOPFRAME_NO_SHADOW : DWM_TOPFRAME;
    style->dwm_caption = draw_part(style, style->dwm, true, dwm_part, state, 0,
                                   bounds, frame->title, text);
    if (!style->dwm_caption && frame->maximized)
        style->dwm_caption = draw_part(style, style->dwm, true, DWM_TOPFRAME, state, 0,
                                       bounds, frame->title, text);
    if (style->dwm_caption) return true;
    int part = frame->maximized ? WP_MAXCAPTION : WP_CAPTION;
    return draw_part(style, style->theme, false, part, state, 0, bounds, frame->title, text);
}

static bool button(void *context, const WmFrame *frame, int hit, GdiRect bounds)
{
    FrameTheme *style = context;
    int interaction = frame->hover == hit ? (frame->caption_pressed ? 3 : 2) : 1;
    if (style->dwm_caption) {
        int plate = hit == HT_CLOSE ? (frame->active ? DWM_CLOSE_ACTIVE : DWM_CLOSE_INACTIVE)
                                    : (frame->active ? DWM_BUTTON_ACTIVE : DWM_BUTTON_INACTIVE);
        int glyph = hit == HT_CLOSE ? DWM_CLOSE_GLYPH96 : hit == HT_MIN ? DWM_MIN_GLYPH96 :
                    frame->maximized ? DWM_RESTORE_GLYPH96 : DWM_MAX_GLYPH96;
        int dpi = 96 * GdiScale();
        int variant = dpi >= 192 ? 3 : dpi >= 144 ? 2 : dpi >= 120 ? 1 : 0;
        return draw_part(style, style->dwm, true, plate, interaction, glyph + variant,
                         bounds, NULL, (GdiRect){0});
    }
    int part = hit == HT_CLOSE ? WP_CLOSEBUTTON : hit == HT_MIN ? WP_MINBUTTON :
               frame->maximized ? WP_RESTOREBUTTON : WP_MAXBUTTON;
    int state = (frame->active ? 0 : 4) + interaction;
    return draw_part(style, style->theme, false, part, state, 0, bounds, NULL, (GdiRect){0});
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
    bool dwm = style->dwm_caption;
    void *theme = dwm ? style->dwm : style->theme;
    bool drawn = draw_part(style, theme, dwm, dwm ? DWM_LEFTFRAME : WP_FRAMELEFT,
                           state, 0, left, NULL, (GdiRect){0}) &&
                 draw_part(style, theme, dwm, dwm ? DWM_RIGHTFRAME : WP_FRAMERIGHT,
                           state, 0, right, NULL, (GdiRect){0}) &&
                 draw_part(style, theme, dwm, dwm ? DWM_BOTTOMFRAME : WP_FRAMEBOTTOM,
                           state, 0, foot, NULL, (GdiRect){0});
    /* Rounded base fill is drawn before the client surface. Stop the themed
     * rails at the lower arc and let the frame's rounded outline finish it. */
    return drawn && radius == 0;
}

void NovaWmDrawFrame(const WmFrame *frame, GdiRect client, WmDrawFrameIcon icon, void *context)
{
    static const WmFramePainter painter = {caption, button, border};
    FrameTheme style = {.frame = frame->rect, .client = client};
    if (!frame->acrylic && (frame->style & WS_TITLEBAR)) {
        if (!frame->maximized && !frame->popup) {
            int radius = frame->metrics.caption_height ? frame->metrics.corner_radius
                                                       : WmFrameGetMetrics().corner_radius;
            int limit = frame->rect.w < frame->rect.h ? frame->rect.w / 2 : frame->rect.h / 2;
            style.top_radius = radius < limit ? radius : limit;
        }
        style.theme = NovaWmOpenFrameTheme(96 * GdiScale());
        style.dwm = NovaWmOpenDwmFrameTheme(96 * GdiScale());
    }
    WmDrawFrameWithPainter(frame, icon, context, (style.dwm || style.theme) ? &painter : NULL, &style);
    if (style.theme) NovaWmCloseFrameTheme(style.theme);
}
