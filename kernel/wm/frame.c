/* Desktop window decorations, independent of window ownership and input. */
#include "frame.h"
#include "geometry.h"
#include "../../include/nova_icon_glyph_view.h"

/* Windows 11 dark palette */
/* The title bar is a step darker than toolbars (0x20) and content (0x27),
 * with a hairline under it, so the frame reads apart from the app */
#define TITLE_ACTIVE    GDI_C(0x1A, 0x1A, 0x1C)
#define TITLE_INACTIVE  GDI_C(0x26, 0x26, 0x28)
#define TEXT_ACTIVE     GDI_C(0xFF, 0xFF, 0xFF)
#define TEXT_INACTIVE   GDI_C(0x9A, 0x9A, 0x9A)
#define BTN_HOVER       GDI_C(0x3A, 0x3A, 0x3A)
#define CLOSE_HOVER     GDI_C(0xC4, 0x2B, 0x1C)

#define CORNER   8
#define DEFAULT_BUTTON_W 46
#define DEFAULT_BUTTON_H WM_TITLEBAR_H

static WmFrameMetrics frame_metrics = {
    WM_TITLEBAR_H, DEFAULT_BUTTON_W, 0, DEFAULT_BUTTON_H, 0, 0,
    WM_FRAME_BUTTONS_RIGHT, WM_FRAME_TITLE_LEFT, CORNER,
};

static const WmFrameMetrics default_metrics = {
    WM_TITLEBAR_H, DEFAULT_BUTTON_W, 0, DEFAULT_BUTTON_H, 0, 0,
    WM_FRAME_BUTTONS_RIGHT, WM_FRAME_TITLE_LEFT, CORNER,
};

WmFrameMetrics WmFrameGetMetrics(void) { return frame_metrics; }
int WmFrameCaptionHeight(void) { return frame_metrics.caption_height; }

bool WmFrameSetMetrics(const WmFrameMetrics *m)
{
    if (!m || m->caption_height < 16 || m->caption_height > 128 ||
        m->button_width < 12 || m->button_width > 96 ||
        (m->close_button_width && (m->close_button_width < 12 || m->close_button_width > 96)) ||
        m->button_height < 12 || m->button_height > m->caption_height ||
        m->button_gap < 0 || m->button_gap > 32 || m->button_inset < 0 || m->button_inset > 128 ||
        (m->button_side != WM_FRAME_BUTTONS_RIGHT && m->button_side != WM_FRAME_BUTTONS_LEFT) ||
        (m->title_alignment != WM_FRAME_TITLE_LEFT && m->title_alignment != WM_FRAME_TITLE_CENTER) ||
        m->corner_radius < 0 || m->corner_radius > 32) return false;
    frame_metrics = *m;
    return true;
}

bool WmFrameHasButton(UINT32 style, bool fixed_size, int part)
{
    if (!(style & WS_TITLEBAR)) return false;
    if (part == HT_CLOSE) return (style & WS_CLOSEBTN) != 0;
    if (part == HT_MAX && fixed_size) return false;
    return (style & WS_MINMAXBTN) != 0;
}

GdiRect WmFrameButtonRectWithMetrics(GdiRect f, UINT32 style, bool fixed_size, int part,
                                     const WmFrameMetrics *requested)
{
    const WmFrameMetrics *m = requested && requested->caption_height ? requested : &default_metrics;
    int close_width = m->close_button_width ? m->close_button_width : m->button_width;
    if (m->button_side == WM_FRAME_BUTTONS_LEFT) {
        static const int order[] = {HT_CLOSE, HT_MIN, HT_MAX};
        int x = f.x + m->button_inset;
        for (unsigned i = 0; i < sizeof(order) / sizeof(order[0]); ++i) {
            int current = order[i];
            if (!WmFrameHasButton(style, fixed_size, current)) continue;
            int width = current == HT_CLOSE ? close_width : m->button_width;
            if (current == part)
                return RECT(x, f.y + (m->caption_height - m->button_height) / 2,
                            width, m->button_height);
            x += width + m->button_gap;
        }
        return RECT(0, 0, 0, 0);
    }
    static const int order[] = {HT_CLOSE, HT_MAX, HT_MIN};
    int right = f.x + f.w - m->button_inset;
    for (unsigned i = 0; i < sizeof(order) / sizeof(order[0]); ++i) {
        int current = order[i];
        if (!WmFrameHasButton(style, fixed_size, current)) continue;
        int width = current == HT_CLOSE ? close_width : m->button_width;
        right -= width;
        if (current == part)
            return RECT(right, f.y + (m->caption_height - m->button_height) / 2,
                        width, m->button_height);
        right -= m->button_gap;
    }
    return RECT(0, 0, 0, 0);
}

