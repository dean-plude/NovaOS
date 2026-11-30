#include <assert.h>
#include <stddef.h>

#undef __unused
#undef __used
#include "../../kernel/wm/geometry.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* Reference decisions from wm.c before the geometry extraction. */
static GdiRect legacy_clamp(GdiRect f, GdiRect a)
{
    if (f.y < a.y) f.y = a.y;
    if (f.y > a.y + a.h - 32) f.y = a.y + a.h - 32;
    if (f.x + f.w < a.x + 120) f.x = a.x + 120 - f.w;
    if (f.x > a.x + a.w - 120) f.x = a.x + a.w - 120;
    return f;
}

static WmDragGeometry legacy_drag(GdiRect f, GdiRect a, int x, int y,
                                   int offset_x, int offset_y, bool tileable)
{
    f.x = x - offset_x;
    f.y = y - offset_y;
    f = legacy_clamp(f, a);
    int zone = 0;
    if (tileable) {
        if (y <= a.y + 1) zone = 3;
        else if (x <= a.x + 1) zone = 1;
        else if (x >= a.x + a.w - 2) zone = 2;
    }
    return (WmDragGeometry){ f, zone };
}

static GdiRect legacy_resize(GdiRect f, GdiRect a, int edges, int dx, int dy)
{
    if (edges & 1) {
        int nw = f.w - dx;
        if (nw < 360) nw = 360;
        f.x += f.w - nw;
        f.w = nw;
    }
    if (edges & 2) {
        f.w += dx;
        if (f.w < 360) f.w = 360;
    }
    if (edges & 4) {
        int nh = f.h - dy;
        if (nh < 220) nh = 220;
        if (f.y + f.h - nh < a.y) nh = f.y + f.h - a.y;
        f.y += f.h - nh;
        f.h = nh;
    }
    if (edges & 8) {
        f.h += dy;
        if (f.h < 220) f.h = 220;
    }
    if (f.y + f.h > a.y + a.h) f.h = a.y + a.h - f.y;
    return f;
}

static int logical(int d, int scale)
{
    /* The desktop supplies logical cursor positions rounded down. */
    return d >= 0 ? d / scale : -((-d + scale - 1) / scale);
}

static void equal_rect(GdiRect a, GdiRect b)
{
    assert(a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h);
}

static void check_work_area(GdiRect a)
{
    int half = a.w / 2;
    equal_rect(WmGeometrySnapTarget(a, WM_SNAP_LEFT), RECT(a.x, a.y, half, a.h));
    equal_rect(WmGeometrySnapTarget(a, WM_SNAP_RIGHT), RECT(a.x + half, a.y, a.w - half, a.h));
    equal_rect(WmGeometrySnapTarget(a, WM_SNAP_MAX), a);
    /* WmSnap also treats an unrecognized, nonzero choice as right. */
    equal_rect(WmGeometrySnapTarget(a, 99), RECT(a.x + half, a.y, a.w - half, a.h));

    const GdiRect frames[] = {
        { a.x + 18, a.y + 21, 420, 290 },
        { a.x - 550, a.y - 44, 361, 219 },
        { a.x + a.w - 5, a.y + a.h - 19, 359, 221 },
        { a.x - 1, a.y + 1, 0, 12 },
    };
    const int x_device[] = { -1, 0, 1, 2, 3, 4, 5, 6 };
    const int y_device[] = { -500, -1, 0, 1, 2, 3, 4, 5, 221, 701 };
    const int delta[] = { -480, -220, -4, -1, 0, 1, 4, 219, 479 };

    for (size_t i = 0; i < COUNT(frames); i++) {
        GdiRect f = frames[i], restore = RECT(f.x, f.y, 421, 293);
        equal_rect(WmGeometryClampTitle(f, a), legacy_clamp(f, a));
        for (int scale = 1; scale <= 2; scale++) {
            for (size_t j = 0; j < COUNT(x_device); j++) {
                int left = logical(a.x * scale + x_device[j], scale);
                int right = logical((a.x + a.w - 3) * scale + x_device[j], scale);
                int positions[] = { left, right };
                for (size_t side = 0; side < COUNT(positions); side++) {
                    int x = positions[side];
                    int rel = ((x - f.x) * restore.w) / (f.w > 0 ? f.w : 1);
                    equal_rect(WmGeometryRestoreDrag(f, restore, x),
                               RECT(x - rel, f.y, restore.w, restore.h));
                    for (size_t k = 0; k < COUNT(y_device); k++) {
                        int y = logical(a.y * scale + y_device[k], scale);
                        for (int tileable = 0; tileable <= 1; tileable++) {
                            WmDragGeometry actual = WmGeometryDrag(f, a, x, y, 40, 11, tileable);
                            WmDragGeometry expected = legacy_drag(f, a, x, y, 40, 11, tileable);
                            equal_rect(actual.frame, expected.frame);
                            assert(actual.snap == expected.snap);
                        }
                    }
                }
            }

            int start_x = f.x + 1, start_y = f.y + 1;
            for (int edges = 0; edges <= (WM_EDGE_L | WM_EDGE_R | WM_EDGE_T | WM_EDGE_B); edges++) {
                for (size_t j = 0; j < COUNT(delta); j++) {
                    int dx = logical(start_x * scale + delta[j], scale) - start_x;
                    for (size_t k = 0; k < COUNT(delta); k++) {
                        int dy = logical(start_y * scale + delta[k], scale) - start_y;
                        equal_rect(WmGeometryResize(f, a, edges, dx, dy),
                                   legacy_resize(f, a, edges, dx, dy));
                    }
                }
            }
        }
    }
}

int main(void)
{
    const GdiRect work[] = {
        { 0, 0, 1024, 688 },
        { -1025, 32, 1025, 769 },
        { 126, -721, 1281, 721 },
        { -83, -67, 161, 30 },
    };
    for (size_t i = 0; i < COUNT(work); i++)
        check_work_area(work[i]);
    return 0;
}
