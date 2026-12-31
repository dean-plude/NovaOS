/*
 * inflate.h — zlib streams, inflated (the userland the kernel carries, and
 *             novaui.dll's PNG pictures, which compiles this file too)
 */

#pragma once

#include "../include/types.h"

/* Inflate a zlib stream (RFC 1950/1951) into @dst; returns the number of
 * bytes produced, or -1 on error or if the output would exceed @cap. */
long ZlibInflate(const void *src, size_t len, void *dst, size_t cap);
