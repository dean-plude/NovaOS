#include <assert.h>
#include <stdlib.h>
#include <string.h>

/* The hosted system headers may define the same attribute macros. */
#undef __unused
#undef __used

#include "../../include/nova_wm_scene_frames.h"
#include "../../kernel/gdi/icon.h"
#include "../../kernel/gdi/memory.h"
#include "../../kernel/gdi/raster.h"
#include "../../kernel/wm/scene.h"

void *GdiAlloc(size_t size) { return malloc(size); }
void *GdiAllocZero(size_t size) { return calloc(1, size); }
void GdiFree(void *memory) { free(memory); }

static void test_partial_frame(void)
{
    enum { WIDTH = 8, HEIGHT = 8 };
    UINT32 pixels[WIDTH * HEIGHT];
    const GdiColor background = GDI_C(2, 8, 15);
    const GdiColor foreground = GDI_C(184, 100, 17);
    GdiRasterSetTarget(&(GdiRenderTarget){
        .base = pixels, .stride = WIDTH,
        .x0 = -2, .y0 = -4, .x1 = 6, .y1 = 4,
        .scale = 2, .screen_w = 6, .screen_h = 4,
        .bgr = true,
    });
    assert(GdiRasterReady() && GdiScale() == 2);
    assert(GdiSetBounds(NULL));
    GdiFillRect(RECT(-1, -2, 4, 4), background);
    assert(GdiCacheSave());

    GdiRect dirty = RECT(-1, -1, 2, 2);
    assert(GdiSetBounds(&dirty));
    GdiRect device = GdiRasterFrameBounds();
    assert(device.x == -2 && device.y == -2 && device.w == 4 && device.h == 4);
    GdiSetClip(RECT(0, -1, 2, 1));
    GdiFillRect(RECT(-2, -2, 6, 4), foreground);
    const UINT32 packed_bg = 0x0002080F;
    const UINT32 packed_fg = 0x00B86411;
    for (int y = 0; y < HEIGHT; y++) {
        for (int x = 0; x < WIDTH; x++) {
            bool changed = (y == 2 || y == 3) && (x == 2 || x == 3);
            assert(pixels[y * WIDTH + x] == (changed ? packed_fg : packed_bg));
        }
    }

    /* Restoring the cache touches the frame bounds, independent of its clip. */
    pixels[2 * WIDTH] = packed_fg;
    pixels[0] = packed_fg;
    assert(GdiCacheRestore());
    assert(pixels[0] == packed_fg);
    for (int i = 1; i < WIDTH * HEIGHT; i++) assert(pixels[i] == packed_bg);
    GdiRasterDiscardCache();
    assert(!GdiCacheRestore());

    GdiRasterSetTarget(NULL);
    assert(!GdiRasterReady());
}

static void test_cursor_save_under(void)
{
    UINT32 screen[] = {
        0x00123456, 0x00556677, 0x008899aa,
        0x00abcdef, 0x00ccddff, 0x00010203,
    };
    const UINT32 original[] = {
        0x00123456, 0x00556677, 0x008899aa,
        0x00abcdef, 0x00ccddff, 0x00010203,
    };
    const UINT32 cursor[] = { 0x00fedcba, 0xffaabbcc };
    GdiRasterSetTarget(&(GdiRenderTarget){
        .base = screen, .stride = 3, .x1 = 3, .y1 = 2,
        .scale = 1, .screen_w = 3, .screen_h = 2, .bgr = true,
    });
    GdiCursorTarget target = { .pixels = screen, .stride = 3, .w = 3, .h = 2, .scale = 1 };
    GdiCursorSave saved;
    GdiRasterCursorBlit(&target, 0, 1, cursor, 2, 1, 1, 0, 1, &saved);
    assert(saved.rect.x == 0 && saved.rect.y == 1 && saved.rect.w == 1 && saved.rect.h == 1);
    assert(screen[3] == 0x00aabbcc);
    GdiRasterCursorRestore(screen, 3, &saved);
    for (unsigned i = 0; i < sizeof(screen) / sizeof(*screen); i++) assert(screen[i] == original[i]);
    GdiRasterSetTarget(NULL);
}

static void background(void)
{
    GdiFillRect(RECT(0, 0, 4, 2), GDI_C(0x12, 0x34, 0x56));
    GdiFillRect(RECT(0, 1, 4, 1), GDI_C(0x78, 0x9a, 0xbc));
}

