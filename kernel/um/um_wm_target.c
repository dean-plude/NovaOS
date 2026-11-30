#include "um_wm_target.h"
#include "../gdi/present.h"
#include "../gdi/raster.h"
#include "../hal/display.h"
#include "../ke/probe.h"
#include "../lib/string.h"
#include "../mm/vmm.h"

typedef struct {
    int width, height;             /* device pixels */
    size_t offset, pitch;          /* bytes in the full target */
    size_t row_bytes, bytes;       /* tight scratch */
    size_t target_bytes;
} TargetRows;

static bool valid_mode(const NovaWmTargetMode *m)
{
    if (m->scale < 1 || m->scale > GDI_MAX_SCALE ||
        (m->format != NOVA_WM_TARGET_BGRX32 && m->format != NOVA_WM_TARGET_RGBX32) ||
        !m->width || !m->height || !m->screen_width || !m->screen_height ||
        m->screen_width > INT32_MAX || m->screen_height > INT32_MAX)
        return false;
    if (!m->stride_bytes || m->stride_bytes % sizeof(UINT32) ||
        m->width > m->stride_bytes / sizeof(UINT32) ||
        m->height > NOVA_WM_TARGET_MAX_BYTES / m->stride_bytes)
        return false;
    if ((INT64)m->x + m->width > INT32_MAX || (INT64)m->y + m->height > INT32_MAX)
        return false;
    return m->x % (int)m->scale == 0 && m->y % (int)m->scale == 0 &&
           m->width % m->scale == 0 && m->height % m->scale == 0;
}

bool UmWmTargetSnapshotVirtual(NovaWmTargetMode *mode)
{
    if (!GdiRasterReady()) return false;
    const GdiRenderTarget *t = GdiRasterGetTarget();
    if (!t->base || t->direct || t->x1 <= t->x0 || t->y1 <= t->y0 ||
        t->stride <= 0 || (UINT64)t->stride * sizeof(UINT32) > UINT32_MAX ||
        t->screen_w <= 0 || t->screen_h <= 0)
        return false;
    NovaWmTargetMode snapshot = {
        .x = t->x0, .y = t->y0,
        .width = (UINT32)((INT64)t->x1 - t->x0), .height = (UINT32)((INT64)t->y1 - t->y0),
        .stride_bytes = (UINT32)t->stride * sizeof(UINT32), .scale = t->scale,
        .format = t->bgr ? NOVA_WM_TARGET_BGRX32 : NOVA_WM_TARGET_RGBX32,
        .screen_width = t->screen_w, .screen_height = t->screen_h,
    };
    if (!valid_mode(&snapshot)) return false;
    *mode = snapshot;
    return true;
}

bool UmWmTargetSnapshot(NovaWmTargetMode *mode)
{
    NovaWmTargetMode snapshot;
    if (GdiMonitorCount() != 1 || !UmWmTargetSnapshotVirtual(&snapshot) ||
        snapshot.width > snapshot.screen_width || snapshot.height > snapshot.screen_height)
        return false;
    *mode = snapshot;
    return true;
}

static bool matches_head(GdiRect logical, int scale, DisplayMode native)
{
    return scale >= 1 && scale <= GDI_MAX_SCALE && logical.w > 0 && logical.h > 0 &&
           (INT64)logical.w * scale == native.w && (INT64)logical.h * scale == native.h;
}

bool UmWmTargetSnapshotEligible(NovaWmTargetMode *mode)
{
    int heads = DisplayHeadCount();
#ifdef NOVA_WM_GL_SCENE_DIAG
    if (heads != 1) return false;
#endif
    if (heads == 1) {
#ifndef NOVA_WM_GL_SCENE_DIAG
        if (DisplayCanTestWmGrant()) return UmWmTargetSnapshot(mode);
#endif
#ifdef NOVA_WM_SCENE_TEST
        VgpuSceneOutput output;
        NovaWmTargetMode target;
        if (DisplaySceneRamPrimary(&output) && UmWmTargetSnapshot(&target) &&
            target.format == NOVA_WM_TARGET_BGRX32 && !target.x && !target.y &&
            target.width == (UINT32)output.screen.stride && target.height == (UINT32)output.screen.lines &&
            target.screen_width == target.width && target.screen_height == target.height) {
            *mode = target;
            return true;
        }
#endif
        return false;
    }
    NovaWmTargetMode target;
    if (heads != 2 || GdiMonitorCount() != heads || !DisplayCanTestWmVirtualGrant() ||
        !UmWmTargetSnapshotVirtual(&target) || target.format != NOVA_WM_TARGET_BGRX32)
        return false;

    GdiRect primary = GdiMonitorRect(0), secondary = GdiMonitorRect(1);
    int s0 = GdiMonitorScale(0), s1 = GdiMonitorScale(1);
    DisplayMode native0 = DisplayHeadMode(0);
    if (primary.x || primary.y || !matches_head(primary, s0, native0) ||
        !matches_head(secondary, s1, DisplayHeadMode(1)) ||
        target.scale != (UINT32)(s0 > s1 ? s0 : s1) ||
        target.screen_width != (UINT32)native0.w || target.screen_height != (UINT32)native0.h)
        return false;

    bool side = secondary.y == 0 && secondary.h == primary.h &&
                (secondary.x == primary.w || secondary.x == -secondary.w);
    bool stacked = secondary.x == 0 && secondary.w == primary.w &&
                   (secondary.y == primary.h || secondary.y == -secondary.h);
    if (!side && !stacked) return false;

    int x = secondary.x < 0 ? secondary.x : 0;
    int y = secondary.y < 0 ? secondary.y : 0;
    INT64 width = (INT64)primary.w + (side ? secondary.w : 0);
    INT64 height = (INT64)primary.h + (stacked ? secondary.h : 0);
    if (target.x != (INT64)x * target.scale || target.y != (INT64)y * target.scale ||
        target.width != width * target.scale || target.height != height * target.scale)
        return false;

    *mode = target;
    return true;
}

