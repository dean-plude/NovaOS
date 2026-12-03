#include <assert.h>
#include <stdlib.h>
#include <string.h>

#undef __unused
#undef __used
#include "../../kernel/gdi/memory.h"
#include "../../kernel/gdi/raster.h"
#include "../../kernel/gdi/syscursor.h"
#include "../../kernel/hal/display.h"
#include "../../kernel/hal/framebuffer.h"
#include "../../kernel/hal/wm_scanout.h"
#include "../../kernel/ke/printf.h"
#include "../../kernel/ke/probe.h"
#include "../../kernel/um/um_wm_target.h"

enum {
    LOGICAL_W = 1280, LOGICAL_H = 800, SCALE = 2,
    PRIMARY_PITCH = LOGICAL_W + 3, SECONDARY_PITCH = LOGICAL_W * SCALE + 5,
    PRIMARY_PIXELS = PRIMARY_PITCH * LOGICAL_H,
    SECONDARY_PIXELS = SECONDARY_PITCH * LOGICAL_H * SCALE,
};

static UINT32 primary[2][PRIMARY_PIXELS], secondary[SECONDARY_PIXELS];
static UINT32 *source;
static size_t source_bytes;
static int front, damage_calls[2];
static bool software_pair = true;
static bool cpu_allowed = true;
static bool secondary_presented = true;
static int head_count = 2;
static int secondary_native_width = LOGICAL_W * SCALE, secondary_native_height = LOGICAL_H * SCALE;

void fb_get_raw(FbRawSurface *out)
{
    *out = (FbRawSurface){
        .vram = primary[front], .stride = PRIMARY_PITCH,
        .width = LOGICAL_W, .height = LOGICAL_H, .bgr = true,
    };
}

int DisplayHeadCount(void) { return head_count; }
bool DisplayCanPresentWmScene(void) { return software_pair; }
bool UmScanoutBeforeCpu(void) { return cpu_allowed; }
bool DisplaySceneRamPrimary(VgpuSceneOutput *output) { (void)output; abort(); }
bool DisplaySceneRamDamage(const VgpuSceneOutput *output, int x, int y, int w, int h)
{
    (void)output; (void)x; (void)y; (void)w; (void)h;
    abort();
}
DisplayMode DisplayHeadMode(int head)
{
    if (head == 0) return (DisplayMode){ LOGICAL_W, LOGICAL_H };
    assert(head == 1);
    return (DisplayMode){ secondary_native_width, secondary_native_height };
}
UINT32 *DisplayHeadSurface(int head, int *stride)
{
    assert(head == 1);
    *stride = SECONDARY_PITCH;
    return secondary;
}

void DisplayHeadDamage(int head, int x, int y, int w, int h)
{
    assert(head == 0 || head == 1);
    int scale = head ? SCALE : 1;
    assert(x >= 0 && y >= 0 && w > 0 && h > 0);
    assert(x + w <= LOGICAL_W * scale && y + h <= LOGICAL_H * scale);
    damage_calls[head]++;
}

bool DisplaySceneSoftwareDamage(int head, int x, int y, int w, int h)
{
    if (head == 1 && !secondary_presented) return false;
    DisplayHeadDamage(head, x, y, w, h);
    return true;
}

bool DisplayCanFlip(void) { return true; }
UINT32 *DisplayBackPage(void) { return primary[front ^ 1]; }
void DisplayFlip(void) { front ^= 1; }
void DisplayStatAdd(int k, UINT64 n) { assert(k == DISPLAY_STAT_SCREEN && n); }
void kprintf(const char *fmt, ...) { (void)fmt; }
bool SysCursorAnimated(int id) { (void)id; abort(); }
void SysCursorRender(int id, int scale, int phase, bool shadow, UINT32 *pixels,
                     int *hx, int *hy, void *scratch)
{
    (void)id; (void)scale; (void)phase; (void)shadow; (void)pixels;
    (void)hx; (void)hy; (void)scratch;
    abort();
}

void *GdiAlloc(size_t bytes) { return malloc(bytes); }
void *GdiAllocZero(size_t bytes) { return calloc(1, bytes); }
void GdiFree(void *p) { free(p); }
void *kmalloc(size_t bytes) { return malloc(bytes); }
void kfree(void *p) { free(p); }

bool MmIsUserRange(UINT64 address, UINT64 bytes)
{
    UINT64 base = (uintptr_t)source;
    return address >= base && address - base <= source_bytes && bytes <= source_bytes - (address - base);
}
NTSTATUS CopyFromUser(void *dst, const void *src, size_t bytes)
{
    assert(MmIsUserRange((uintptr_t)src, bytes));
    memcpy(dst, src, bytes);
    return STATUS_SUCCESS;
}

