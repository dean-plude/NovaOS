/* Shared scrollbar geometry and draw-only view. */
#pragma once

#ifndef NOVA_UI_SCROLL_WIN32
#error "The Settings Ring 3 scrollbar view requires Win32 drawing bindings"
#endif
#include "../../../include/nova_wm_scroll.h"

typedef struct { int len, a, t0, t1, th0, th1; } UiScrollGeometry;

static inline int UiScrollMaxPosition(int max, int page)
{
    int m = max - page;
    return m > 0 ? m : 0;
}

static inline UiScrollGeometry UiScrollGeometryFor(GdiRect r, bool vert, int max, int page, int pos)
{
    UiScrollGeometry g;
    int th = vert ? r.w : r.h;
    g.len = vert ? r.h : r.w;
    g.a = g.len < 2 * th ? g.len / 2 : th;
    g.t0 = g.a; g.t1 = g.len - g.a;
    g.th0 = g.th1 = 0;
    int track = g.t1 - g.t0;
    if (track < 8 || max <= 0) return g;
    int tl = (int)((INT64)track * page / max);
    if (tl < 16) tl = 16;
    if (tl > track) tl = track;
    int mp = UiScrollMaxPosition(max, page);
    g.th0 = g.t0 + (mp ? (int)((INT64)(track - tl) * pos / mp) : 0);
    g.th1 = g.th0 + tl;
    return g;
}

void UiPaintScrollbar(const NovaWmScrollPaint *bar, GdiRect client);
