#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef __unused
#undef __used
#include "../../userland/programs/calendar/calendar_view.h"
#include "../../userland/programs/calendar/palette.h"
#include "../../userland/programs/calendar/calendar_icon.inc"
#include "../../kernel/gdi/raster.h"

void *GdiAlloc(size_t size) { return malloc(size); }
void *GdiAllocZero(size_t size) { return calloc(1, size); }
void GdiFree(void *memory) { free(memory); }

static void reference_poly(const int points[][2], int count, bool closed, int x, int y, int size)
{
    int width = size * 16 * 8 / 100;
    if (width < 22) width = 22;
    for (int i = 0; i < count - !closed; i++) {
        int j = (i + 1) % count;
        GdiPoint a = { x * 16 + size * 16 * points[i][0] / 100, y * 16 + size * 16 * points[i][1] / 100 };
        GdiPoint b = { x * 16 + size * 16 * points[j][0] / 100, y * 16 + size * 16 * points[j][1] / 100 };
        GdiLine(a, b, width, GDI_WHITE);
    }
}

/* The APP_CALENDAR vector fallback from AppDrawIcon. */
static void reference_icon(int x, int y, int size)
{
    static const int body[][2] = { {20,26}, {80,26}, {80,80}, {20,80} }, hdr[][2] = { {20,42}, {80,42} };
    static const int r1[][2] = { {36,18}, {36,32} }, r2[][2] = { {64,18}, {64,32} };
    GdiRoundGradV(RECT(x, y, size, size), size * 22 / 100, GDI_C(0xFF, 0x7A, 0x6E), GDI_C(0xE0, 0x3C, 0x3C));
    reference_poly(body, 4, true, x, y, size);
    reference_poly(hdr, 2, false, x, y, size);
    reference_poly(r1, 2, false, x, y, size);
    reference_poly(r2, 2, false, x, y, size);
    if (size >= 36) GdiTextCenter(x, y + size * 61 / 100 - GDI_FONT_H / 2, size, "31", GDI_WHITE);
    else {
        for (int i = 0; i < 3; i++)
            GdiFillCircle(x + size * (34 + 16 * i) / 100, y + size * 62 / 100, size > 20 ? 2 : 1, GDI_WHITE);
    }
}

static void compare_painters(CalendarMonth month, CalendarTime clock, int scale, bool partial)
{
    int width = 744 * scale, height = 480 * scale;
    size_t pixels = (size_t)width * height;
    UINT32 *native = malloc(pixels * sizeof(*native));
    UINT32 *peer = malloc(pixels * sizeof(*peer));
    assert(native && peer);
    for (size_t i = 0; i < pixels; i++)
        native[i] = peer[i] = ((UINT32)i * 0x02030du) & 0xffffffu;

    GdiRect client = RECT(-10, 36, CALENDAR_CLIENT_WIDTH, 420);
    GdiRect clip = partial ? RECT(1, 45, 560, 244) : client;
    GdiRenderTarget target = {
        .base = native, .stride = width, .scale = scale, .bgr = scale == 2,
        .x0 = -28 * scale, .x1 = (744 - 28) * scale, .y0 = 0, .y1 = height,
        .screen_w = width, .screen_h = height,
    };
    GdiRasterSetTarget(&target);
    GdiSetClip(clip);
    GdiFillRect(client, UI_BG);
    CalendarPaint(&month, client, clock, snprintf);
    GdiSetClip(RECT(-18, 1, 119, 32));
    reference_icon(-17, 8, 16);
    reference_icon(22, 2, 28);
    reference_icon(75, 1, 40);

    NovaWmCalendarPaint snapshot = {
        .view_year = month.year, .view_month = month.month,
        .local_year = clock.year, .local_month = clock.month, .local_day = clock.day,
        .local_hour = clock.hour, .local_minute = clock.minute,
    };
    target.base = peer;
    GdiRasterSetTarget(&target);
    GdiSetClip(clip);
    GdiFillRect(client, UI_BG);
    assert(CalendarPaintSnapshot(&snapshot, client, snprintf));
    GdiSetClip(RECT(-18, 1, 119, 32));
    CalendarDrawIcon(-17, 8, 16);
    CalendarDrawIcon(22, 2, 28);
    CalendarDrawIcon(75, 1, 40);
    assert(memcmp(native, peer, pixels * sizeof(*native)) == 0);

    snapshot.reserved = 1;
    assert(!CalendarPaintSnapshot(&snapshot, client, snprintf));
    snapshot.reserved = 0;
    snapshot.view_month = 13;
    assert(!CalendarPaintSnapshot(&snapshot, client, snprintf));
    assert(memcmp(native, peer, pixels * sizeof(*native)) == 0);

    GdiRasterSetTarget(NULL);
    free(native);
    free(peer);
}

int main(void)
{
    const CalendarTime dates[] = {
        { 2024, 2, 29, 0, 5 }, { 2026, 12, 31, 23, 59 },
        { 2000, 2, 29, 13, 7 }, { 2100, 2, 28, 12, 0 },
    };
    for (size_t i = 0; i < sizeof(dates) / sizeof(*dates); i++) {
        CalendarMonth month = { dates[i].year, dates[i].month };
        for (int step = 0; step < 2; step++) {
            for (int scale = 1; scale <= 2; scale++)
                for (int partial = 0; partial <= 1; partial++)
                    compare_painters(month, dates[i], scale, partial);
            CalendarMoveMonth(&month, 1);
        }
    }
    return 0;
}
