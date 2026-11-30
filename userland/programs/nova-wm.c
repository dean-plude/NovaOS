/* Control peer for the kernel-launched WM process. */
#include <stdio.h>
#include <winternl.h>
#include <windows.h>
#include "../../include/nova_wm.h"

__declspec(dllimport) LONG NTAPI NtNovaWmCtl(const NovaWmRequest *, ULONG, NovaWmReply *, ULONG);

#define ST_ACCESS_DENIED ((LONG)0xC0000022u)
#define ST_TIMEOUT       ((LONG)0x00000102u)

static LONG ctl(NovaWmRequest *request, NovaWmReply *reply)
{
    return NtNovaWmCtl(request, sizeof(*request), reply, reply ? sizeof(*reply) : 0);
}

int main(void)
{
    NovaWmRequest request = {
        .size = sizeof(request), .version = NOVA_WM_PROTOCOL_VERSION, .operation = NOVA_WM_REGISTER,
    };
    NovaWmReply reply;
    LONG status = ctl(&request, &reply);
    if (status == ST_ACCESS_DENIED) {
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
    }
}
