/* Desktop-logical monitor arrangement shared by both Settings renderers. */
#pragma once

#include "settings_view.h"

/* The arrangement: the virtual desktop scaled into the card at @top (page
 * coordinates x, w), with room around for a monitor to be dragged */
typedef struct { int ox, oy, num, den; } SettingsDisplayArrangement;

static inline SettingsDisplayArrangement SettingsDisplayArrange(int x, int top, int w, GdiRect v)
{
    SettingsDisplayArrangement a;
    int bw = v.w + 1280, bh = v.h + 400;             /* the desktop and a margin */
    int aw = w - 32, ah = SETTINGS_DISPLAY_ARRANGE_H - 24;
    if ((INT64)bw * ah > (INT64)bh * aw) { a.num = aw; a.den = bw; } else { a.num = ah; a.den = bh; }
    a.ox = x + 16 + (aw - v.w * a.num / a.den) / 2 - v.x * a.num / a.den;
    a.oy = top + 12 + (ah - v.h * a.num / a.den) / 2 - v.y * a.num / a.den;
    return a;
}

static inline GdiRect SettingsDisplayMonitorRect(const SettingsDisplayArrangement *a, GdiRect m)
{
    return SETTINGS_RECT(a->ox + m.x * a->num / a->den, a->oy + m.y * a->num / a->den,
                         m.w * a->num / a->den, m.h * a->num / a->den);
}

/* Where a monitor dropped with its top left at (x, y) goes: touching
 * another monitor along the nearest edge, overlapping none, and lined up
 * with an edge of it when that is close */
static inline void SettingsDisplaySnap(const GdiRect *monitors, int count, int mon,
                                       int *px, int *py)
{
    enum { edge_snap = 48 };
    GdiRect me = monitors[mon];
    int bx = *px, by = *py;
    INT64 best = -1;
    for (int j = 0; j < count; j++) {
        if (j == mon) continue;
        GdiRect o = monitors[j];
        for (int side = 0; side < 4; side++) {
            int x = *px, y = *py;
            if (side < 2) {                          /* left or right of it */
                x = side == 0 ? o.x - me.w : o.x + o.w;
                if (y < o.y - me.h + 1) y = o.y - me.h + 1;
                if (y > o.y + o.h - 1) y = o.y + o.h - 1;
                if (y - o.y < edge_snap && y - o.y > -edge_snap) y = o.y;
                else if (y + me.h - (o.y + o.h) < edge_snap && y + me.h - (o.y + o.h) > -edge_snap) y = o.y + o.h - me.h;
            } else {                                 /* above or below it */
                y = side == 2 ? o.y - me.h : o.y + o.h;
                if (x < o.x - me.w + 1) x = o.x - me.w + 1;
                if (x > o.x + o.w - 1) x = o.x + o.w - 1;
                if (x - o.x < edge_snap && x - o.x > -edge_snap) x = o.x;
                else if (x + me.w - (o.x + o.w) < edge_snap && x + me.w - (o.x + o.w) > -edge_snap) x = o.x + o.w - me.w;
            }
            bool clash = false;
            for (int k = 0; k < count && !clash; k++) {
                GdiRect q = monitors[k];
                if (k != mon && x < q.x + q.w && q.x < x + me.w && y < q.y + q.h && q.y < y + me.h) clash = true;
            }
            if (clash) continue;
            INT64 d = (INT64)(x - *px) * (x - *px) + (INT64)(y - *py) * (y - *py);
            if (best < 0 || d < best) { best = d; bx = x; by = y; }
        }
    }
    *px = bx; *py = by;
}
