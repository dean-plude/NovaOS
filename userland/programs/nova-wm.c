/* Control peer for the kernel-launched WM process. */
#include <stdio.h>
#include <string.h>
#include <winternl.h>
#include <windows.h>
#include "../../include/nova_wm.h"
#ifndef NOVA_WM_SURFACES_ONLY
#include "../../include/nova_wm_geometry.h"
#include "../../include/nova_wm_focus.h"
#include "../../kernel/wm/focus_txn.h"
#include "../../kernel/wm/position_txn.h"
#include "../../kernel/wm/activation_txn.h"
#include "../../kernel/wm/visibility_txn.h"
#include "../../kernel/wm/modal_txn.h"
#include "../../include/nova_wm_capture.h"
#include "../../include/nova_wm_click.h"
#include "../../include/nova_wm_show_desktop.h"
#include "../../kernel/wm/geometry_txn.h"
#include "nova-wm/render.h"
#endif
#include "nova-wm/scene.h"

__declspec(dllimport) LONG NTAPI NtNovaWmCtl(const NovaWmRequest *, ULONG, void *, ULONG);

#define ST_ACCESS_DENIED ((LONG)0xC0000022u)
#define ST_TIMEOUT       ((LONG)0x00000102u)
#define ST_INVALID_PARAMETER    ((LONG)0xC000000Du)
#define ST_INVALID_DEVICE_STATE ((LONG)0xC0000184u)
#define ST_DEVICE_NOT_READY     ((LONG)0xC00000A3u)
#define ST_NOT_SUPPORTED        ((LONG)0xC00000BBu)
#define ST_ACCESS_VIOLATION     ((LONG)0xC0000005u)

static LONG ctl(NovaWmRequest *request, NovaWmReply *reply)
{
    return NtNovaWmCtl(request, sizeof(*request), reply, reply ? sizeof(*reply) : 0);
}

#ifndef NOVA_WM_SURFACES_ONLY
static NovaWmDisplayGrant display;
static uint64_t frame_sequence;
static int display_disabled, display_checks_done;

static NovaWmRequest display_acquire_request(uint64_t epoch)
{
    return (NovaWmRequest){
        .size = sizeof(NovaWmRequest), .version = NOVA_WM_PROTOCOL_VERSION,
        .operation = NOVA_WM_DISPLAY_ACQUIRE, .epoch = epoch,
    };
}

static NovaWmDisplayRequest display_request(unsigned op, uint64_t sequence)
{
    return (NovaWmDisplayRequest){
        .header = {
            .size = sizeof(NovaWmDisplayRequest), .version = NOVA_WM_PROTOCOL_VERSION,
            .operation = op, .epoch = display.header.epoch, .sequence = sequence,
        },
        .generation = display.generation, .grant = display.grant,
    };
}

static LONG present(const NovaWmDisplayRequest *request, NovaWmReply *reply)
{
    return NtNovaWmCtl(&request->header, sizeof(*request), reply, sizeof(*reply));
}

static LONG display_release(void)
{
    NovaWmDisplayRequest release = display_request(NOVA_WM_DISPLAY_RELEASE, 0);
    return NtNovaWmCtl(&release.header, sizeof(release), NULL, 0);
}

static int display_checks(void)
{
    NovaWmDisplayRequest r = display_request(NOVA_WM_DISPLAY_PRESENT, 1);
    NovaWmReply reply;
    r.width = r.height = NOVA_WM_DISPLAY_SIDE;
    if (NtNovaWmCtl(&r.header, sizeof(r) - 1, &reply, sizeof(reply)) != ST_INVALID_PARAMETER) return 0;
    r.x = -1;
    if (present(&r, &reply) != ST_INVALID_PARAMETER) return 0;
    r.x = 0;
    r.width = UINT32_MAX;
    if (present(&r, &reply) != ST_INVALID_PARAMETER) return 0;
    r.width = NOVA_WM_DISPLAY_SIDE;
    r.generation ^= 1;
    if (present(&r, &reply) != ST_INVALID_DEVICE_STATE) return 0;
    r.generation ^= 1;
    r.grant ^= 1;
    if (present(&r, &reply) != ST_INVALID_DEVICE_STATE) return 0;
    r.grant ^= 1;

    if (display_release()) return 0;
    if (present(&r, &reply) != ST_INVALID_DEVICE_STATE) return 0;
    SIZE_T got = 0;
    uint32_t old;
    LONG status = NtReadVirtualMemory(GetCurrentProcess(), (void *)(uintptr_t)display.address,
                                      &old, sizeof(old), &got);
    if (!status || got) return 0;

    NovaWmRequest acquire = display_acquire_request(display.header.epoch);
    if (NtNovaWmCtl(&acquire, sizeof(acquire), (void *)(uintptr_t)1, sizeof(display)) != ST_ACCESS_VIOLATION)
        return 0;
    display.grant = 0;
    puts("nova-wm: display metadata rejected and released view unmapped");
    fflush(stdout);
    return 1;
}