static NovaWmTargetMode reset(void)
{
    front = 0;
    damage_calls[0] = damage_calls[1] = 0;
    memset(primary, 0xa5, sizeof(primary));
    memset(secondary, 0xa5, sizeof(secondary));
    assert(GdiDisplayChanged());
    assert(GdiMonitorScale(0) == 1 && GdiMonitorScale(1) == SCALE);
    NovaWmTargetMode mode;
    assert(!UmWmTargetSnapshot(&mode));
    assert(UmWmTargetSnapshotVirtual(&mode));
    NovaWmTargetMode eligible;
    assert(UmWmTargetSnapshotEligible(&eligible) && !memcmp(&mode, &eligible, sizeof(mode)));
    assert(mode.scale == SCALE && mode.format == NOVA_WM_TARGET_BGRX32);
    assert(mode.screen_width == LOGICAL_W && mode.screen_height == LOGICAL_H);
    assert(mode.stride_bytes == mode.width * sizeof(UINT32));
    assert((size_t)mode.stride_bytes * mode.height == source_bytes);
    return mode;
}

static void frame(const NovaWmTargetMode *mode, GdiRect area, UINT32 color, bool staged)
{
    int pitch = (int)mode->width;
    int x = area.x * SCALE - mode->x;
    int y = area.y * SCALE - mode->y;
    int w = area.w * SCALE;
    int h = area.h * SCALE;
    for (int row = y; row < y + h; row++)
        for (int col = x; col < x + w; col++)
            source[(size_t)row * pitch + col] = color + ((row & 1) * 0x020202) + ((col & 1) * 0x040404);

    if (staged) {
        NovaWmTargetDamage damage = { area.x, area.y, area.w, area.h };
        UmWmTargetFrame scratch = {0};
        assert(UmWmTargetStage(mode, &damage, (uintptr_t)source, source_bytes, &scratch) == STATUS_SUCCESS);
        assert(UmWmTargetApply(&scratch));
        UmWmTargetDiscard(&scratch);
    } else {
        /* The same native pixels written directly by the legacy painter. */
        assert(GdiSetBounds(&area));
        for (int row = y; row < y + h; row++) {
            size_t offset = (size_t)row * pitch + x;
            memcpy(GdiRasterGetTarget()->base + offset, source + offset, (size_t)w * sizeof(UINT32));
        }
    }
    assert(!memcmp(GdiRasterGetTarget()->base, source, source_bytes));
    GdiRect damage = GdiRasterFrameBounds();
    assert(damage.x == area.x * SCALE && damage.y == area.y * SCALE);
    assert(damage.w == w && damage.h == h);
    if (staged) assert(GdiPresentScene(NULL));
    else GdiPresent();
    GdiFlip();
}

static void render(const NovaWmTargetMode *mode, GdiRect seam, GdiRect primary_patch, bool staged)
{
    GdiRect all = GdiVirtualRect();
    frame(mode, all, 0x00112233, staged);
    frame(mode, seam, 0x00445566, staged);
    frame(mode, primary_patch, 0x00778899, staged);
    assert(damage_calls[0] == 3 && damage_calls[1] == 3);
    assert(front == 1);
}

static void compare_layout(GdiRect seam, GdiRect primary_patch, int logical_x, int logical_y)
{
    GdiSetMonitorOrigin(1, logical_x, logical_y);
    NovaWmTargetMode mode = reset();
    assert(mode.x == logical_x * SCALE && mode.y == logical_y * SCALE);
    assert(mode.width == (logical_x ? LOGICAL_W * 2 : LOGICAL_W) * SCALE);
    assert(mode.height == (logical_y ? LOGICAL_H * 2 : LOGICAL_H) * SCALE);
    render(&mode, seam, primary_patch, false);

    /* The primary averages the 2x raster and the secondary copies it 1:1.
     * Its padding and the primary pages' padding are never presented. */
    assert(primary[front][8 * PRIMARY_PITCH + 6] == 0x007a8b9c);
    assert(primary[front ^ 1][8 * PRIMARY_PITCH + 6] == 0x00142536);
    assert(secondary[0] == 0x00112233 && secondary[1] == 0x00152637);
    assert(secondary[SECONDARY_PITCH - 1] == 0xa5a5a5a5);
    assert(primary[front][PRIMARY_PITCH - 1] == 0xa5a5a5a5);

    UINT32 *old_primary = malloc(sizeof(primary)), *old_secondary = malloc(sizeof(secondary));
    assert(old_primary && old_secondary);
    memcpy(old_primary, primary, sizeof(primary));
    memcpy(old_secondary, secondary, sizeof(secondary));

    mode = reset();
    render(&mode, seam, primary_patch, true);
    assert(!memcmp(old_primary, primary, sizeof(primary)));
    assert(!memcmp(old_secondary, secondary, sizeof(secondary)));
    free(old_primary);
    free(old_secondary);
}

