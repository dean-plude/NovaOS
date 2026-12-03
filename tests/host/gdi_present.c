#include "../../kernel/gdi/present.h"

#include <assert.h>

enum {
    SRC_STRIDE = 9,
    SRC_ROWS = 6,
    DST_STRIDE = 7,
    DST_ROWS = 4,
    WIDTH = 3,
    HEIGHT = 2,
};

static uint32_t average(const uint32_t *src)
{
    uint32_t result = 0;
    for (unsigned shift = 0; shift < 24; shift += 8) {
        unsigned sum = ((src[0] >> shift) & 255) + ((src[1] >> shift) & 255) +
                       ((src[SRC_STRIDE] >> shift) & 255) + ((src[SRC_STRIDE + 1] >> shift) & 255);
        result |= ((sum + 2) / 4) << shift;
    }
    return result;
}

static void check_partial_copy(int scale)
{
    uint32_t src[SRC_ROWS * SRC_STRIDE];
    uint32_t dst[DST_ROWS * DST_STRIDE];
    const uint32_t sentinel = 0xDEADBEEF;

    for (unsigned i = 0; i < sizeof(src) / sizeof(*src); i++)
        src[i] = 0xFEDCBA98u + 0x3D736B1Fu * i;
    for (unsigned i = 0; i < sizeof(dst) / sizeof(*dst); i++)
        dst[i] = sentinel;

    /* A dirty rectangle starts inside both padded surfaces. */
    GdiCopyPixels(dst + DST_STRIDE + 2, DST_STRIDE, src + SRC_STRIDE + 1, SRC_STRIDE,
                  WIDTH, HEIGHT, scale);

    for (int y = 0; y < DST_ROWS; y++) {
        for (int x = 0; x < DST_STRIDE; x++) {
            uint32_t expected = sentinel;
            if (y >= 1 && y < 1 + HEIGHT && x >= 2 && x < 2 + WIDTH) {
                const uint32_t *pixel = src + (1 + (y - 1) * scale) * SRC_STRIDE + 1 + (x - 2) * scale;
                expected = scale == 1 ? *pixel : average(pixel);
            }
            assert(dst[y * DST_STRIDE + x] == expected);
        }
    }
}

int main(void)
{
    check_partial_copy(1);
    check_partial_copy(2);
    return 0;
}