static int fill_display(void)
{
    uint32_t pixels[NOVA_WM_DISPLAY_SIDE * NOVA_WM_DISPLAY_SIDE];
    NovaWmPaintTestFrame(pixels);
    /* The process can lose the view across a modeset while it paints.
     * A VM write reports partial copy instead of faulting in that race. */
    SIZE_T written = 0;
    LONG status = NtWriteVirtualMemory(GetCurrentProcess(), (void *)(uintptr_t)display.address,
                                      pixels, sizeof(pixels), &written);
    return !status && written == sizeof(pixels);
}

static int display_read_checks(void)
{
    uint32_t pixel = 0;
    SIZE_T got = 0;
    if (NtReadVirtualMemory(GetCurrentProcess(), (void *)(uintptr_t)display.address,
                            &pixel, sizeof(pixel), &got) || got != sizeof(pixel) || pixel != 0x000000ff)
        return 0;

    uint32_t output = UINT32_C(0xdeadbeef);
    struct { int32_t x, y, w, h; uint64_t out; } read = {
        display.x, display.y, 1, 1, (uint64_t)(uintptr_t)&output,
    };
    return !NtNovaGuiCtl(0, 62 /* CTL_SCREEN_READ */, 0, &read) && output == UINT32_C(0xdeadbeef);
}

static int stale_display(void)
{
    display.grant = 0;
    puts("nova-wm: stale display grant rejected");
    fflush(stdout);
    return 1;
}

static int display_step(uint64_t epoch, uint32_t session)
{
    if (display_disabled) return 1;
    if (!display.grant) {
        NovaWmRequest request = display_acquire_request(epoch);
        LONG status = NtNovaWmCtl(&request, sizeof(request), &display, sizeof(display));
        if (status == ST_NOT_SUPPORTED) { display_disabled = 1; return 1; }
        if (status == ST_DEVICE_NOT_READY) return 1;
        if (status || display.header.size != sizeof(display) ||
            display.header.version != NOVA_WM_PROTOCOL_VERSION ||
            display.header.event != NOVA_WM_EVENT_DISPLAY_GRANT ||
            display.header.epoch != epoch || display.header.session != session || display.header.sequence ||
            display.header.reserved || display.reserved || !display.grant || !display.generation ||
            !display.address || !display.scale || display.width != NOVA_WM_DISPLAY_SIDE ||
            display.height != NOVA_WM_DISPLAY_SIDE || display.stride != NOVA_WM_DISPLAY_SIDE * sizeof(uint32_t) ||
            display.bytes != display.height * display.stride) return 0;
        if (!display_checks_done) {
            if (!display_checks()) return 0;
            display_checks_done = 1;
            return 1;
        }
        frame_sequence = 0;
        if (!fill_display()) {
            LONG status = display_release();
            display.grant = 0;
            return !status || status == ST_INVALID_DEVICE_STATE;
        }
    }

    NovaWmDisplayRequest request = display_request(NOVA_WM_DISPLAY_PRESENT, ++frame_sequence);
    request.width = display.width;
    request.height = display.height;
    NovaWmReply reply;
    LONG status = present(&request, &reply);
    if (status == ST_INVALID_DEVICE_STATE) return stale_display();
    if (status || reply.size != sizeof(reply) || reply.version != NOVA_WM_PROTOCOL_VERSION ||
        reply.event != NOVA_WM_EVENT_DISPLAY_ACK || reply.epoch != epoch || reply.session != session ||
        reply.sequence != frame_sequence || reply.reserved) return 0;

    if (frame_sequence == 1) {
        int checked = display_read_checks();
        status = present(&request, &reply);          /* same frame ACK without repaint */
        if (status == ST_INVALID_DEVICE_STATE) return stale_display();
        if (status || !checked) return 0;
        puts("nova-wm: active staging read verified and public scanout read denied");
        fflush(stdout);
    } else if (frame_sequence == 2) {
        request.header.sequence = 1;
        if (present(&request, &reply) != ST_INVALID_DEVICE_STATE) return 0;
        request.header.sequence = frame_sequence;
        status = present(&request, &reply);
        if (status == ST_INVALID_DEVICE_STATE) return stale_display();
        if (status) return 0;
        puts("nova-wm: older frame rejected after two acknowledgements");
        fflush(stdout);
    }
    return 1;
}

