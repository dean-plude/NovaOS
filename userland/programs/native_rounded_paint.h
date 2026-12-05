#pragma once

typedef struct GpGraphics GpGraphics;
typedef struct GpPath GpPath;
typedef struct GpBrush GpBrush;

#define NOVA_ROUNDED_API __declspec(dllimport)
NOVA_ROUNDED_API INT WINAPI GdipCreateFromHDC(HDC dc, GpGraphics **graphics);
NOVA_ROUNDED_API INT WINAPI GdipDeleteGraphics(GpGraphics *graphics);
NOVA_ROUNDED_API INT WINAPI GdipCreatePath(INT fill_mode, GpPath **path);
NOVA_ROUNDED_API INT WINAPI GdipAddPathArcI(GpPath *path, INT x, INT y, INT w, INT h, float start, float sweep);
NOVA_ROUNDED_API INT WINAPI GdipClosePathFigure(GpPath *path);
NOVA_ROUNDED_API INT WINAPI GdipDeletePath(GpPath *path);
NOVA_ROUNDED_API INT WINAPI GdipCreateSolidFill(DWORD color, GpBrush **brush);
NOVA_ROUNDED_API INT WINAPI GdipFillPath(GpGraphics *graphics, GpBrush *brush, GpPath *path);
NOVA_ROUNDED_API INT WINAPI GdipDeleteBrush(GpBrush *brush);
#undef NOVA_ROUNDED_API

#define NOVA_QUICK_LINK_DIAMETER 16
#define NOVA_QUICK_LINK_OPACITY 0x22u

static inline BOOL NovaFillRounded(GpGraphics *graphics, RECT r, int diameter, DWORD argb)
{
    if (!graphics || r.right <= r.left || r.bottom <= r.top) return FALSE;
    if (diameter > r.right - r.left) diameter = r.right - r.left;
    if (diameter > r.bottom - r.top) diameter = r.bottom - r.top;
    if (diameter < 1) return FALSE;

    BOOL painted = FALSE;
    GpPath *path = NULL;
    GpBrush *brush = NULL;
    if (GdipCreatePath(0, &path) == 0 &&
        GdipAddPathArcI(path, r.right - diameter, r.top, diameter, diameter, 270, 90) == 0 &&
        GdipAddPathArcI(path, r.right - diameter, r.bottom - diameter, diameter, diameter, 0, 90) == 0 &&
        GdipAddPathArcI(path, r.left, r.bottom - diameter, diameter, diameter, 90, 90) == 0 &&
        GdipAddPathArcI(path, r.left, r.top, diameter, diameter, 180, 90) == 0 &&
        GdipClosePathFigure(path) == 0 && GdipCreateSolidFill(argb, &brush) == 0)
        painted = GdipFillPath(graphics, brush, path) == 0;
    if (brush) GdipDeleteBrush(brush);
    if (path) GdipDeletePath(path);
    return painted;
}