static bool plan_rows(const NovaWmTargetMode *m, const NovaWmTargetDamage *d, TargetRows *rows)
{
    if (!valid_mode(m) || !d->width || !d->height) return false;
    INT64 x = (INT64)d->x * m->scale - m->x;
    INT64 y = (INT64)d->y * m->scale - m->y;
    UINT64 width = (UINT64)d->width * m->scale;
    UINT64 height = (UINT64)d->height * m->scale;
    if (x < 0 || y < 0 || (UINT64)x + width > m->width || (UINT64)y + height > m->height)
        return false;

    /* These values fit size_t and int: the validated target spans at most
     * NOVA_WM_TARGET_MAX_BYTES and the rectangle lies wholly inside it. */
    size_t pitch = m->stride_bytes;
    size_t row_bytes = (size_t)width * sizeof(UINT32);
    *rows = (TargetRows){
        .width = (int)width, .height = (int)height,
        .offset = (size_t)y * pitch + (size_t)x * sizeof(UINT32), .pitch = pitch,
        .row_bytes = row_bytes, .bytes = row_bytes * (size_t)height,
        .target_bytes = pitch * m->height,
    };
    return true;
}

NTSTATUS UmWmTargetStage(const NovaWmTargetMode *mode, const NovaWmTargetDamage *damage,
                        UINT64 source, UINT64 source_bytes, UmWmTargetFrame *frame)
{
    TargetRows rows;
    if (frame->pixels || !plan_rows(mode, damage, &rows) || source_bytes != rows.target_bytes)
        return STATUS_INVALID_PARAMETER;
    if (!MmIsUserRange(source, source_bytes)) return STATUS_ACCESS_VIOLATION;
    UINT8 *pixels = kmalloc(rows.bytes);
    if (!pixels) return STATUS_NO_MEMORY;

    for (int y = 0; y < rows.height; y++) {
        UINT64 address = source + rows.offset + (size_t)y * rows.pitch;
        NTSTATUS status = CopyFromUser(pixels + (size_t)y * rows.row_bytes,
                                       (const void *)(uintptr_t)address, rows.row_bytes);
        if (!NT_SUCCESS(status)) {
            kfree(pixels);
            return status;
        }
    }
    *frame = (UmWmTargetFrame){ .mode = *mode, .damage = *damage, .pixels = (UINT32 *)pixels };
    return STATUS_SUCCESS;
}

bool UmWmTargetApply(const UmWmTargetFrame *frame)
{
    NovaWmTargetMode live;
    TargetRows rows;
    if (!frame->pixels || !UmWmTargetSnapshotVirtual(&live) || memcmp(&live, &frame->mode, sizeof(live)) ||
        !plan_rows(&live, &frame->damage, &rows))
        return false;

    const GdiRenderTarget *target = GdiRasterGetTarget();
    const NovaWmTargetDamage *damage = &frame->damage;
    GdiRect bounds = RECT(damage->x, damage->y, (int)damage->width, (int)damage->height);
    if (!GdiSetBounds(&bounds)) return false;
    UINT32 *out = target->base + rows.offset / sizeof(UINT32);
    GdiCopyPixels(out, target->stride, frame->pixels, rows.width, rows.width, rows.height, 1);
    return true;
}

void UmWmTargetDiscard(UmWmTargetFrame *frame)
{
    if (frame->pixels) kfree(frame->pixels);
    *frame = (UmWmTargetFrame){0};
}