#endif

static NovaWmRequest surface_list_request(uint64_t epoch)
{
    return (NovaWmRequest){
        .size = sizeof(NovaWmRequest), .version = NOVA_WM_PROTOCOL_VERSION,
        .operation = NOVA_WM_LIST_SURFACES, .epoch = epoch,
    };
}

static NovaWmCopySurfaceRequest surface_copy_request(uint64_t epoch)
{
    return (NovaWmCopySurfaceRequest){
        .header = {
            .size = sizeof(NovaWmCopySurfaceRequest), .version = NOVA_WM_PROTOCOL_VERSION,
            .operation = NOVA_WM_COPY_SURFACE, .epoch = epoch,
        },
    };
}

static LONG copy_surface(const NovaWmCopySurfaceRequest *r, void *pixels, ULONG bytes)
{
    return NtNovaWmCtl(&r->header, sizeof(*r), pixels, bytes);
}

static int nonowner_surface_checks(void)
{
    NovaWmRequest list_request = surface_list_request(1);
    NovaWmSurfaceList list;
    list.header.size = UINT32_C(0xdeadbeef);
    if (NtNovaWmCtl(&list_request, sizeof(list_request), &list, sizeof(list)) != ST_ACCESS_DENIED ||
        list.header.size != UINT32_C(0xdeadbeef))
        return 0;

    NovaWmCopySurfaceRequest r = surface_copy_request(1);
    r.expected = (NovaWmSurfaceDesc){
        .generation = 1, .id = 1, .format = NOVA_WM_SURFACE_COLORREF,
        .width = 1, .height = 1, .scale = 1, .stride_bytes = 4,
    };
    r.slice.width = r.slice.height = 1;
    uint32_t pixel = UINT32_C(0xdeadbeef);
    if (copy_surface(&r, &pixel, sizeof(pixel)) != ST_ACCESS_DENIED || pixel != UINT32_C(0xdeadbeef))
        return 0;

    puts("nova-wm: ordinary launch denied surface list and copy");
    return 1;
}

/* -1 if consent retired the current epoch between proof calls. */
#ifndef NOVA_WM_SURFACES_ONLY
static int surface_bad_copy_checks(NovaWmCopySurfaceRequest r)
{
    static const uint32_t sentinel[] = { 0xdeadbeef, 0xdeadbeef, 0xdeadbeef, 0xdeadbeef };
    uint32_t output[4];
    memcpy(output, sentinel, sizeof(output));
    r.expected.generation ^= UINT64_C(0x8000000000000000);
    if (!r.expected.generation) r.expected.generation = 1;
    LONG status = copy_surface(&r, output, sizeof(output));
    if (memcmp(output, sentinel, sizeof(output))) return 0;
    if (status == ST_ACCESS_DENIED) return -1;
    if (status != ST_INVALID_DEVICE_STATE) return 0;
    r.slice.x = UINT32_MAX;
    if (copy_surface(&r, output, sizeof(output)) != ST_INVALID_PARAMETER ||
        memcmp(output, sentinel, sizeof(output)))
        return 0;
    puts("nova-wm: stale surface generation and out-of-bounds slice rejected");
    return 1;
}

