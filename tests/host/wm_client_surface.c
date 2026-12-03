#include <assert.h>

#undef __unused
#undef __used
#include "../../kernel/wm/client_surface.h"

static GdiRect clip;
static struct {
    GdiRect rect;
    int stride, scale;
    UINT32 pixels[8];
} blits[2];
static size_t nblits;

typedef struct {
    UINT64 offsets[4];
    size_t count[4];
    size_t nreads;
    UINT64 fail;
} Reader;

GdiRect GdiClipRect(void) { return clip; }

void GdiBlitBGRAScaled(GdiRect dst, const UINT32 *src, int stride, int scale)
{
    assert(nblits < ARRAY_LEN(blits));
    assert(stride * scale <= (int)ARRAY_LEN(blits[0].pixels));
    blits[nblits].rect = dst;
    blits[nblits].stride = stride;
    blits[nblits].scale = scale;
    for (int i = 0; i < stride * scale; i++) blits[nblits].pixels[i] = src[i];
    nblits++;
}

static bool read_pixels(void *context, UINT64 offset, UINT32 *dst, size_t count)
{
    Reader *r = context;
    assert(r->nreads < ARRAY_LEN(r->offsets));
    r->offsets[r->nreads] = offset;
    r->count[r->nreads++] = count;
    if (offset == r->fail) return false;
    for (size_t i = 0; i < count; i++) dst[i] = (UINT32)offset + (UINT32)i;
    return true;
}

static void check_blit(size_t i, int x, int y, int w, int scale, UINT32 first, UINT32 second)
{
    assert(i < nblits);
    GdiRect rect = blits[i].rect;
    int stride = w * scale;
    assert(rect.x == x && rect.y == y && rect.w == w && rect.h == 1);
    assert(blits[i].stride == stride && blits[i].scale == scale);
    for (int j = 0; j < stride; j++) {
        assert(blits[i].pixels[j] == first + (UINT32)j);
        if (scale == 2) assert(blits[i].pixels[stride + j] == second + (UINT32)j);
    }
}

static void test_embedded_2x(bool fail)
{
    WmClientSurface surface = {
        .destination = RECT(-5, -4, 6, 5), .client_w = 8, .client_h = 7,
        .src_x = 2, .src_y = 1, .bitmap_w = 11, .bitmap_h = 9, .stride = 13, .scale = 2,
    };
    UINT32 rows[8];
    Reader r = { .fail = fail ? 97 : UINT64_MAX };
    clip = RECT(-4, -3, 10, 10);
    nblits = 0;

    UINT64 painted = WmPaintClientSurface(&surface, rows, ARRAY_LEN(rows), read_pixels, &r);
    const UINT64 expected[] = { 58, 71, 84, 97 };
    assert(r.nreads == ARRAY_LEN(expected));
    for (size_t i = 0; i < r.nreads; i++) {
        assert(r.offsets[i] == expected[i]);
        assert(r.count[i] == 4);
    }
    assert(painted == (fail ? 32 : 64) && nblits == (fail ? 1 : 2));
    check_blit(0, -4, -3, 2, 2, 58, 71);
    if (!fail) check_blit(1, -4, -2, 2, 2, 84, 97);
}

static void test_top_level_1x(void)
{
    WmClientSurface surface = {
        .destination = RECT(-1, -1, 4, 4), .client_w = 4, .client_h = 4,
        .bitmap_w = 4, .bitmap_h = 4, .stride = 5, .scale = 1,
    };
    UINT32 rows[3];
    Reader r = { .fail = UINT64_MAX };
    clip = RECT(-1, -1, 3, 2);
    nblits = 0;

    assert(WmPaintClientSurface(&surface, rows, 2, read_pixels, &r) == 0);
    assert(r.nreads == 0 && nblits == 0);
    assert(WmPaintClientSurface(&surface, rows, ARRAY_LEN(rows), read_pixels, &r) == 24);
    assert(r.nreads == 2 && nblits == 2);
    assert(r.offsets[0] == 0 && r.offsets[1] == 5);
    check_blit(0, -1, -1, 3, 1, 0, 0);
    check_blit(1, -1, 0, 3, 1, 5, 0);

    clip = RECT(5, 5, 1, 1);
    assert(WmPaintClientSurface(&surface, rows, ARRAY_LEN(rows), read_pixels, &r) == 0);
    assert(r.nreads == 2 && nblits == 2);
}

static void test_fully_clipped_bitmap(void)
{
    WmClientSurface surface = {
        .destination = RECT(-48, 24, 580, 80), .client_w = 1920, .client_h = 1100,
        .src_x = 1340, .bitmap_w = 2560, .bitmap_h = 1600, .stride = 2560, .scale = 2,
    };
    UINT32 rows[8];
    Reader r = { .fail = UINT64_MAX };
    clip = surface.destination;
    nblits = 0;

    GdiRect extent = WmClientSurfaceExtent(&surface);
    assert(extent.x == -48 && extent.y == 24 && extent.w == 0 && extent.h == 0);
    assert(WmPaintClientSurface(&surface, rows, ARRAY_LEN(rows), read_pixels, &r) == 0);

    surface.src_x = 1279;
    surface.src_y = 799;
    extent = WmClientSurfaceExtent(&surface);
    assert(extent.w == 1 && extent.h == 1);
    surface.src_y++;
    extent = WmClientSurfaceExtent(&surface);
    assert(extent.w == 0 && extent.h == 0);
    assert(WmPaintClientSurface(&surface, rows, ARRAY_LEN(rows), read_pixels, &r) == 0);
    assert(r.nreads == 0 && nblits == 0);
}

int main(void)
{
    test_embedded_2x(false);
    test_embedded_2x(true);
    test_top_level_1x();
    test_fully_clipped_bitmap();
    return 0;
}
