#include <assert.h>
#include <stdio.h>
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
void GdiFree(void *memory) { free(memory); }

static void stock_row(int x, int y, int w, const NovaWmSettingsSoundDevice *a)
{
    bool primary = a->flags & NOVA_WM_SETTINGS_SOUND_DEFAULT;
    bool mute = a->flags & NOVA_WM_SETTINGS_SOUND_MUTED;
    GdiRoundRect(RECT(x, y, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundRect(RECT(x + 16, y + 14, 16, 16), 8, primary ? UI_ACCENT : UI_LINE, GDI_TRANSPARENT);
    GdiRoundRect(RECT(x + 18, y + 16, 12, 12), 6, UI_CARD, GDI_TRANSPARENT);
    if (primary) GdiRoundRect(RECT(x + 20, y + 18, 8, 8), 4, UI_ACCENT, GDI_TRANSPARENT);
    GdiTextT(x + 44, y + 14, a->name, UI_TEXT);
    int sx = x + w - 72 - 160, fill = (int)(UINT64_C(160) * a->volume / 65536);
    int lx = sx - 20 - GdiTextW("Default");
    if (primary && lx >= x + 44 + GdiTextW(a->name) + 16) GdiTextT(lx, y + 14, "Default", UI_TEXT2);
    GdiRoundRect(RECT(sx, y + 20, 160, 4), 2, UI_LINE, GDI_TRANSPARENT);
    if (fill > 0) GdiRoundRect(RECT(sx, y + 20, fill, 4), 2, mute ? UI_TEXT2 : UI_ACCENT, GDI_TRANSPARENT);
    GdiRoundRect(RECT(sx + fill - 7, y + 15, 14, 14), 7, mute ? UI_TEXT2 : UI_ACCENT, GDI_TRANSPARENT);
    char label[16];
    if (mute) strcpy(label, "Muted");
    else snprintf(label, sizeof(label), "%u%%", (unsigned)((a->volume * UINT64_C(100) + 32768) / 65536));
    GdiTextT(x + w - 16 - GdiTextW(label), y + 14, label, UI_TEXT2);
}

static int stock_body(const NovaWmSettingsSoundInfo *a, int x, int y, int w)
{
    GdiTextBold(x, y, "Output: choose where to play sound", UI_TEXT);
    for (unsigned i = 0; i < a->output_count; i++) stock_row(x, y + 26 + (int)i * 50, w, &a->output[i]);
    if (!a->output_count) SettingsPaintValueRow(x, y + 26, w, "No output devices found", "");
    int iy = y + 26 + (a->output_count ? (int)a->output_count : 1) * 50 + 16;
    GdiTextBold(x, iy, "Input: choose a device for speaking or recording", UI_TEXT);
    for (unsigned i = 0; i < a->input_count; i++) stock_row(x, iy + 26 + (int)i * 50, w, &a->input[i]);
    if (!a->input_count) SettingsPaintValueRow(x, iy + 26, w, "No input devices found", "");
    return iy + 26 + (a->input_count ? (int)a->input_count : 1) * 50;
}

static NovaWmScrollPaint scrollbar(GdiRect r, int max, int pos)
{
    NovaWmScrollPaint bar = { .page = r.h, .max = max, .flags = NOVA_WM_SCROLL_VERTICAL };
    if (max > r.h) {
        bar.x = r.x;
        bar.y = r.y;
        bar.width = r.w;
        bar.height = r.h;
        bar.pos = pos < max - r.h ? pos : max - r.h;
    }
    return bar;
}

static void compare_snapshot(int scale, int client_width, unsigned outputs, unsigned inputs, int scroll)
{
    const GdiRect client = RECT(-12, 10, client_width, 454);
    const int width = 840 * scale, height = 488 * scale;
    size_t count = (size_t)width * height;
    UINT32 *native = malloc(count * sizeof(*native));
    UINT32 *peer = malloc(count * sizeof(*peer));
    assert(native && peer);
    for (size_t i = 0; i < count; i++) native[i] = peer[i] = ((UINT32)i * 0x02030du) & 0xffffffu;

    SettingsFrame f = SettingsFrameOf(client);
    int nav_top = SettingsNavTop(&f);
    NovaWmSettingsSoundPaint p = {
        .generation = 92, .scale = (UINT32)scale, .width = client.w, .height = client.h, .content_pos = scroll,
        .navigation = {.count = 2, .rows = {{GL_PC, 0, "System"}, {GL_SPEAKER, 1, "Sound"}}},
        .sound = {.output_count = outputs, .input_count = inputs},
    };
    p.navigation.bar = scrollbar(RECT(f.side - 1 - UI_SB_W, nav_top, UI_SB_W, client.h - nav_top),
                                 2 * SETTINGS_ITEM_H + 8, 0);
    static const uint32_t volumes[] = {0, 327, 328, 32767, 32768, 65209, 65535, 65536};
    for (unsigned i = 0; i < NOVA_WM_SETTINGS_SOUND_DEVICES; i++) {
        uint32_t flags = !i ? NOVA_WM_SETTINGS_SOUND_DEFAULT : (i % 3 == 2 ? NOVA_WM_SETTINGS_SOUND_MUTED : 0);
        const char *name = i == 0 && outputs >= 3
                           ? "USB endpoint with a desktop label long enough to overlap the Default text"
                           : "Audio endpoint";
        p.sound.output[i] = (NovaWmSettingsSoundDevice){.volume = volumes[i], .flags = flags};
        p.sound.input[i] = (NovaWmSettingsSoundDevice){.volume = volumes[7 - i], .flags = flags};
        strcpy(p.sound.output[i].name, name);
        strcpy(p.sound.input[i].name, "Audio input");
    }
    GdiRenderTarget target = {
        .base = native, .stride = width, .scale = scale, .bgr = scale == 2,
        .x0 = -24 * scale, .x1 = (840 - 24) * scale, .y0 = 0, .y1 = height,
        .screen_w = width, .screen_h = height,
    };
    GdiRect damage = RECT(-8, 21, client_width - 9, 440);
    GdiRect view = RECT(client.x + f.view.x, client.y + f.view.y, f.view.w, f.view.h);
    GdiRasterSetTarget(&target);
    assert(GdiSetBounds(&damage));
    GdiSetClip(client);
    SettingsPaintSidebar(&p.navigation, client, &f);
    GdiTextLarge(client.x + f.px, client.y + 20, "Sound", UI_TEXT);
    GdiSetClip(view);
    int top = client.y + f.py - scroll;
    int bottom = stock_body(&p.sound, client.x + f.px, top, f.pw);
    assert(bottom - top == SettingsSoundBodyHeight(&p.sound));
    GdiSetClip(client);
    p.content_bar = scrollbar(RECT(client.w - UI_SB_W, f.view.y, UI_SB_W, f.view.h),
                              f.py - f.view.y + bottom - top + 24, scroll);
    UiPaintScrollbar(&p.content_bar, client);

    target.base = peer;
    GdiRasterSetTarget(&target);
    assert(GdiSetBounds(&damage));
    GdiSetClip(client);
    assert(SettingsPaintSoundSnapshot(&p, 92, client));
    assert(memcmp(native, peer, count * sizeof(*peer)) == 0);
    assert(!SettingsPaintSoundSnapshot(&p, 93, client));
    if (outputs) {
        p.sound.output[0].volume = 65537;
        assert(!SettingsPaintSoundSnapshot(&p, 92, client));
        p.sound.output[0].volume = 0;
        memset(p.sound.output[0].name, 'x', sizeof(p.sound.output[0].name));
        assert(!SettingsPaintSoundSnapshot(&p, 92, client));
    }
    p.sound.output_count = NOVA_WM_SETTINGS_SOUND_DEVICES + 1;
    assert(!SettingsPaintSoundSnapshot(&p, 92, client));
    assert(memcmp(native, peer, count * sizeof(*peer)) == 0);
    GdiRasterSetTarget(NULL);
    free(peer);
    free(native);
}

int main(void)
{
    compare_snapshot(1, 792, 0, 0, 0);
    compare_snapshot(2, 792, 1, 0, 0);
    compare_snapshot(1, 240, 0, 4, 0);
    compare_snapshot(1, 792, 8, 8, 0);
    compare_snapshot(2, 792, 8, 8, 141);
    compare_snapshot(1, 792, 8, 8, 385);
    return 0;
}
