#include <assert.h>
#include <stdlib.h>

/* The hosted system headers may define the same attribute macros. */
#undef __unused
#undef __used

#include "../../kernel/gdi/memory.h"
#include "../../kernel/gdi/raster.h"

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

int main(void)
{
    test_partial_frame();
    test_cursor_save_under();
    return 0;
}
