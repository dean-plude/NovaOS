#include <assert.h>
#include <stdlib.h>

#undef __unused
#undef __used
#include "../../kernel/gdi/raster.h"
#include "../../kernel/hal/display.h"
#include "../../kernel/ke/probe.h"
#include "../../kernel/um/um_wm_target.h"

enum { STRIDE = 8, ROWS = 4, GREEN = 0x00112233 };
static UINT32 source[ROWS][STRIDE], back[ROWS][STRIDE];
static GdiRenderTarget target;
static GdiRect bounds;
static bool ready, software_vbe;
static int monitors, bounds_calls, copies, fail_copy, allocations, frees;

bool GdiRasterReady(void) { return ready; }
int GdiMonitorCount(void) { return monitors; }
const GdiRenderTarget *GdiRasterGetTarget(void) { return &target; }
GdiRect GdiMonitorRect(int head) { (void)head; abort(); }
int GdiMonitorScale(int head) { (void)head; abort(); }
int DisplayHeadCount(void) { return monitors; }
bool DisplayCanPresentWmScene(void) { return software_vbe; }
bool DisplayCanTestWmVirtualGrant(void) { return false; }
DisplayMode DisplayHeadMode(int head) { (void)head; abort(); }

bool GdiSetBounds(const GdiRect *r)
{
    bounds = *r;
    bounds_calls++;
    return true;
}

void *kmalloc(size_t bytes)
{
    allocations++;
    return malloc(bytes);
}

void kfree(void *p)
{
    frees++;
    free(p);
}

bool MmIsUserRange(UINT64 address, UINT64 length)
{
    const uintptr_t low = (uintptr_t)source, high = low + sizeof(source);
    return address >= low && address <= high && length <= high - address;
}

NTSTATUS CopyFromUser(void *dst, const void *src, size_t bytes)
{
    assert(MmIsUserRange((uintptr_t)src, bytes));
    /* The uaccess routine may have changed part of the scratch on fault. */
    __builtin_memcpy(dst, src, bytes);
    copies++;
    return copies == fail_copy ? STATUS_ACCESS_VIOLATION : STATUS_SUCCESS;
}

static void reset(void)
{
    target = (GdiRenderTarget){
        .base = &back[0][0], .stride = STRIDE, .x0 = -4, .y0 = -2,
        .x1 = 2, .y1 = 2, .scale = 2, .screen_w = 7, .screen_h = 5, .bgr = true,
    };
    ready = true;
    software_vbe = true;
    monitors = 1;
    bounds_calls = copies = fail_copy = allocations = frees = 0;
    for (unsigned y = 0; y < ROWS; y++) {
        for (unsigned x = 0; x < STRIDE; x++) {
            source[y][x] = 0xA5112200u + y * STRIDE + x;
            back[y][x] = GREEN;
        }
    }
}

static void check_untouched(void)
{
    assert(bounds_calls == 0);
    for (unsigned y = 0; y < ROWS; y++)
        for (unsigned x = 0; x < STRIDE; x++)
            assert(back[y][x] == GREEN);
}

static void partial_and_changed_mode(void)
{
    reset();
    NovaWmTargetMode mode;
    assert(UmWmTargetSnapshot(&mode));
    assert(UmWmTargetSnapshotEligible(&mode));
    software_vbe = false;
    assert(!UmWmTargetSnapshotEligible(&mode));
    software_vbe = true;
    assert(mode.width == 6 && mode.height == 4 && mode.stride_bytes == STRIDE * sizeof(UINT32));
    assert(mode.screen_width == 7 && mode.screen_height == 5);
    assert(mode.format == NOVA_WM_TARGET_BGRX32 && mode.scale == 2);
    NovaWmTargetDamage damage = { .x = -1, .y = -1, .width = 2, .height = 2 };
    UmWmTargetFrame frame = {0};

    assert(UmWmTargetStage(&mode, &damage, (uintptr_t)source, sizeof(source), &frame) == STATUS_SUCCESS);
    assert(copies == ROWS && allocations == 1 && frees == 0);
    for (unsigned y = 0; y < ROWS; y++)
        for (unsigned x = 0; x < 4; x++)
            assert(frame.pixels[y * 4 + x] == source[y][x + 2]);

    target.bgr = false;
    NovaWmTargetMode changed;
    assert(UmWmTargetSnapshot(&changed) && changed.format == NOVA_WM_TARGET_RGBX32);
    assert(!UmWmTargetApply(&frame));
    check_untouched();
    target.bgr = true;
    target.screen_h++;
    assert(!UmWmTargetApply(&frame));
    check_untouched();
    target.screen_h--;

    assert(UmWmTargetApply(&frame));
    assert(bounds_calls == 1 && bounds.x == -1 && bounds.y == -1 && bounds.w == 2 && bounds.h == 2);
    for (unsigned y = 0; y < ROWS; y++)
        for (unsigned x = 0; x < STRIDE; x++)
            assert(back[y][x] == (x >= 2 && x < 6 ? source[y][x] : GREEN));
    UmWmTargetDiscard(&frame);
    assert(!frame.pixels && frees == 1);
    UmWmTargetDiscard(&frame);
    assert(frees == 1);
}