static void reject_changed_layout(void)
{
    NovaWmTargetMode mode;
    assert(UmWmTargetSnapshotVirtual(&mode));
    NovaWmTargetDamage damage = { mode.x / SCALE, mode.y / SCALE, 1, 1 };
    UmWmTargetFrame scratch = {0};
    assert(UmWmTargetStage(&mode, &damage, (uintptr_t)source, source_bytes, &scratch) == STATUS_SUCCESS);

    GdiSetMonitorOrigin(1, -LOGICAL_W, 0);
    reset();
    assert(!UmWmTargetApply(&scratch));
    assert(damage_calls[0] == 0 && damage_calls[1] == 0);
    UmWmTargetDiscard(&scratch);
}

static void check_output_eligibility(void)
{
    NovaWmTargetMode mode;
    GdiSetMonitorOrigin(1, LOGICAL_W, 0);
    reset();
    GdiSetMonitorOrigin(1, 0, LOGICAL_H);
    reset();

    software_pair = false;
    assert(!UmWmTargetSnapshotEligible(&mode));
    assert(!GdiPresentScene(NULL));
    assert(damage_calls[0] == 0 && damage_calls[1] == 0);
    software_pair = true;
    cpu_allowed = false;
    assert(!GdiPresentScene(NULL));
    assert(damage_calls[0] == 0 && damage_calls[1] == 0);
    cpu_allowed = true;
    assert(GdiSetBounds(NULL));
    secondary_presented = false;
    assert(!GdiPresentScene(NULL));
    assert(damage_calls[0] == 1 && damage_calls[1] == 0);
    secondary_presented = true;
    head_count = 3;
    assert(!UmWmTargetSnapshotEligible(&mode));
    head_count = 2;
    secondary_native_height++;
    assert(!UmWmTargetSnapshotEligible(&mode));   /* stale or fractional native geometry */
    secondary_native_height--;

    GdiSetMonitorOrigin(1, -LOGICAL_W, 1);
    assert(GdiDisplayChanged());
    assert(UmWmTargetSnapshotEligible(&mode));   /* bounded raster with gaps */

    secondary_native_width += 128;               /* aligned target above the byte limit */
    GdiSetMonitorOrigin(1, LOGICAL_W, 0);
    assert(GdiDisplayChanged());
    assert(!UmWmTargetSnapshotVirtual(&mode));
    assert(!UmWmTargetSnapshotEligible(&mode));
    secondary_native_width -= 128;
}

static void check_scanout_ranges(void)
{
    const UINT64 limit = 1ULL << 40;
    WmScanout primary = {
        .base = 0x40000000, .bytes = 0x800000, .width = LOGICAL_W,
        .height = LOGICAL_H, .stride = PRIMARY_PITCH, .pages = 2,
    };
    WmScanout secondary_head = {
        .base = primary.base + primary.bytes, .bytes = 0x1000000,
        .width = LOGICAL_W * SCALE, .height = LOGICAL_H * SCALE,
        .stride = SECONDARY_PITCH, .pages = 1,
    };
    assert(WmScanoutPairValid(primary, secondary_head, limit));
    assert(!WmScanoutPairValid(primary, secondary_head, primary.base + wm_scanout_bytes(primary) - 1));
    WmScanout bad = secondary_head;
    bad.base -= sizeof(UINT32);
    assert(!WmScanoutPairValid(primary, bad, limit));
    bad.base = primary.base - bad.bytes;
    assert(WmScanoutPairValid(primary, bad, limit));
    bad = secondary_head;
    bad.base = UINT64_MAX - 3;
    assert(!WmScanoutPairValid(primary, bad, limit));
    bad = secondary_head;
    bad.bytes = wm_scanout_bytes(bad) - 1;
    assert(!WmScanoutPairValid(primary, bad, limit));
    bad = secondary_head;
    bad.stride = bad.width - 1;
    assert(!WmScanoutPairValid(primary, bad, limit));
    bad = secondary_head;
    bad.width = 0;
    assert(!WmScanoutPairValid(primary, bad, limit));
    bad = secondary_head;
    bad.height = 0;
    assert(!WmScanoutPairValid(primary, bad, limit));
    bad = secondary_head;
    bad.pages = 2;
    assert(!WmScanoutPairValid(primary, bad, limit));
    primary.pages = 1;
    assert(WmScanoutPairValid(primary, secondary_head, limit));
}

int main(void)
{
    source_bytes = (size_t)LOGICAL_W * LOGICAL_H * SCALE * SCALE * 2 * sizeof(UINT32);
    assert(source_bytes <= NOVA_WM_TARGET_MAX_BYTES);
    source = malloc(source_bytes);
    assert(source);
    compare_layout(RECT(-2, 2, 4, 3), RECT(5, 7, 3, 3), -LOGICAL_W, 0);
    compare_layout(RECT(2, -2, 3, 4), RECT(5, 7, 3, 3), 0, -LOGICAL_H);
    reject_changed_layout();
    check_output_eligibility();
    check_scanout_ranges();
    GdiFree(GdiRasterGetTarget()->base);
    GdiRasterSetTarget(NULL);
    free(source);
    return 0;
}
