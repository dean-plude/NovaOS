/* Scrollbar drawing shared by native and peer-composited apps. */
#include "ui_scroll_view.h"
#include "palette.h"

static void sb_arrow(GdiRect a, int dir, GdiColor col)   /* dir: 0 up, 1 down, 2 left, 3 right */
{
    int cx = a.x + a.w / 2, cy = a.y + a.h / 2;
    GdiPoint p[3];
    if (dir == 0)      { p[0] = GDI_PT(cx - 4, cy + 2); p[1] = GDI_PT(cx + 4, cy + 2); p[2] = GDI_PT(cx, cy - 2); }
    else if (dir == 1) { p[0] = GDI_PT(cx - 4, cy - 2); p[1] = GDI_PT(cx + 4, cy - 2); p[2] = GDI_PT(cx, cy + 2); }
    else if (dir == 2) { p[0] = GDI_PT(cx + 2, cy - 4); p[1] = GDI_PT(cx + 2, cy + 4); p[2] = GDI_PT(cx - 2, cy); }
    else               { p[0] = GDI_PT(cx - 2, cy - 4); p[1] = GDI_PT(cx - 2, cy + 4); p[2] = GDI_PT(cx + 2, cy); }
    GdiFillPolygon(p, 3, col);
}

void UiPaintScrollbar(const NovaWmScrollPaint *bar, GdiRect c)
{
    if (bar->max <= bar->page) return;
    GdiRect r = RECT(bar->x, bar->y, bar->width, bar->height);
    bool vert = (bar->flags & NOVA_WM_SCROLL_VERTICAL) != 0;
    UiScrollGeometry g = UiScrollGeometryFor(r, vert, bar->max, bar->page, bar->pos);
    GdiRect sr = RECT(r.x + c.x, r.y + c.y, r.w, r.h);
    GdiFillRect(sr, GDI_C(0x2C, 0x2C, 0x2C));
    GdiRect a1, a2, th;
    if (vert) {
        a1 = RECT(sr.x, sr.y, sr.w, g.a);
        a2 = RECT(sr.x, sr.y + g.len - g.a, sr.w, g.a);
        th = RECT(sr.x + 4, sr.y + g.th0 + 1, sr.w - 8, g.th1 - g.th0 - 2);
    } else {
        a1 = RECT(sr.x, sr.y, g.a, sr.h);
        a2 = RECT(sr.x + g.len - g.a, sr.y, g.a, sr.h);
        th = RECT(sr.x + g.th0 + 1, sr.y + 4, g.th1 - g.th0 - 2, sr.h - 8);
    }
    if (bar->held == UI_SB_UP)   GdiFillRect(a1, UI_HOVER);
    if (bar->held == UI_SB_DOWN) GdiFillRect(a2, UI_HOVER);
    sb_arrow(a1, vert ? 0 : 2, bar->held == UI_SB_UP ? UI_TEXT : bar->pos > 0 ? UI_TEXT2 : UI_TEXT3);
    sb_arrow(a2, vert ? 1 : 3, bar->held == UI_SB_DOWN ? UI_TEXT : bar->pos < UiScrollMaxPosition(bar->max, bar->page) ? UI_TEXT2 : UI_TEXT3);
    if (g.th1 > g.th0)
        GdiRoundRect(th, 4, bar->held == UI_SB_THUMB ? GDI_C(0xA0, 0xA0, 0xA0) : GDI_C(0x6E, 0x6E, 0x6E), GDI_TRANSPARENT);
}
