#include <assert.h>
#include <stdlib.h>

#undef __unused
#undef __used
#include "../../kernel/apps/settings_view.h"
#include "../../kernel/apps/ui_scroll_view.h"
#include "../../kernel/gdi/raster.h"

void *GdiAlloc(size_t bytes) { return malloc(bytes); }
void *GdiAllocZero(size_t bytes) { return calloc(1, bytes); }
void GdiFree(void *pixels) { free(pixels); }

int main(void)
{
    GdiRect c = RECT(0, 0, 900, 600);
    SettingsFrame f = SettingsFrameOf(c);
    int pixels = c.w * c.h;
    UINT32 *bitmap = calloc((size_t)pixels, sizeof(*bitmap));
    assert(bitmap);
    GdiRenderTarget target = {
        .base = bitmap, .stride = c.w, .scale = 1, .x1 = c.w, .y1 = c.h,
        .screen_w = c.w, .screen_h = c.h,
    };
    GdiRasterSetTarget(&target);
    assert(GdiSetBounds(&c));
    for (unsigned page = NOVA_WM_ACCOUNTS_OVERVIEW; page <= NOVA_WM_ACCOUNTS_REMOVE; ++page) {
        for (int i = 0; i < pixels; ++i) bitmap[i] = 0;
        GdiSetClip(c);
        NovaWmSettingsAccountsPaint p = {
            .generation = 12, .width = c.w, .height = c.h, .scale = 1,
            .navigation = {.count = 1, .rows = {{GL_PERSON, 1, "Accounts"}}},
            .accounts = {.page = page},
        };
        p.navigation.bar = (NovaWmScrollPaint){.max = SETTINGS_ITEM_H + 8,
            .page = c.h - SettingsNavTop(&f), .flags = NOVA_WM_SCROLL_VERTICAL};
        if (page == NOVA_WM_ACCOUNTS_OVERVIEW) {
            p.accounts.admin = 1;
            p.accounts.count = 1;
            p.accounts.current = (NovaWmSettingsAccountRow){'D', "Desktop user", "Local account"};
            p.accounts.others[0] = (NovaWmSettingsAccountRow){'T', "Test account", "Standard user"};
        } else if (page == NOVA_WM_ACCOUNTS_TYPE || page == NOVA_WM_ACCOUNTS_REMOVE) {
            p.accounts.current = (NovaWmSettingsAccountRow){'T', "Manage test account", ""};
        } else {
            p.accounts.fields = page == NOVA_WM_ACCOUNTS_ADD ? 7 : 6;
            p.accounts.focus = 1;
            p.accounts.dots[1] = NOVA_WM_SETTINGS_PASSWORD_DOTS;
        }
        p.content_bar = (NovaWmScrollPaint){.max = f.py - f.view.y + SettingsAccountsBodyHeight(&p.accounts) + 24,
            .page = f.view.h, .flags = NOVA_WM_SCROLL_VERTICAL};
        assert(p.content_bar.max <= p.content_bar.page);
        assert(SettingsPaintAccountsSnapshot(&p, 12, c));
        size_t drawn = 0;
        for (int y = f.view.y; y < c.h; ++y)
            for (int x = f.px; x < c.w; ++x)
                drawn += bitmap[(size_t)y * c.w + x] != 0;
        assert(drawn > 10000);
        if (page == NOVA_WM_ACCOUNTS_ADD || page == NOVA_WM_ACCOUNTS_PASSWORD) {
            p.accounts.dots[1]++;
            assert(!SettingsPaintAccountsSnapshot(&p, 12, c));
        }
    }
    GdiRasterSetTarget(NULL);
    free(bitmap);
    return 0;
}
