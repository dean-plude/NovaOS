#include "geometry.h"

#define MIN_WIDTH  360
#define MIN_HEIGHT 220

GdiRect WmGeometryClampTitle(GdiRect frame, GdiRect work)
{
    return WmGeometryClampTitleForHeight(frame, work, WM_TITLEBAR_H);
}

GdiRect WmGeometryClampTitleForHeight(GdiRect frame, GdiRect work, int caption_height)
{
    const int keep = 120;                       /* keep enough of the title bar to grab */
    if (frame.y < work.y) frame.y = work.y;
    if (frame.y > work.y + work.h - caption_height) frame.y = work.y + work.h - caption_height;
    if (frame.x + frame.w < work.x + keep) frame.x = work.x + keep - frame.w;
    if (frame.x > work.x + work.w - keep) frame.x = work.x + work.w - keep;
    return frame;
}

GdiRect WmGeometryRestoreDrag(GdiRect frame, GdiRect restore, int pointer_x)
{
    /* Keep the pointer at the same relative position on the title bar. */
    int rel = ((pointer_x - frame.x) * restore.w) / (frame.w > 0 ? frame.w : 1);
    return RECT(pointer_x - rel, frame.y, restore.w, restore.h);
}

WmDragGeometry WmGeometryDrag(GdiRect frame, GdiRect work, int x, int y,
                              int offset_x, int offset_y, bool tileable)
{
    return WmGeometryDragForHeight(frame, work, x, y, offset_x, offset_y, tileable, WM_TITLEBAR_H);
}

WmDragGeometry WmGeometryDragForHeight(GdiRect frame, GdiRect work, int x, int y,
                                       int offset_x, int offset_y, bool tileable,
                                       int caption_height)
{
    frame.x = x - offset_x;
    frame.y = y - offset_y;
    int snap = WM_SNAP_RESTORE;
    if (tileable) {
        if (y <= work.y + 1) snap = WM_SNAP_MAX;
        else if (x <= work.x + 1) snap = WM_SNAP_LEFT;
        else if (x >= work.x + work.w - 2) snap = WM_SNAP_RIGHT;
    }
    return (WmDragGeometry){ WmGeometryClampTitleForHeight(frame, work, caption_height), snap };
}

GdiRect WmGeometryResize(GdiRect f, GdiRect work, int edges, int dx, int dy)
{
    if (edges & WM_EDGE_L) {
        int nw = f.w - dx;
        if (nw < MIN_WIDTH) nw = MIN_WIDTH;
        f.x += f.w - nw;
        f.w = nw;
    }
    if (edges & WM_EDGE_R) {
        f.w += dx;
        if (f.w < MIN_WIDTH) f.w = MIN_WIDTH;
    }
    if (edges & WM_EDGE_T) {
        int nh = f.h - dy;
        if (nh < MIN_HEIGHT) nh = MIN_HEIGHT;
        if (f.y + f.h - nh < work.y) nh = f.y + f.h - work.y;
        f.y += f.h - nh;
        f.h = nh;
    }
    if (edges & WM_EDGE_B) {
        f.h += dy;
        if (f.h < MIN_HEIGHT) f.h = MIN_HEIGHT;
    }
    if (f.y + f.h > work.y + work.h) f.h = work.y + work.h - f.y;
    return f;
}

GdiRect WmGeometrySnapTarget(GdiRect work, int where)
{
    if (where == WM_SNAP_MAX) return work;
    int half = work.w / 2;
    if (where == WM_SNAP_LEFT) return RECT(work.x, work.y, half, work.h);
    return RECT(work.x + half, work.y, work.w - half, work.h);
}

int WmGeometryClientExtent(int requested, int maximum)
{
    return requested < 1 ? 1 : requested > maximum ? maximum : requested;
}

GdiRect WmGeometryClientFrame(UINT32 style, GdiRect c)
{
    int top = (style & WS_TITLEBAR) ? WmFrameCaptionHeight() : 0;
    int b = (style & WS_BORDER) ? 1 : 0;
    return RECT(c.x - b, c.y - top, c.w + 2 * b, c.h + top + b);
}
