#include <assert.h>
#include <stdlib.h>
#include <string.h>

#undef __unused
#undef __used
#include "../../kernel/gdi/raster.h"
#include "../../userland/programs/nova-wm/legacy/dock_view.h"
#include "../../include/nova_shell_style.h"

void *GdiAlloc(size_t size) { return malloc(size); }
void *GdiAllocZero(size_t size) { return calloc(1, size); }
void GdiFree(void *memory) { free(memory); }

static void network_ring(int x, int y, int rx, GdiColor color)
{
    static const signed char cs[24] = { 100, 97, 87, 71, 50, 26, 0, -26, -50, -71, -87, -97,
                                        -100, -97, -87, -71, -50, -26, 0, 26, 50, 71, 87, 97 };
    GdiPoint points[24];
    for (int i = 0; i < 24; i++) {
        points[i].x = x * 16 + 320 * (5000 + rx * cs[i]) / 10000;
        points[i].y = y * 16 + 320 * (5000 + 34 * cs[(i + 18) % 24]) / 10000;
    }
    for (int i = 0; i < 24; i++)
        GdiLine(points[i], points[(i + 1) % 24], 25, color);
}

/* The pre-snapshot tray drawing order, including the original vector glyph. */
static void legacy_tray(const NovaWmTrayPaint *tray)
{
    NovaWmTrayRect p = tray->panel, net = tray->network, clock = tray->clock;
    DockPaintPanel(RECT(p.x, p.y, p.w, p.h), tray->flags & NOVA_WM_TRAY_AURORA);
    if (tray->flags & NOVA_WM_TRAY_NETWORK_HOVER)
        GdiRoundAlpha(RECT(net.x, net.y, net.w, net.h), 8, GDI_WHITE, HOVER_ALPHA + 8);
    bool online = tray->flags & NOVA_WM_TRAY_NETWORK_UP;
    GdiColor color = online ? SH_TEXT : SH_TEXT2;
    int x = net.x + (net.w - 20) / 2, y = net.y + (net.h - 20) / 2;
    network_ring(x, y, 34, color);
    network_ring(x, y, 15, color);
    GdiLine((GdiPoint){x * 16 + 51, y * 16 + 160}, (GdiPoint){x * 16 + 268, y * 16 + 160}, 25, color);
    if (!online)
        GdiLine((GdiPoint){x * 16 + 44, y * 16 + 275}, (GdiPoint){x * 16 + 275, y * 16 + 44}, 25, color);
    if (tray->flags & NOVA_WM_TRAY_CLOCK_HOVER)
        GdiRoundAlpha(RECT(clock.x, clock.y, clock.w, clock.h), 8, GDI_WHITE, HOVER_ALPHA + 8);
    int right = clock.x + clock.w - 10;
    GdiTextBold(right - GdiTextBoldW(tray->time), clock.y + 5, tray->time, SH_TEXT);
    GdiTextT(right - GdiTextW(tray->date), clock.y + 23, tray->date, SH_TEXT2);
    if (tray->flags & NOVA_WM_TRAY_TOOLTIP) {
        int width = GdiTextW(tray->tooltip) + 20;
        int left = tray->tooltip_center - width / 2;
        if (left < 4) left = 4;
        if (left + width > tray->screen_width - 4) left = tray->screen_width - 4 - width;
        GdiRect tip = RECT(left, tray->tooltip_bottom - GDI_FONT_H - 12, width, GDI_FONT_H + 12);
        GdiDropShadow(RECT(tip.x, tip.y + 2, tip.w, tip.h), 6, 8, 60);
        GdiRoundRect(tip, 6, POP_BG, POP_LINE);
        GdiTextT(tip.x + 10, tip.y + 6, tray->tooltip, POP_TEXT);
    }
}

static void paint_dock(GdiRect dock, uint32_t flags)
{
    DockPaintPanel(dock, flags & NOVA_WM_TRAY_AURORA);
    GdiRoundGradV(RECT(dock.x + dock.w - 44, dock.y + 10, 28, 28), 6,
                  GDI_C(26, 224, 126), GDI_C(254, 68, 12));
    GdiRoundRect(RECT(dock.x + dock.w - 37, dock.y + 48, 14, 3), 1,
                 GDI_C(0, 152, 255), GDI_TRANSPARENT);
}

static void compare(int scale, bool aurora, bool online, unsigned hover, int gap, bool eligible)
{
    enum { WIDTH = 480, HEIGHT = 110 };
    GdiRect dock = RECT(12, 42, 280 - gap, 56);
    NovaWmTrayPaint tray = {
        .panel = {292, 42, 176, 56},
        .network = {298, 50, 40, 40},
        .clock = {342, 48, 120, 44},
        .tooltip_center = hover == 1 ? 318 : 402,
        .tooltip_bottom = 34,
        .screen_width = WIDTH,
        .time = "12:59 PM",
        .date = "12/31/2026",
    };
    if (aurora) tray.flags |= NOVA_WM_TRAY_AURORA;
    if (online) tray.flags |= NOVA_WM_TRAY_NETWORK_UP;
    if (hover) {
        tray.flags |= NOVA_WM_TRAY_TOOLTIP;
        tray.flags |= hover == 1 ? NOVA_WM_TRAY_NETWORK_HOVER : NOVA_WM_TRAY_CLOCK_HOVER;
        const char *network_tip = online ? "Ethernet: connected (10.0.2.15)" : "Ethernet: cable unplugged";
        strcpy(tray.tooltip, hover == 1 ? network_tip : "Thursday, December 31, 2026");
    }

    size_t pixels = (size_t)WIDTH * HEIGHT * scale * scale;
    UINT32 *reference = malloc(pixels * sizeof(*reference));
    UINT32 *replay = malloc(pixels * sizeof(*replay));
    assert(reference && replay);
    for (size_t i = 0; i < pixels; i++)
        reference[i] = replay[i] = ((UINT32)i * 0x01d28315u) & 0xffffffu;
    GdiRenderTarget target = {
        .base = reference, .stride = WIDTH * scale, .scale = scale, .bgr = scale == 2,
        .x1 = WIDTH * scale, .y1 = HEIGHT * scale,
        .screen_w = WIDTH * scale, .screen_h = HEIGHT * scale,
    };
    GdiRasterSetTarget(&target);
    assert(DockCanPaintTrayFirst(dock, &tray) == eligible);
    paint_dock(dock, tray.flags);
    legacy_tray(&tray);

    target.base = replay;
    GdiRasterSetTarget(&target);
    if (!eligible) paint_dock(dock, tray.flags);
    DockPaintTray(&tray);
    if (eligible) paint_dock(dock, tray.flags);
    assert(memcmp(reference, replay, pixels * sizeof(*replay)) == 0);
    free(reference);
    free(replay);
}

int main(void)
{
    for (int scale = 1; scale <= 2; scale++) {
        for (int aurora = 0; aurora <= 1; aurora++) {
            for (int online = 0; online <= 1; online++) {
                for (unsigned hover = 0; hover <= 2; hover++) {
                    compare(scale, aurora, online, hover, 12, false);
                    compare(scale, aurora, online, hover, 130, true);
                }
                int limit = (aurora ? GLASS_AURORA_BLUR : GLASS_BLUR) + 16;
                compare(scale, aurora, online, 0, limit, true);
                compare(scale, aurora, online, 0, limit - 1, false);
                compare(scale, aurora, online, 1, limit, false);
            }
        }
    }
    return 0;
}