static void failed_source(void)
{
    reset();
    NovaWmTargetMode mode;
    assert(UmWmTargetSnapshot(&mode));
    NovaWmTargetDamage damage = { .x = -2, .y = -1, .width = 3, .height = 2 };
    UmWmTargetFrame frame = {0};
    fail_copy = 2;
    assert(UmWmTargetStage(&mode, &damage, (uintptr_t)source, sizeof(source), &frame) == STATUS_ACCESS_VIOLATION);
    assert(!frame.pixels && copies == 2 && allocations == 1 && frees == 1);
    assert(!UmWmTargetApply(&frame));
    check_untouched();
}

static void invalid_requests(void)
{
    reset();
    NovaWmTargetMode mode;
    assert(UmWmTargetSnapshot(&mode));
    UmWmTargetFrame frame = {0};
    const NovaWmTargetDamage invalid[] = {
        { INT32_MIN, -1, 1, 1 }, { -2, INT32_MAX, 1, 1 },
        { -2, -1, UINT32_MAX, 1 }, { -2, -1, 1, UINT32_MAX },
        { -2, -1, 0, 1 }, { -2, -1, 1, 0 }, { 0, 0, 2, 1 },
    };
    for (size_t i = 0; i < ARRAY_LEN(invalid); i++)
        assert(UmWmTargetStage(&mode, &invalid[i], (uintptr_t)source, sizeof(source), &frame) == STATUS_INVALID_PARAMETER);
    NovaWmTargetDamage full = { .x = -2, .y = -1, .width = 3, .height = 2 };
    assert(UmWmTargetStage(&mode, &full, (uintptr_t)source, sizeof(source) - 1, &frame) == STATUS_INVALID_PARAMETER);
    assert(UmWmTargetStage(&mode, &full, UINT64_MAX - 32, sizeof(source), &frame) == STATUS_ACCESS_VIOLATION);
    mode.stride_bytes = 4;
    assert(UmWmTargetStage(&mode, &full, (uintptr_t)source, sizeof(source), &frame) == STATUS_INVALID_PARAMETER);
    assert(!frame.pixels && copies == 0 && allocations == 0);
    check_untouched();
}

static void target_limits(void)
{
    reset();
    NovaWmTargetMode mode;
    target.direct = true;
    assert(!UmWmTargetSnapshot(&mode));
    target.direct = false;
    monitors = 2;
    assert(!UmWmTargetSnapshot(&mode));
    monitors = 1;
    ready = false;
    assert(!UmWmTargetSnapshot(&mode));
    ready = true;

    /* 4096 * 2048 * four bytes is the upper boundary. Snapshotting
     * arbitrary mode sizes reads metadata only. */
    target = (GdiRenderTarget){
        .base = &back[0][0], .stride = 4096, .x1 = 4096, .y1 = 2048,
        .scale = 1, .screen_w = 4096, .screen_h = 2048,
    };
    assert(UmWmTargetSnapshot(&mode));
    assert((UINT64)mode.stride_bytes * mode.height == NOVA_WM_TARGET_MAX_BYTES);
    target.y1++;
    target.screen_h++;
    assert(!UmWmTargetSnapshot(&mode));
}

int main(void)
{
    partial_and_changed_mode();
    failed_source();
    invalid_requests();
    target_limits();
    return 0;
}
