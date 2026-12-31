/*
 * png.h — PNG decoder (for icons)
 *
 * Decodes a PNG image (every colour type and bit depth, interlaced or not,
 * with tRNS transparency) to 32-bit pixels 0xAARRGGBB with straight alpha.
 * The zlib stream is inflated by a small built-in decoder.
 */

#pragma once

#include "../../kernel/include/types.h"

#define PNG_MAX_DIM    4096
#define PNG_MAX_PIXELS (4 * 1024 * 1024)      /* 16 MB decoded */

/* True if @data starts with the PNG signature. */
bool PngIsPng(const void *data, size_t len);

/* Decode @data.  On success *out is a kmalloc'd w*h array (free it with
 * kfree) and *w, *h are set; returns false for anything malformed. */
bool PngDecode(const void *data, size_t len, UINT32 **out, int *w, int *h);