static int surface_step(uint64_t epoch, uint32_t session)
{
    static NovaWmCopySurfaceRequest accepted;
    static int retired_checked;
    if (retired_checked) return 1;
    if (accepted.header.epoch != epoch) accepted = (NovaWmCopySurfaceRequest){0};

    NovaWmSurfaceList list;
    NovaWmRequest request = surface_list_request(epoch);
    LONG status = NtNovaWmCtl(&request, sizeof(request), &list, sizeof(list));
    if (status == ST_ACCESS_DENIED) return 1;
    if (status || list.header.version != NOVA_WM_PROTOCOL_VERSION ||
        list.header.event != NOVA_WM_EVENT_SURFACE_LIST || list.header.epoch != epoch ||
        list.header.session != session || list.header.sequence || list.header.reserved ||
        list.reserved || list.count > NOVA_WM_SURFACE_LIMIT ||
        list.header.size != offsetof(NovaWmSurfaceList, surfaces) + list.count * sizeof(list.surfaces[0]))
        return 0;

    if (accepted.expected.id) {
        for (uint32_t i = 0; i < list.count; i++)
            if (!memcmp(&list.surfaces[i], &accepted.expected, sizeof(accepted.expected))) return 1;
        static const uint32_t sentinel[] = { 0xdeadbeef, 0xdeadbeef, 0xdeadbeef, 0xdeadbeef };
        uint32_t output[4];
        memcpy(output, sentinel, sizeof(output));
        status = copy_surface(&accepted, output, sizeof(output));
        if (status == ST_ACCESS_DENIED) return 1;
        if (status != ST_INVALID_DEVICE_STATE || memcmp(output, sentinel, sizeof(output))) return 0;
        puts("nova-wm: previous surface no longer exposed and old copy rejected");
        fflush(stdout);
        retired_checked = 1;
        return 1;
    }

    /* Try the frontmost exposed window first. A newly created bitmap can
     * still be zero before its first WM_PAINT; wait for drawn pixels. */
    for (uint32_t i = list.count; i > 0; i--) {
        NovaWmCopySurfaceRequest r = surface_copy_request(epoch);
        r.expected = list.surfaces[i - 1];
        /* Keep the sample below WinHello's header during its periodic repaint. */
        uint32_t y = r.expected.height > 50 ? 48 * r.expected.scale : 4;
        r.slice = (NovaWmSurfaceSlice){ .x = 4, .y = y, .width = 2, .height = 2 };
        uint32_t pixels[4];
        if (!NovaWmSurfaceSliceFits(&r.expected, &r.slice, sizeof(pixels))) continue;
        status = copy_surface(&r, pixels, sizeof(pixels));
        if (status == ST_ACCESS_DENIED) return 1;
        if (status == ST_INVALID_DEVICE_STATE) continue;    /* changed after LIST */
        if (status) return 0;
        if (!(pixels[0] | pixels[1] | pixels[2] | pixels[3])) continue;
        int checked = surface_bad_copy_checks(r);
        if (checked <= 0) return checked < 0;
        accepted = r;
        printf("nova-wm: copied Win32 bitmap %u generation %llu sample %08x %08x %08x %08x\n",
               r.expected.id, (unsigned long long)r.expected.generation,
               pixels[0], pixels[1], pixels[2], pixels[3]);
        fflush(stdout);
        break;
    }
    return 1;
}

static int geometry_step(const NovaWmReply *notice)
{
    NovaWmRequest query = {
        .size = sizeof(query), .version = NOVA_WM_PROTOCOL_VERSION, .operation = NOVA_WM_GEOMETRY_GET,
        .epoch = notice->epoch, .sequence = notice->sequence,
    };
    NovaWmGeometryIntent intent;
    LONG status = NtNovaWmCtl(&query, sizeof(query), &intent, sizeof(intent));
    if (status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE) return 1;
    if (status || intent.header.size != sizeof(intent) || intent.header.version != NOVA_WM_PROTOCOL_VERSION ||
        intent.header.event != NOVA_WM_EVENT_GEOMETRY_INTENT || intent.header.reserved ||
        intent.header.epoch != notice->epoch || intent.header.sequence != notice->sequence ||
        intent.header.session != notice->session)
        return 0;

    NovaWmGeometryApplyRequest apply = {.header = query};
    apply.header.size = sizeof(apply);
    apply.header.operation = NOVA_WM_GEOMETRY_APPLY;
    if (!WmGeometryDecide(&intent.state, &apply.decision)) return 0;
    status = NtNovaWmCtl(&apply.header, sizeof(apply), NULL, 0);
    return !status || status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE;
}

