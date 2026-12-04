/* Desktop window decorations, independent of window ownership and input. */
#include "frame.h"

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
#define BTN_W    46

bool WmFrameHasButton(UINT32 style, bool fixed_size, int part)
{
    if (!(style & WS_TITLEBAR)) return false;
    if (part == HT_CLOSE) return (style & WS_CLOSEBTN) != 0;
    if (part == HT_MAX && fixed_size) return false;
    return (style & WS_MINMAXBTN) != 0;
}

GdiRect WmFrameButtonRect(GdiRect f, UINT32 style, bool fixed_size, int part)
{
    int slot = (part == HT_CLOSE) ? 1 : (part == HT_MAX) ? 2 : WmFrameHasButton(style, fixed_size, HT_MAX) ? 3 : 2;
    return RECT(f.x + f.w - slot * BTN_W, f.y, BTN_W, WM_TITLEBAR_H);
}

static void draw_button(const WmFrame *w, int part, GdiColor title_bg, GdiColor fg)
{
    GdiRect b = WmFrameButtonRect(w->rect, w->style, w->fixed_size, part);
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

void WmDrawFrame(const WmFrame *w, WmDrawFrameIcon icon, void *context)
{
    GdiRect f   = w->rect;
    bool acrylic = w->acrylic;
    int     rad = w->maximized || w->popup ? 0 : acrylic ? 16 : CORNER;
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
        /* Title strip with rounded top corners and a square bottom */
        GdiRoundRect(RECT(f.x, f.y, f.w, WM_TITLEBAR_H + rad), rad, title_bg,
                     GDI_TRANSPARENT);
        GdiFillRect(RECT(f.x, f.y + WM_TITLEBAR_H, f.w, rad), w->client_bg);

        int btns = 0;
        if (WmFrameHasButton(w->style, w->fixed_size, HT_CLOSE)) btns++;
        if (WmFrameHasButton(w->style, w->fixed_size, HT_MAX))   btns++;
        if (WmFrameHasButton(w->style, w->fixed_size, HT_MIN))   btns++;

        /* App mark + title, clipped so it never runs under the buttons */
        GdiSetClip(RECT(f.x, f.y, f.w - btns * BTN_W, WM_TITLEBAR_H));
        if (!icon || !icon(context, f.x + 10, f.y + 8, WM_TITLE_ICON_SIDE))
            GdiFillCircle(f.x + 17, f.y + 15, 4, w->accent);
        GdiTextT(f.x + 34, f.y + (WM_TITLEBAR_H - GDI_FONT_H) / 2, w->title, title_fg);
        GdiResetClip();

        if (w->style & WS_CLOSEBTN) draw_button(w, HT_CLOSE, title_bg, title_fg);
        if (WmFrameHasButton(w->style, w->fixed_size, HT_MAX)) draw_button(w, HT_MAX, title_bg, title_fg);
        if (WmFrameHasButton(w->style, w->fixed_size, HT_MIN)) draw_button(w, HT_MIN, title_bg, title_fg);
        GdiAlphaFill(RECT(f.x, f.y + WM_TITLEBAR_H - 1, f.w, 1), GDI_WHITE, 20);   /* ~8% white */
    }

    /* A light hairline edge: separates the window from dark wallpapers
     * and from windows behind it */
    if ((w->style & WS_BORDER) && !w->maximized)
        GdiRoundBorderAlpha(f, rad, GDI_WHITE, w->active ? 40 : 24);
}

void WmDrawWindowGlyph(int x, int y, int size, GdiColor color)
{
    int stroke = size * 16 * 8 / 100;
    if (stroke < 22) stroke = 22;
    int left = x * 16 + size * 16 * 14 / 100;
    int right = x * 16 + size * 16 * 86 / 100;
    int upper = y * 16 + size * 16 * 22 / 100;
    int lower = y * 16 + size * 16 * 78 / 100;
    int bar = y * 16 + size * 16 * 38 / 100;
    GdiPoint tl = { left, upper }, tr = { right, upper };
    GdiPoint br = { right, lower }, bl = { left, lower };
    GdiLine(tl, tr, stroke, color);
    GdiLine(tr, br, stroke, color);
    GdiLine(br, bl, stroke, color);
    GdiLine(bl, tl, stroke, color);
    GdiLine((GdiPoint){ left, bar }, (GdiPoint){ right, bar }, stroke, color);
}

void WmDrawProgramIconTile(int x, int y, int size, GdiColor tint)
{
    GdiColor top = GdiLerp(tint, GDI_WHITE, 50);
    GdiRoundGradV(RECT(x, y, size, size), size * 22 / 100, top, tint);
    WmDrawWindowGlyph(x + size / 6, y + size / 6, size - size / 3, GDI_WHITE);
}
