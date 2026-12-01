/* Ordinary window geometry in desktop logical pixels. */
#pragma once

#include "frame.h"

enum { WM_EDGE_L = 1, WM_EDGE_R = 2, WM_EDGE_T = 4, WM_EDGE_B = 8 };
enum { WM_SNAP_RESTORE, WM_SNAP_LEFT, WM_SNAP_RIGHT, WM_SNAP_MAX };

typedef struct {
    GdiRect frame;
    int snap;
} WmDragGeometry;

GdiRect WmGeometryClampTitle(GdiRect frame, GdiRect work);
GdiRect WmGeometryClampTitleForHeight(GdiRect frame, GdiRect work, int caption_height);
GdiRect WmGeometryRestoreDrag(GdiRect frame, GdiRect restore, int pointer_x);
WmDragGeometry WmGeometryDrag(GdiRect frame, GdiRect work, int x, int y,
                              int offset_x, int offset_y, bool tileable);
WmDragGeometry WmGeometryDragForHeight(GdiRect frame, GdiRect work, int x, int y,
                                       int offset_x, int offset_y, bool tileable,
                                       int caption_height);
GdiRect WmGeometryResize(GdiRect start, GdiRect work, int edges, int dx, int dy);
/* For the tile choices. The caller restores the saved frame. */
GdiRect WmGeometrySnapTarget(GdiRect work, int where);

/* Win32 client placement is expressed in logical pixels at the WM boundary. */
int WmGeometryClientExtent(int requested, int maximum);
GdiRect WmGeometryClientFrame(UINT32 style, GdiRect client);