static int focus_step(const NovaWmReply *notice)
{
    NovaWmRequest query = {
        .size = sizeof(query), .version = NOVA_WM_PROTOCOL_VERSION, .operation = NOVA_WM_FOCUS_GET,
        .epoch = notice->epoch, .sequence = notice->sequence,
    };
    NovaWmFocusIntent intent;
    LONG status = NtNovaWmCtl(&query, sizeof(query), &intent, sizeof(intent));
    if (status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE) return 1;
    if (status || intent.header.size != sizeof(intent) || intent.header.version != NOVA_WM_PROTOCOL_VERSION ||
        intent.header.event != NOVA_WM_EVENT_FOCUS_INTENT || intent.header.reserved ||
        intent.header.epoch != notice->epoch || intent.header.sequence != notice->sequence ||
        intent.header.session != notice->session)
        return 0;

    NovaWmFocusApplyRequest apply = {.header = query};
    apply.header.size = sizeof(apply);
    apply.header.operation = NOVA_WM_FOCUS_APPLY;
    if (!WmFocusDecide(&intent.state, &apply.decision)) return 0;
    status = NtNovaWmCtl(&apply.header, sizeof(apply), NULL, 0);
    return !status || status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE;
}

static int position_step(const NovaWmReply *notice)
{
    NovaWmRequest query = {
        .size = sizeof(query), .version = NOVA_WM_PROTOCOL_VERSION, .operation = NOVA_WM_POSITION_GET,
        .epoch = notice->epoch, .sequence = notice->sequence,
    };
    NovaWmPositionIntent intent;
    LONG status = NtNovaWmCtl(&query, sizeof(query), &intent, sizeof(intent));
    if (status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE) return 1;
    if (status || intent.header.size != sizeof(intent) || intent.header.version != NOVA_WM_PROTOCOL_VERSION ||
        intent.header.event != NOVA_WM_EVENT_POSITION_INTENT || intent.header.reserved ||
        intent.header.epoch != notice->epoch || intent.header.sequence != notice->sequence ||
        intent.header.session != notice->session)
        return 0;

    NovaWmPositionApplyRequest apply = {.header = query};
    apply.header.size = sizeof(apply);
    apply.header.operation = NOVA_WM_POSITION_APPLY;
    if (!WmPositionDecide(&intent.state, &apply.decision)) return 0;
    status = NtNovaWmCtl(&apply.header, sizeof(apply), NULL, 0);
    return !status || status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE;
}

static int activation_step(const NovaWmReply *notice)
{
    NovaWmRequest query = {
        .size = sizeof(query), .version = NOVA_WM_PROTOCOL_VERSION, .operation = NOVA_WM_ACTIVATION_GET,
        .epoch = notice->epoch, .sequence = notice->sequence,
    };
    NovaWmActivationIntent intent;
    LONG status = NtNovaWmCtl(&query, sizeof(query), &intent, sizeof(intent));
    if (status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE) return 1;
    if (status || intent.header.size != sizeof(intent) || intent.header.version != NOVA_WM_PROTOCOL_VERSION ||
        intent.header.event != NOVA_WM_EVENT_ACTIVATION_INTENT || intent.header.reserved ||
        intent.header.epoch != notice->epoch || intent.header.sequence != notice->sequence ||
        intent.header.session != notice->session)
        return 0;

    NovaWmActivationApplyRequest apply = {.header = query};
    apply.header.size = sizeof(apply);
    apply.header.operation = NOVA_WM_ACTIVATION_APPLY;
    if (!WmActivationDecide(&intent.state, &apply.decision)) return 0;
    status = NtNovaWmCtl(&apply.header, sizeof(apply), NULL, 0);
    return !status || status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE;
}

static int capture_step(const NovaWmReply *notice)
{
    NovaWmRequest query = {
        .size = sizeof(query), .version = NOVA_WM_PROTOCOL_VERSION, .operation = NOVA_WM_CAPTURE_GET,
        .epoch = notice->epoch, .sequence = notice->sequence,
    };
    NovaWmCaptureIntent intent;
    LONG status = NtNovaWmCtl(&query, sizeof(query), &intent, sizeof(intent));
    if (status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE) return 1;
    if (status || intent.header.size != sizeof(intent) || intent.header.version != NOVA_WM_PROTOCOL_VERSION ||
        intent.header.event != NOVA_WM_EVENT_CAPTURE_INTENT || intent.header.reserved ||
        intent.header.epoch != notice->epoch || intent.header.sequence != notice->sequence ||
        intent.header.session != notice->session)
        return 0;

    NovaWmCaptureApplyRequest apply = {.header = query};
    apply.header.size = sizeof(apply);
    apply.header.operation = NOVA_WM_CAPTURE_APPLY;
    if (!WmCaptureDecide(&intent.state, &apply.decision)) return 0;
    status = NtNovaWmCtl(&apply.header, sizeof(apply), NULL, 0);
    return !status || status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE;
}

