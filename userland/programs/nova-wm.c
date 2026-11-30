/* Control peer for the kernel-launched WM process. */
#include <stdio.h>
#include <winternl.h>
#include <windows.h>
#include "../../include/nova_wm.h"

__declspec(dllimport) LONG NTAPI NtNovaWmCtl(const NovaWmRequest *, ULONG, void *, ULONG);

#define ST_ACCESS_DENIED ((LONG)0xC0000022u)
#define ST_TIMEOUT       ((LONG)0x00000102u)
#define ST_INVALID_PARAMETER    ((LONG)0xC000000Du)
#define ST_INVALID_DEVICE_STATE ((LONG)0xC0000184u)
#define ST_DEVICE_NOT_READY     ((LONG)0xC00000A3u)
#define ST_NOT_SUPPORTED        ((LONG)0xC00000BBu)
#define ST_ACCESS_VIOLATION     ((LONG)0xC0000005u)

static NovaWmDisplayGrant display;
static uint64_t frame_sequence;
static int display_disabled, display_checks_done;

static LONG ctl(NovaWmRequest *request, NovaWmReply *reply)
{
    return NtNovaWmCtl(request, sizeof(*request), reply, reply ? sizeof(*reply) : 0);
}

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
    static const uint32_t colours[] = { 0x000000ff, 0x0000ff00, 0x00ff0000, 0x00ffffff };
    uint32_t pixels[NOVA_WM_DISPLAY_SIDE * NOVA_WM_DISPLAY_SIDE];
    for (unsigned y = 0; y < NOVA_WM_DISPLAY_SIDE; y++) {
        for (unsigned x = 0; x < NOVA_WM_DISPLAY_SIDE; x++) {
            unsigned quadrant = 2 * (y >= NOVA_WM_DISPLAY_SIDE / 2) + (x >= NOVA_WM_DISPLAY_SIDE / 2);
            pixels[y * NOVA_WM_DISPLAY_SIDE + x] = colours[quadrant];
        }
    }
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

int main(void)
{
    NovaWmRequest request = {
        .size = sizeof(request), .version = NOVA_WM_PROTOCOL_VERSION, .operation = NOVA_WM_REGISTER,
    };
    NovaWmReply reply;
    LONG status = ctl(&request, &reply);
    if (status == ST_ACCESS_DENIED) {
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
        request.wait_ms = NOVA_WM_WAIT_MAX_MS;
        request.sequence = 0;
        status = ctl(&request, &reply);
        if (status == ST_TIMEOUT) continue;
        if (status || reply.size != sizeof(reply) || reply.version != NOVA_WM_PROTOCOL_VERSION ||
            reply.event != NOVA_WM_EVENT_PING || reply.epoch != request.epoch ||
            reply.session != session || !reply.sequence || reply.reserved) return 1;
        request.operation = NOVA_WM_ACK;
        request.wait_ms = 0;
        request.sequence = reply.sequence;
        if (ctl(&request, NULL)) return 1;
        if (!display_step(request.epoch, session)) {
            puts("nova-wm: display grant test failed");
            return 1;
        }
    }
}