GdiRect WmFrameButtonRect(GdiRect f, UINT32 style, bool fixed_size, int part)
{
    return WmFrameButtonRectWithMetrics(f, style, fixed_size, part, &frame_metrics);
}

#define EDGE_OUT 4
#define EDGE_GRAB 6

static bool resizable(UINT32 style, bool fixed_size, bool maximized)
{
    return (style & WS_MINMAXBTN) && !fixed_size && !maximized;
}

GdiRect WmFrameHitBounds(GdiRect f, UINT32 style, bool fixed_size, bool maximized)
{
    if (resizable(style, fixed_size, maximized)) {
        f.x -= EDGE_OUT;
        f.y -= EDGE_OUT;
        f.w += 2 * EDGE_OUT;
        f.h += 2 * EDGE_OUT;
    }
    return f;
}

int WmFrameHitPartWithMetrics(GdiRect f, UINT32 style, bool fixed_size, bool maximized,
                              int x, int y, int *edges, const WmFrameMetrics *requested)
{
    const WmFrameMetrics *m = requested && requested->caption_height ? requested : &frame_metrics;
    *edges = 0;
    GdiRect bounds = WmFrameHitBounds(f, style, fixed_size, maximized);
    if (x < bounds.x || x >= bounds.x + bounds.w || y < bounds.y || y >= bounds.y + bounds.h)
        return HT_NONE;
    if (resizable(style, fixed_size, maximized)) {
        if (x < f.x + EDGE_GRAB)        *edges |= WM_EDGE_L;
        if (x >= f.x + f.w - EDGE_GRAB) *edges |= WM_EDGE_R;
        if (y < f.y + EDGE_OUT)         *edges |= WM_EDGE_T;
        if (y >= f.y + f.h - EDGE_GRAB) *edges |= WM_EDGE_B;
        if (*edges) return HT_RESIZE;
    }
    if (!(style & WS_TITLEBAR) || y >= f.y + m->caption_height) return HT_CLIENT;

    static const int buttons[] = { HT_CLOSE, HT_MAX, HT_MIN };
    for (unsigned i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i) {
        int part = buttons[i];
        if (WmFrameHasButton(style, fixed_size, part)) {
            GdiRect b = WmFrameButtonRectWithMetrics(f, style, fixed_size, part, m);
            if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) return part;
        }
    }
    return HT_CAPTION;
}

int WmFrameHitPart(GdiRect f, UINT32 style, bool fixed_size, bool maximized,
                   int x, int y, int *edges)
{
    return WmFrameHitPartWithMetrics(f, style, fixed_size, maximized, x, y, edges, &frame_metrics);
}

bool WmDecideClientClick(const NovaWmClickState *s, NovaWmClickDecision *decision)
{
    if (!s->count || s->count > NOVA_WM_HIT_MAX_WINDOWS || s->action > NOVA_WM_CLICK_CLOSE_RELEASE)
        return false;
    uint32_t flags = NOVA_WM_HIT_FIXED | NOVA_WM_HIT_MAXIMIZED;
    if (s->action == NOVA_WM_CLICK_RIGHT) flags |= NOVA_WM_HIT_RIGHT_ENABLED;
    bool close = s->action == NOVA_WM_CLICK_CLOSE_RELEASE;
    if (close) flags |= NOVA_WM_HIT_CLOSE_ARMED;
    unsigned armed = 0;
    uint32_t target = 0;
    bool hit_window = false;
    for (unsigned i = s->count; i; --i) {
        const NovaWmHitWindow *w = &s->windows[i - 1];
        NovaWmGeometryRect f = w->frame;
        const int32_t limit = INT32_MAX / 4;
        if (!w->id || w->id > INT32_MAX || w->reserved ||
            (w->flags & ~flags) ||
            f.x < -limit || f.x > limit || f.y < -limit || f.y > limit ||
            f.w <= 0 || f.w > limit || f.h <= 0 || f.h > limit)
            return false;
        if (close && (w->flags & NOVA_WM_HIT_CLOSE_ARMED)) {
            if (!(w->style & WS_TITLEBAR) || !(w->style & WS_CLOSEBTN)) return false;
            armed++;
        }
        if (hit_window) continue;
        int edges;
        int hit = WmFrameHitPart(RECT(f.x, f.y, f.w, f.h), w->style,
                                 w->flags & NOVA_WM_HIT_FIXED, w->flags & NOVA_WM_HIT_MAXIMIZED,
                                 s->x, s->y, &edges);
        if (close) {
            hit_window = hit != HT_NONE;
            if (hit == HT_CLOSE && (w->flags & NOVA_WM_HIT_CLOSE_ARMED)) target = w->id;
            continue;
        }
        if (hit == HT_CLIENT) {
            if (s->action == NOVA_WM_CLICK_RIGHT && !(w->flags & NOVA_WM_HIT_RIGHT_ENABLED))
                return false;
            *decision = (NovaWmClickDecision){ .target = w->id, .action = s->action };
            return true;
        }
        if (hit != HT_NONE) return false;
    }
    if (!close || armed != 1) return false;
    *decision = (NovaWmClickDecision){ .target = target, .action = s->action };
    return true;
}

