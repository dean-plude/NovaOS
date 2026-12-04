#include "present.h"
#include <stddef.h>

void GdiCopyPixels(uint32_t *dst, int dst_stride, const uint32_t *src, int src_stride,
                   int width, int height, int scale)
{
    if (scale == 1) {
        for (int y = 0; y < height; y++)
            __builtin_memcpy(dst + (size_t)y * dst_stride, src + (size_t)y * src_stride,
                             (size_t)width * sizeof(uint32_t));
    } else {
        /* Half the scale: the average of each 2x2 block */
        for (int y = 0; y < height; y++) {
            const uint32_t *a = src + (size_t)(2 * y) * src_stride, *b = a + src_stride;
            uint32_t *out = dst + (size_t)y * dst_stride;
            for (int x = 0; x < width; x++, a += 2, b += 2) {
                uint32_t rb = (a[0] & 0xFF00FF) + (a[1] & 0xFF00FF) + (b[0] & 0xFF00FF) + (b[1] & 0xFF00FF);
                uint32_t gg = (a[0] & 0x00FF00) + (a[1] & 0x00FF00) + (b[0] & 0x00FF00) + (b[1] & 0x00FF00);
                out[x] = (((rb + 0x020002) >> 2) & 0xFF00FF) | (((gg + 0x000200) >> 2) & 0x00FF00);
            }
        }
    }
}