static void windows(bool partial)
{
    assert(!partial);
    GdiFillRect(RECT(0, 0, 2, 2), GDI_C(0x11, 0x22, 0x33));
}

static void overlay(void)
{
    GdiFillRect(RECT(0, 0, 4, 1), GDI_C(0xa1, 0xb2, 0xc3));
}

static void test_background_cache(void)
{
    UINT32 pixels[8] = {0};
    GdiRenderTarget target = {
        .base = pixels, .stride = 4, .x1 = 4, .y1 = 2,
        .scale = 1, .screen_w = 4, .screen_h = 2, .bgr = true,
    };

    GdiRasterSetTarget(&target);
    assert(WmDrawScene(NULL, NULL, windows, overlay) == WM_DRAW_READY);
    assert(!GdiCacheRestore());
    assert(WmDrawScene(NULL, background, windows, overlay) == WM_DRAW_READY);
    assert(pixels[3] == 0x00a1b2c3 && pixels[4] == 0x00112233);
    assert(GdiCacheRestore());
    assert(pixels[3] == 0x00123456 && pixels[4] == 0x00789abc);

    GdiCacheInvalidate();
    assert(!GdiCacheRestore());
    assert(WmDrawScene(NULL, background, windows, overlay) == WM_DRAW_READY);
    assert(GdiCacheRestore());
    assert(pixels[3] == 0x00123456);

    target.bgr = false;
    GdiRasterSetTarget(&target);
    assert(!GdiCacheRestore());
    assert(WmDrawScene(NULL, background, windows, overlay) == WM_DRAW_READY);
    assert(GdiCacheRestore());
    assert(pixels[3] == 0x00563412);
    GdiRasterSetTarget(NULL);
    assert(!GdiCacheRestore());
    GdiRasterDiscardCache();
}

static void test_icon_export(void)
{
    enum { SIDE = NOVA_WM_SCENE_ICON_SIDE, MAX = 2 * SIDE };
    UINT32 large[48 * 40], small[4 * 6];
    UINT32 icon[MAX * MAX], direct[MAX * MAX], exported[MAX * MAX];
    /* Vary straight alpha and channels independently. Both images are
     * nonsquare, exercising transparent padding in device icon buffers. */
    for (size_t i = 0; i < sizeof(large) / sizeof(*large); i++)
        large[i] = (UINT32)i * 0x01030d23u;
    for (size_t i = 0; i < sizeof(small) / sizeof(*small); i++)
        small[i] = (UINT32)i * 0x0b191723u;
    GdiIcon decoded[] = {
        { .n = 1, .img = {{ .w = 48, .h = 40, .px = large, .pw = 48, .ph = 40 }} },
        { .n = 1, .img = {{ .w = 4, .h = 6, .px = small, .pw = 4, .ph = 6 }} },
    };

    for (int i = 0; i < 2; i++) {
        for (int scale = 1; scale <= 2; scale++) {
            int side = SIDE * scale;
            GdiRasterSetTarget(NULL);
            assert(IconExport(&decoded[i], SIDE, scale, icon));
            assert(!GdiRasterReady());
            /* Draw over unrelated colors to catch premultiplied alpha
             * and compositing against a fixed background before export. */
            for (int bgr = 0; bgr <= 1; bgr++) {
                for (int j = 0; j < side * side; j++)
                    direct[j] = exported[j] = ((UINT32)j * 0x070907u) & 0x00ffffffu;
                GdiRenderTarget target = {
                    .base = direct, .stride = side, .x1 = side, .y1 = side,
                    .scale = scale, .screen_w = side, .screen_h = side, .bgr = bgr,
                };
                GdiRasterSetTarget(&target);
                GdiSetClip(RECT(1, 2, 13, 10));
                assert(IconDraw(&decoded[i], 0, 0, SIDE));
                target.base = exported;
                GdiRasterSetTarget(&target);
                GdiSetClip(RECT(1, 2, 13, 10));
                GdiDrawImageDevice(0, 0, icon, side, side);
                assert(!memcmp(direct, exported, (size_t)side * side * sizeof(*direct)));
            }
        }
    }
    GdiRasterSetTarget(NULL);
}

static void paint_test_icon(const void *context, int size)
{
    const GdiColor *colors = context;
    GdiRoundGradV(RECT(0, 0, size, size), 4, colors[0], colors[1]);
    GdiFillCircle(7, 7, 3, GDI_WHITE);
}