static void draw_button(const WmFrame *w, int part, GdiColor title_bg, GdiColor fg)
{
    const WmFrameMetrics *metrics = w->metrics.caption_height ? &w->metrics : &default_metrics;
    GdiRect b = WmFrameButtonRectWithMetrics(w->rect, w->style, w->fixed_size, part, metrics);
    int rad = w->acrylic ? 16 : CORNER;
    bool hot = w->hover == part;
    GdiColor bg = title_bg;
    if (hot) {
        bg = (part == HT_CLOSE) ? CLOSE_HOVER : BTN_HOVER;
        GdiRect hr = b;
        if (part == HT_CLOSE && !w->maximized) {
            /* follow the window's rounded top-right corner */
            GdiRoundRect(RECT(hr.x, hr.y, hr.w, hr.h + rad), rad, bg, GDI_TRANSPARENT);
            GdiFillRect(RECT(hr.x, hr.y + rad, rad, hr.h - rad), bg);
            GdiFillRect(RECT(hr.x, hr.y, rad, rad), bg);
        } else {
            GdiFillRect(hr, bg);
        }
        if (part == HT_CLOSE) fg = GDI_WHITE;
    }
    int cx = b.x + b.w / 2, cy = b.y + b.h / 2;

    switch (part) {
    case HT_MIN:
        GdiFillRect(RECT(cx - 5, cy, 10, 1), fg);
        break;
    case HT_MAX:
        if (w->maximized) {         /* "restore": two overlapping squares */
            GdiRoundRect(RECT(cx - 3, cy - 7, 10, 10), 2, GDI_TRANSPARENT, fg);
            GdiRoundRect(RECT(cx - 5, cy - 5, 10, 10), 2, bg, fg);
        } else {
            GdiRoundRect(RECT(cx - 5, cy - 5, 10, 10), 2, GDI_TRANSPARENT, fg);
        }
        break;
    case HT_CLOSE: {
        int x0 = (cx - 5) * 16, y0 = (cy - 5) * 16, x1 = (cx + 5) * 16, y1 = (cy + 5) * 16;
        GdiLine((GdiPoint){ x0, y0 }, (GdiPoint){ x1, y1 }, 18, fg);
        GdiLine((GdiPoint){ x0, y1 }, (GdiPoint){ x1, y0 }, 18, fg);
        break; }
    }
}

void WmDrawSnapPreview(GdiRect preview)
{
    if (preview.w <= 0 || preview.h <= 0) return;
    GdiRoundAlpha(preview, 10, GDI_C(0x9A, 0xC8, 0xF0), 70);
    GdiRoundRect(preview, 10, GDI_TRANSPARENT, GDI_C(0xC8, 0xE4, 0xFF));
}