static int click_step(const NovaWmReply *notice)
{
    NovaWmRequest query = {
        .size = sizeof(query), .version = NOVA_WM_PROTOCOL_VERSION, .operation = NOVA_WM_CLICK_GET,
        .epoch = notice->epoch, .sequence = notice->sequence,
    };
    NovaWmClickIntent intent;
    LONG status = NtNovaWmCtl(&query, sizeof(query), &intent, sizeof(intent));
    if (status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE) return 1;
    if (status || intent.header.size != sizeof(intent) || intent.header.version != NOVA_WM_PROTOCOL_VERSION ||
        intent.header.event != NOVA_WM_EVENT_CLICK_INTENT || intent.header.reserved ||
        intent.header.epoch != notice->epoch || intent.header.sequence != notice->sequence ||
        intent.header.session != notice->session)
        return 0;

    NovaWmClickApplyRequest apply = {.header = query};
    apply.header.size = sizeof(apply);
    apply.header.operation = NOVA_WM_CLICK_APPLY;
    if (!WmDecideClientClick(&intent.state, &apply.decision)) return 1;
    status = NtNovaWmCtl(&apply.header, sizeof(apply), NULL, 0);
    return !status || status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE;
}

static int show_desktop_step(const NovaWmReply *notice)
{
    NovaWmRequest query = {
        .size = sizeof(query), .version = NOVA_WM_PROTOCOL_VERSION, .operation = NOVA_WM_SHOW_DESKTOP_GET,
        .epoch = notice->epoch, .sequence = notice->sequence,
    };
    NovaWmShowDesktopIntent intent;
    LONG status = NtNovaWmCtl(&query, sizeof(query), &intent, sizeof(intent));
    if (status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE) return 1;
    if (status || intent.header.size != sizeof(intent) || intent.header.version != NOVA_WM_PROTOCOL_VERSION ||
        intent.header.event != NOVA_WM_EVENT_SHOW_DESKTOP_INTENT || intent.header.reserved ||
        intent.header.epoch != notice->epoch || intent.header.sequence != notice->sequence ||
        intent.header.session != notice->session)
        return 0;

    NovaWmShowDesktopApplyRequest apply = {.header = query};
    apply.header.size = sizeof(apply);
    apply.header.operation = NOVA_WM_SHOW_DESKTOP_APPLY;
    if (!WmShowDesktopDecide(&intent.state, &apply.decision)) return 1;
    status = NtNovaWmCtl(&apply.header, sizeof(apply), NULL, 0);
    return !status || status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE;
}

static int visibility_step(const NovaWmReply *notice)
{
    NovaWmRequest query = {
        .size = sizeof(query), .version = NOVA_WM_PROTOCOL_VERSION, .operation = NOVA_WM_VISIBILITY_GET,
        .epoch = notice->epoch, .sequence = notice->sequence,
    };
    NovaWmVisibilityIntent intent;
    LONG status = NtNovaWmCtl(&query, sizeof(query), &intent, sizeof(intent));
    if (status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE) return 1;
    if (status || intent.header.size != sizeof(intent) || intent.header.version != NOVA_WM_PROTOCOL_VERSION ||
        intent.header.event != NOVA_WM_EVENT_VISIBILITY_INTENT || intent.header.reserved ||
        intent.header.epoch != notice->epoch || intent.header.sequence != notice->sequence ||
        intent.header.session != notice->session)
        return 0;

    NovaWmVisibilityApplyRequest apply = {.header = query};
    apply.header.size = sizeof(apply);
    apply.header.operation = NOVA_WM_VISIBILITY_APPLY;
    if (!WmVisibilityDecide(&intent.state, &apply.decision)) return 0;
    status = NtNovaWmCtl(&apply.header, sizeof(apply), NULL, 0);
    return !status || status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE;
}

