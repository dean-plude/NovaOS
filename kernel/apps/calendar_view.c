/* Calendar navigation, geometry and painting after the host supplies its clock. */
#include "calendar_view.h"
#include "palette.h"

#include "calendar_month.inc"

static GdiPoint icon_point(int x, int y, int size, int px, int py)
{
    return (GdiPoint){ x * 16 + size * 16 * px / 100, y * 16 + size * 16 * py / 100 };
}

void CalendarDrawIcon(int x, int y, int size)
{
    GdiRoundGradV(RECT(x, y, size, size), size * 22 / 100,
                  GDI_C(0xFF, 0x7A, 0x6E), GDI_C(0xE0, 0x3C, 0x3C));
    int stroke = size * 16 * 8 / 100;
    if (stroke < 22) stroke = 22;
    GdiPoint tl = icon_point(x, y, size, 20, 26), tr = icon_point(x, y, size, 80, 26);
    GdiPoint br = icon_point(x, y, size, 80, 80), bl = icon_point(x, y, size, 20, 80);
    GdiLine(tl, tr, stroke, GDI_WHITE);
    GdiLine(tr, br, stroke, GDI_WHITE);
    GdiLine(br, bl, stroke, GDI_WHITE);
    GdiLine(bl, tl, stroke, GDI_WHITE);
    GdiLine(icon_point(x, y, size, 20, 42), icon_point(x, y, size, 80, 42), stroke, GDI_WHITE);
    GdiLine(icon_point(x, y, size, 36, 18), icon_point(x, y, size, 36, 32), stroke, GDI_WHITE);
    GdiLine(icon_point(x, y, size, 64, 18), icon_point(x, y, size, 64, 32), stroke, GDI_WHITE);

    if (size >= 36) GdiTextCenter(x, y + size * 61 / 100 - GDI_FONT_H / 2, size, "31", GDI_WHITE);
    else {
        for (int i = 0; i < 3; i++)
            GdiFillCircle(x + size * (34 + 16 * i) / 100, y + size * 62 / 100, size > 20 ? 2 : 1, GDI_WHITE);
    }
}