void WmDrawFrameWithPainter(const WmFrame *w, WmDrawFrameIcon icon, void *context,
                            const WmFramePainter *painter, void *paint_context)
{
    GdiRect f   = w->rect;
    bool acrylic = w->acrylic;
    const WmFrameMetrics *metrics = w->metrics.caption_height ? &w->metrics : &default_metrics;
    int     rad = w->maximized || w->popup ? 0 : acrylic ? 16 : metrics->corner_radius;
    GdiColor title_bg = w->active ? TITLE_ACTIVE : TITLE_INACTIVE;
    GdiColor title_fg = w->active ? TEXT_ACTIVE  : TEXT_INACTIVE;
    if (acrylic) title_bg = w->active ? GDI_C(25, 32, 54) : GDI_C(19, 25, 42);

    if ((w->style & WS_SHADOW) && !w->maximized)       /* under the frame, drawn next */
        GdiDropShadowAround(RECT(f.x, f.y + 3, f.w, f.h), rad,
                            w->active ? 18 : 10, w->active ? 90 : 45,
                            w->client_bg == GDI_TRANSPARENT ? RECT(0, 0, 0, 0) : f, rad);

    if (acrylic) GdiBackdrop(f, rad, 28, GDI_C(19, 25, 42), 194);
    else GdiRoundRect(f, rad, w->client_bg, GDI_TRANSPARENT);

    if (w->style & WS_TITLEBAR) {
        int title_width = f.w, classic_title_width = f.w;
        static const int buttons[] = {HT_CLOSE, HT_MAX, HT_MIN};
        for (unsigned i = 0; i < sizeof(buttons) / sizeof(*buttons); ++i) {
            if (WmFrameHasButton(w->style, w->fixed_size, buttons[i])) {
                GdiRect b = WmFrameButtonRectWithMetrics(f, w->style, w->fixed_size, buttons[i], metrics);
                classic_title_width -= b.w;
                if (metrics->button_side == WM_FRAME_BUTTONS_LEFT) {
                    int right = b.x + b.w + metrics->button_gap;
                    if (right > classic_title_width - f.x) classic_title_width = right - f.x;
                } else if (b.x - f.x < title_width) title_width = b.x - f.x;
            }
        }
        GdiRect text = RECT(f.x + 34, f.y, title_width - 34, metrics->caption_height);
        if (metrics->button_side == WM_FRAME_BUTTONS_LEFT) {
            int buttons_right = f.x + metrics->button_inset;
            for (unsigned i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i) {
                if (!WmFrameHasButton(w->style, w->fixed_size, buttons[i])) continue;
                GdiRect b = WmFrameButtonRectWithMetrics(f, w->style, w->fixed_size, buttons[i], metrics);
                if (b.x + b.w > buttons_right) buttons_right = b.x + b.w;
            }
            int safe_left = buttons_right + metrics->button_gap;
            int safe_right = f.x + f.w - metrics->button_gap;
            text = RECT(safe_left, f.y, safe_right - safe_left, metrics->caption_height);
            if (metrics->title_alignment == WM_FRAME_TITLE_CENTER) {
                int width = safe_right - safe_left;
                text = RECT(safe_left, f.y, width, metrics->caption_height);
            }
        }
        bool themed = painter && painter->caption(paint_context, w,
                                                   RECT(f.x, f.y, f.w, metrics->caption_height), text);
        if (!themed) {
            title_width = classic_title_width;
            /* Title strip with rounded top corners and a square bottom */
            GdiRoundRect(RECT(f.x, f.y, f.w, metrics->caption_height + rad), rad, title_bg,
                         GDI_TRANSPARENT);
            GdiFillRect(RECT(f.x, f.y + metrics->caption_height, f.w, rad), w->client_bg);
        }

        GdiSetClip(RECT(f.x, f.y, title_width, metrics->caption_height));
        if (!themed && (!icon || !icon(context, f.x + 10, f.y + 8, WM_TITLE_ICON_SIDE)))
            GdiFillCircle(f.x + 17, f.y + 15, 4, w->accent);
        if (!themed)
            GdiTextT(f.x + 34, f.y + (metrics->caption_height - GDI_FONT_H) / 2, w->title, title_fg);
        GdiResetClip();

        for (unsigned i = 0; i < sizeof(buttons) / sizeof(*buttons); ++i) {
            int part = buttons[i];
            if (!WmFrameHasButton(w->style, w->fixed_size, part)) continue;
            GdiRect b = WmFrameButtonRectWithMetrics(f, w->style, w->fixed_size, part, metrics);
            if (!themed || !painter->button(paint_context, w, part, b))
                draw_button(w, part, title_bg, title_fg);
        }
        if (!themed)
            GdiAlphaFill(RECT(f.x, f.y + metrics->caption_height - 1, f.w, 1), GDI_WHITE, 20);
    }

    /* A light hairline edge: separates the window from dark wallpapers
     * and from windows behind it */
    if ((w->style & WS_BORDER) && !w->maximized &&
        (!painter || !painter->border(paint_context, w))) {
        /* Captioned frames use the caption palette on all four edges.
         * The application's client background may be white even when it
         * paints dark content, and must not show through the nonclient rim. */
        int highlight = w->active ? 40 : 24;
        if ((w->style & WS_TITLEBAR) && !acrylic)
            GdiRoundBorderAlpha(f, rad, GdiLerp(title_bg, GDI_WHITE, highlight), 255);
        else
            GdiRoundBorderAlpha(f, rad, GDI_WHITE, highlight);
    }
}

void WmDrawFrame(const WmFrame *w, WmDrawFrameIcon icon, void *context)
{
    WmDrawFrameWithPainter(w, icon, context, NULL, NULL);
}

void WmDrawWindowGlyph(int x, int y, int size, GdiColor color)
{
    GlyphDrawWindow(x, y, size, color);
}

void WmDrawProgramIconTile(int x, int y, int size, GdiColor tint)
{
    GlyphDrawProgramTile(x, y, size, tint);
}
