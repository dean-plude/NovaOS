/* Copy packed device pixels between an already-clipped pair of rectangles. */
#pragma once

#include <stdint.h>

/* The pointers start at the rectangles' top left, and strides are in pixels.
 * The source rectangle is width*scale by height*scale. At scale 1 the copy
 * preserves all four bytes. At scale 2 it averages the three color bytes
 * of each 2x2 block and clears the high byte. Buffers do not overlap. */
void GdiCopyPixels(uint32_t *dst, int dst_stride, const uint32_t *src, int src_stride,
                   int width, int height, int scale);