static int modal_step(const NovaWmReply *notice)
{
    NovaWmRequest query = {
        .size = sizeof(query), .version = NOVA_WM_PROTOCOL_VERSION, .operation = NOVA_WM_MODAL_GET,
        .epoch = notice->epoch, .sequence = notice->sequence,
    };
    NovaWmModalIntent intent;
    LONG status = NtNovaWmCtl(&query, sizeof(query), &intent, sizeof(intent));
    if (status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE) return 1;
    if (status || intent.header.size != sizeof(intent) || intent.header.version != NOVA_WM_PROTOCOL_VERSION ||
        intent.header.event != NOVA_WM_EVENT_MODAL_INTENT || intent.header.reserved ||
        intent.header.epoch != notice->epoch || intent.header.sequence != notice->sequence ||
        intent.header.session != notice->session)
        return 0;

    NovaWmModalApplyRequest apply = {.header = query};
    apply.header.size = sizeof(apply);
    apply.header.operation = NOVA_WM_MODAL_APPLY;
    if (!WmModalDecide(&intent.state, &apply.decision)) return 0;
    status = NtNovaWmCtl(&apply.header, sizeof(apply), NULL, 0);
    return !status || status == ST_ACCESS_DENIED || status == ST_INVALID_DEVICE_STATE;
}

static int focus_denies_ordinary(void)
{
    NovaWmFocusApplyRequest proof = {
        .header = {
            .size = sizeof(NovaWmRequest), .version = NOVA_WM_PROTOCOL_VERSION,
            .operation = NOVA_WM_FOCUS_GET, .epoch = 1, .sequence = 1,
        },
    };
    NovaWmFocusIntent intent = {0};
    if (NtNovaWmCtl(&proof.header, sizeof(proof.header), &intent, sizeof(intent)) != ST_ACCESS_DENIED ||
        intent.header.size)
        return 0;
    proof.header.size = sizeof(proof);
    proof.header.operation = NOVA_WM_FOCUS_APPLY;
    return NtNovaWmCtl(&proof.header, sizeof(proof), NULL, 0) == ST_ACCESS_DENIED;
}

static int geometry_denies_ordinary(void)
{
    NovaWmGeometryApplyRequest proof = {
        .header = {
            .size = sizeof(NovaWmRequest), .version = NOVA_WM_PROTOCOL_VERSION,
            .operation = NOVA_WM_GEOMETRY_GET, .epoch = 1, .sequence = 1,
        },
    };
    NovaWmGeometryIntent intent = {0};
    if (NtNovaWmCtl(&proof.header, sizeof(proof.header), &intent, sizeof(intent)) != ST_ACCESS_DENIED ||
        intent.header.size)
        return 0;
    proof.header.size = sizeof(proof);
    proof.header.operation = NOVA_WM_GEOMETRY_APPLY;
    return NtNovaWmCtl(&proof.header, sizeof(proof), NULL, 0) == ST_ACCESS_DENIED;
}

#endif

