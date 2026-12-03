/* Range checks for software scanouts. */
#pragma once
#include "../include/types.h"

typedef struct {
    UINT64 base, bytes;
    int width, height, stride, pages;
} WmScanout;

static inline UINT64 wm_scanout_bytes(WmScanout scanout)
{
    if (!scanout.base || scanout.base % sizeof(UINT32) || scanout.bytes > UINT64_MAX - scanout.base ||
        scanout.width <= 0 || scanout.height <= 0 || scanout.stride < scanout.width ||
        scanout.pages < 1 || scanout.pages > 2 ||
        (UINT64)scanout.height > scanout.bytes / sizeof(UINT32) / scanout.stride / scanout.pages)
        return 0;
    return (UINT64)scanout.height * scanout.stride * sizeof(UINT32) * scanout.pages;
}

static inline bool WmScanoutValid(WmScanout scanout, UINT64 limit)
{
    UINT64 used = wm_scanout_bytes(scanout);
    return used && scanout.base < limit && used <= limit - scanout.base;
}

static inline bool WmScanoutPairValid(WmScanout primary, WmScanout secondary, UINT64 primary_limit)
{
    return WmScanoutValid(primary, primary_limit) &&
           secondary.pages == 1 && wm_scanout_bytes(secondary) &&
           (primary.base + primary.bytes <= secondary.base || secondary.base + secondary.bytes <= primary.base);
}
