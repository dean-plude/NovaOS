#include <assert.h>
#include <stdlib.h>
#include <string.h>

#undef __unused
#undef __used
#include "../../kernel/apps/palette.h"
#include "../../kernel/apps/settings_view.h"
#include "../../kernel/apps/ui_scroll_view.h"
#include "../../kernel/gdi/raster.h"

void *GdiAlloc(size_t bytes) { return malloc(bytes); }
void *GdiAllocZero(size_t bytes) { return calloc(1, bytes); }
void GdiFree(void *pixels) { free(pixels); }

static void stock_change_row(int x, int y, int w, const char *label, const char *value)
{
    GdiRoundRect(RECT(x, y, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(x + 16, y + 14, label, UI_TEXT);
    GdiRect b = RECT(x + w - 104, y + 6, 96, 32);
    GdiTextT(b.x - 16 - GdiTextW(value), y + 14, value, UI_TEXT2);
    GdiRoundRect(b, 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundBorderAlpha(b, 6, GDI_WHITE, 18);
    GdiTextCenter(b.x, b.y + (b.h - GDI_FONT_H) / 2, b.w, "Change", UI_TEXT);
}

static int stock_body(const NovaWmSettingsTimeInfo *p, int x, int y, int w)
{
    static const char *const formats[] = {
        "English (United States)", "English (United Kingdom)", "German (Germany)",
        "French (France)", "Spanish (Spain)", "Italian (Italy)", "Dutch (Netherlands)",
        "Portuguese (Brazil)", "Polish (Poland)", "Swedish (Sweden)", "Russian (Russia)",
        "Turkish (Turkey)", "Japanese (Japan)", "Chinese (China)", "Korean (Korea)"
    };
    GdiTextBold(x, y, "Region", UI_TEXT);
    SettingsPaintValueRow(x, y + 26, w, "Regional format", p->regional);
    GdiTextT(x, y + 76, "Dates, times, numbers and currency in programs started from now on", UI_TEXT2);
    stock_change_row(x, y + 110, w, "Time zone", p->zone);
    stock_change_row(x, y + 162, w, "Keyboard", p->keyboard);
    GdiTextBold(x, y + 216, "Choose a format", UI_TEXT);

    int cols = (w + 8) / 192;
    if (cols < 1) cols = 1;
    int count = (int)(sizeof(formats) / sizeof(formats[0]));
    for (int i = 0; i < count; i++) {
        int cx = x + i % cols * 192, cy = y + 242 + i / cols * 40;
        bool active = p->active_format == (uint32_t)i + 1;
        GdiRoundRect(RECT(cx, cy, 184, 32), 6, active ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
        GdiTextCenter(cx, cy + 8, 184, formats[i], active ? GDI_WHITE : UI_TEXT);
    }
    y += 242 + ((count + cols - 1) / cols) * 40 + 10;
    GdiTextT(x, y, "Other locales: intl NAME in the Terminal (intl /list shows them)", UI_TEXT2);
    return y + GDI_FONT_H;
}

static NovaWmScrollPaint scrollbar(GdiRect box, int max, int pos)
{
    NovaWmScrollPaint bar = {.page = box.h, .max = max, .flags = NOVA_WM_SCROLL_VERTICAL};
    if (max > box.h) {
        bar.x = box.x;
        bar.y = box.y;
        bar.width = box.w;
        bar.height = box.h;
        bar.pos = pos < max - box.h ? pos : max - box.h;
    }
    return bar;
}

static void compare(int scale, int width, int scroll, const NovaWmSettingsTimeInfo *info)
{
    GdiRect client = RECT(-12, 10, width, 454);
    size_t count = (size_t)(1000 * scale) * (488 * scale);
    UINT32 *stock = malloc(count * sizeof(*stock)), *peer = malloc(count * sizeof(*peer));
    assert(stock && peer);
    for (size_t i = 0; i < count; i++) stock[i] = peer[i] = ((UINT32)i * 0x2030du) & 0xffffffu;

    SettingsFrame f = SettingsFrameOf(client);
    int nav_top = SettingsNavTop(&f);
    NovaWmSettingsTimePaint p = {
        .generation = 23, .width = width, .height = client.h, .scale = (uint32_t)scale, .content_pos = scroll,
        .navigation = {.count = 2, .rows = {{GL_PC, 0, "System"}, {GL_GEAR, 1, "Time & language"}}},
        .time = *info,
    };
    p.navigation.bar = scrollbar(RECT(f.side - 1 - UI_SB_W, nav_top, UI_SB_W, client.h - nav_top),
                                 2 * SETTINGS_ITEM_H + 8, 0);
    GdiRenderTarget target = {
        .base = stock, .stride = 1000 * scale, .scale = scale, .bgr = scale == 2,
        .x0 = -24 * scale, .x1 = 976 * scale, .y0 = 0, .y1 = 488 * scale,
        .screen_w = 1000 * scale, .screen_h = 488 * scale,
    };
    GdiRect damage = RECT(-8, 19, width - 9, 440);
    GdiRect view = RECT(client.x + f.view.x, client.y + f.view.y, f.view.w, f.view.h);
    GdiRasterSetTarget(&target);
    assert(GdiSetBounds(&damage));
    GdiSetClip(client);
    SettingsPaintSidebar(&p.navigation, client, &f);
    GdiTextLarge(client.x + f.px, client.y + 20, "Time & language", UI_TEXT);
    GdiSetClip(view);
    int top = client.y + f.py - scroll;
    int height = stock_body(info, client.x + f.px, top, f.pw) - top;
    assert(height == SettingsTimeBodyHeight(f.pw));
    GdiSetClip(client);
    p.content_bar = scrollbar(RECT(width - UI_SB_W, f.view.y, UI_SB_W, f.view.h),
                              f.py - f.view.y + height + 24, scroll);
    UiPaintScrollbar(&p.content_bar, client);

    target.base = peer;
    GdiRasterSetTarget(&target);
    assert(GdiSetBounds(&damage));
    GdiSetClip(client);
    assert(SettingsPaintTimeSnapshot(&p, 23, client));
    assert(memcmp(stock, peer, count * sizeof(*peer)) == 0);
    assert(!SettingsPaintTimeSnapshot(&p, 22, client));
    assert(!SettingsPaintTimeSnapshot(&p, 23, RECT(client.x, client.y, width - 1, client.h)));
    p.time.active_format = NOVA_WM_SETTINGS_TIME_FORMATS + 1;
    assert(!SettingsPaintTimeSnapshot(&p, 23, client));
    p.time = *info;
    p.time.reserved = 1;
    assert(!SettingsPaintTimeSnapshot(&p, 23, client));
    p.time = *info;
    memset(p.time.zone, 'x', sizeof(p.time.zone));
    assert(!SettingsPaintTimeSnapshot(&p, 23, client));
    p.time = *info;
    p.content_bar.max++;
    assert(!SettingsPaintTimeSnapshot(&p, 23, client));
    assert(memcmp(stock, peer, count * sizeof(*peer)) == 0);
    GdiRasterSetTarget(NULL);
    free(peer);
    free(stock);
}

int main(void)
{
    NovaWmSettingsTimeInfo english = {
        .active_format = 1, .regional = "English (United States)  (en-US)",
        .zone = "(UTC-08:00) Los Angeles, Vancouver", .keyboard = "US"
    };
    NovaWmSettingsTimeInfo italian = {
        .active_format = 6, .regional = "Italian (Italy)  (it-IT)",
        .zone = "(UTC+01:00) Rome, Berlin, Paris", .keyboard = "Italian"
    };
    NovaWmSettingsTimeInfo custom = {
        .regional = "en-NZ", .zone = "(UTC+12:00) Auckland, Wellington", .keyboard = "United Kingdom"
    };
    compare(1, 792, 0, &english);
    compare(2, 920, 63, &italian);
    compare(1, 240, 215, &custom);
    compare(2, 240, 460, &italian);
    assert(!SettingsTimeFormatAt(NOVA_WM_SETTINGS_TIME_FORMATS));
    return 0;
}