int main(void)
{
    NovaWmRequest request = {
        .size = sizeof(request), .version = NOVA_WM_PROTOCOL_VERSION, .operation = NOVA_WM_REGISTER,
    };
    NovaWmReply reply;
    LONG status = ctl(&request, &reply);
    if (status == ST_ACCESS_DENIED) {
#ifndef NOVA_WM_SURFACES_ONLY
        NovaWmRequest acquire = display_acquire_request(1);
        if (NtNovaWmCtl(&acquire, sizeof(acquire), &display, sizeof(display)) != ST_ACCESS_DENIED) return 1;
        NovaWmDisplayRequest probe = {
            .header = {
                .size = sizeof(probe), .version = NOVA_WM_PROTOCOL_VERSION,
                .operation = NOVA_WM_DISPLAY_PRESENT, .epoch = 1, .sequence = 1,
            },
            .generation = 1, .grant = 1, .width = 1, .height = 1,
        };
        if (present(&probe, &reply) != ST_ACCESS_DENIED) return 1;
        probe.header.operation = NOVA_WM_DISPLAY_RELEASE;
        probe.header.sequence = probe.width = probe.height = 0;
        if (NtNovaWmCtl(&probe.header, sizeof(probe), NULL, 0) != ST_ACCESS_DENIED) return 1;
        if (!geometry_denies_ordinary() || !focus_denies_ordinary()) return 1;
#endif
        if (!nonowner_surface_checks() || !NovaWmSceneRejectOrdinary()) return 1;
        puts("nova-wm: ordinary launch has no compositor role");
        return 0;
    }
    if (status || reply.size != sizeof(reply) || reply.version != NOVA_WM_PROTOCOL_VERSION ||
        reply.event != NOVA_WM_EVENT_NONE || !reply.epoch || !reply.session ||
        reply.sequence || reply.reserved) return 1;
    request.epoch = reply.epoch;
    DWORD session = reply.session;
    for (;;) {
        request.operation = NOVA_WM_WAIT;
        /* Scene damage wakes this wait. The one-second timeout is a bounded
         * fallback for theme generation changes until theme publication has
         * an explicit compositor notification. */
        request.wait_ms = NOVA_WM_WAIT_MAX_MS;
        request.sequence = 0;
        status = ctl(&request, &reply);
        if (status == ST_DEVICE_NOT_READY) continue;   /* consent WAIT expired without any reply */
        if (status == ST_TIMEOUT) {
            NovaWmSceneStep(request.epoch, session);
            continue;
        }
        if (status || reply.size != sizeof(reply) || reply.version != NOVA_WM_PROTOCOL_VERSION ||
            reply.session != session || !reply.sequence || reply.reserved) return 1;
        if (reply.event == NOVA_WM_EVENT_CONSENT_REJOIN) {
            if (!reply.epoch || reply.epoch == request.epoch || reply.sequence != reply.epoch) return 1;
            NovaWmRequest ack = request;
            ack.operation = NOVA_WM_ACK;
            ack.wait_ms = 0;
            ack.epoch = reply.epoch;
            ack.sequence = reply.sequence;
            status = ctl(&ack, NULL);
            if (status == ST_ACCESS_DENIED) continue;   /* another prompt opened before this ACK */
            if (status) return 1;
            request.epoch = ack.epoch;
            continue;
        }
        if (reply.epoch != request.epoch) return 1;
        if (reply.event == NOVA_WM_EVENT_SCENE_DIRTY) {
            NovaWmSceneStep(request.epoch, session);
            continue;
        }
#ifndef NOVA_WM_SURFACES_ONLY
        if (reply.event == NOVA_WM_EVENT_GEOMETRY_PENDING) {
            if (!geometry_step(&reply)) return 1;
            NovaWmSceneStep(request.epoch, session);
            continue;
        }
        if (reply.event == NOVA_WM_EVENT_FOCUS_PENDING) {
            if (!focus_step(&reply)) return 1;
            NovaWmSceneStep(request.epoch, session);
            continue;
        }
        if (reply.event == NOVA_WM_EVENT_POSITION_PENDING) {
            if (!position_step(&reply)) return 1;
            NovaWmSceneStep(request.epoch, session);
            continue;
        }
        if (reply.event == NOVA_WM_EVENT_ACTIVATION_PENDING) {
            if (!activation_step(&reply)) return 1;
            NovaWmSceneStep(request.epoch, session);
            continue;
        }
        if (reply.event == NOVA_WM_EVENT_CAPTURE_PENDING) {
            if (!capture_step(&reply)) return 1;
            NovaWmSceneStep(request.epoch, session);
            continue;
        }
        if (reply.event == NOVA_WM_EVENT_CLICK_PENDING) {
            if (!click_step(&reply)) return 1;
            NovaWmSceneStep(request.epoch, session);
            continue;
        }
        if (reply.event == NOVA_WM_EVENT_SHOW_DESKTOP_PENDING) {
            if (!show_desktop_step(&reply)) return 1;
            NovaWmSceneStep(request.epoch, session);
            continue;
        }
        if (reply.event == NOVA_WM_EVENT_VISIBILITY_PENDING) {
            if (!visibility_step(&reply)) return 1;
            NovaWmSceneStep(request.epoch, session);
            continue;
        }
        if (reply.event == NOVA_WM_EVENT_MODAL_PENDING) {
            if (!modal_step(&reply)) return 1;
            NovaWmSceneStep(request.epoch, session);
            continue;
        }
#endif
        if (reply.event != NOVA_WM_EVENT_PING) return 1;
        request.operation = NOVA_WM_ACK;
        request.wait_ms = 0;
        request.sequence = reply.sequence;
        status = ctl(&request, NULL);
        if (status == ST_ACCESS_DENIED) continue;   /* consent retired this heartbeat */
        if (status) return 1;
        NovaWmSceneStep(request.epoch, session);
#ifndef NOVA_WM_SURFACES_ONLY
        if (!surface_step(request.epoch, session)) {
            puts("nova-wm: client surface test failed");
            return 1;
        }
        if (!display_step(request.epoch, session)) {
            puts("nova-wm: display grant test failed");
            return 1;
        }
#endif
    }
}