static void test_icon_capture(void)
{
    enum { SIZE = NOVA_WM_SCENE_ICON_SIDE, MAX = SIZE * 2 };
    UINT32 direct[MAX * MAX], replay[MAX * MAX], icon[MAX * MAX], matte[MAX * MAX];
    const GdiColor colors[] = {GDI_C(0x4e, 0xd0, 0x8e), GDI_C(0x16, 0x84, 0x52)};
    for (int scale = 1; scale <= 2; scale++) {
        int side = SIZE * scale;
        size_t count = (size_t)side * side;
        for (size_t i = 0; i < count; i++)
            direct[i] = replay[i] = ((UINT32)i * 0x070907u) & 0x00ffffffu;
        GdiRenderTarget target = {
            .base = direct, .stride = side, .x1 = side, .y1 = side, .scale = scale,
            .screen_w = side, .screen_h = side, .bgr = false,
        };
        GdiRasterSetTarget(&target);
        assert(GdiCacheSave());
        GdiSetClip(RECT(1, 0, SIZE - 2, SIZE));
        GdiRasterCaptureIcon(icon, matte, SIZE, scale, paint_test_icon, colors);
        assert(GdiRasterReady() && GdiRasterGetTarget()->base == direct);
        GdiRect clip = GdiClipRect();
        assert(clip.x == 1 && clip.y == 0 && clip.w == SIZE - 2 && clip.h == SIZE);
        assert(GdiCacheRestore() && !memcmp(direct, replay, count * sizeof(*direct)));
        assert(icon[0] == 0 && icon[(side / 2) * side + side / 2] >> 24 == 255);
        paint_test_icon(colors, SIZE);
        target.base = replay;
        GdiRasterSetTarget(&target);
        GdiSetClip(RECT(1, 0, SIZE - 2, SIZE));
        GdiDrawImageDevice(0, 0, icon, side, side);
        for (size_t i = 0; i < count; i++)
            for (unsigned shift = 0; shift < 24; shift += 8) {
                int a = (int)(direct[i] >> shift & 255), b = (int)(replay[i] >> shift & 255);
                assert(abs(a - b) <= 2);
            }
    }
    GdiRasterDiscardCache();
    GdiRasterSetTarget(NULL);
}

static void test_wide_pixel_spans(void)
{
    UINT32 pixels[12], src[10];
    for (unsigned i = 0; i < 10; i++) src[i] = 0x9b000000u | ((i * 731639u) & 0x00ffffffu);
    for (int bgr = 0; bgr <= 1; bgr++) {
        GdiRasterSetTarget(&(GdiRenderTarget){
            .base = pixels, .stride = 12, .x1 = 10, .y1 = 1,
            .scale = 1, .screen_w = 10, .screen_h = 1, .bgr = bgr,
        });
        GdiSetClip(RECT(1, 0, 9, 1));
        for (int i = 0; i < 12; i++) pixels[i] = 0xdeadbeefu;
        GdiBlitBGRA(RECT(0, 0, 10, 1), src, 10);
        assert(pixels[0] == 0xdeadbeefu && pixels[10] == 0xdeadbeefu && pixels[11] == 0xdeadbeefu);
        for (int i = 1; i < 10; i++) {
            UINT32 expected = src[i] & 0x00ffffffu;
            if (bgr) expected = (expected & 0xff) << 16 | (expected & 0xff00) | expected >> 16;
            assert(pixels[i] == expected);
        }

        GdiColor color = GDI_C(0xff, 0x31, 0);
        UINT32 packed = bgr ? 0x00ff3100u : 0x000031ffu;
        for (unsigned a = 0; a <= 255; a++) {
            for (int i = 0; i < 10; i++) pixels[i] = src[i];
            GdiAlphaFill(RECT(0, 0, 10, 1), color, (int)a);
            assert(pixels[0] == src[0] && pixels[10] == 0xdeadbeefu && pixels[11] == 0xdeadbeefu);
            for (int i = 1; i < 10; i++) {
                UINT32 expected = 0;
                for (unsigned shift = 0; shift < 24; shift += 8) {
                    UINT32 d = (src[i] >> shift) & 255, s = (packed >> shift) & 255;
                    expected |= ((s * a + d * (255 - a) + 127) / 255) << shift;
                }
                assert(pixels[i] == (a ? expected : src[i]));
            }
        }
    }
    GdiRasterSetTarget(NULL);
}

int main(void)
{
    test_partial_frame();
    test_cursor_save_under();
    test_background_cache();
    test_icon_export();
    test_icon_capture();
    test_wide_pixel_spans();
    return 0;
}
