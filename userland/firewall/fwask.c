/*
 * fwask.c — FirewallAsk (fwask.h), on kernel32 alone
 */
#include <windows.h>
#include "fwask.h"

void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);

unsigned FirewallAsk(unsigned op, void *req, int *result)
{
    static volatile LONG away;                 /* it was waited for in vain: do not wait again */
    NovaFwAsk q;
    SIZE_T size = op >= NOVAFWC_RULE_AT && op <= NOVAFWC_RULE_DELETE ? sizeof(NovaFwRule) :
                  op == NOVAFWC_PROFILE_GET || op == NOVAFWC_PROFILE_SET ? sizeof(NovaFwProfile) :
                  op == NOVAFWC_NETWORK_GET || op == NOVAFWC_NETWORK_SET ? sizeof(NovaFwNetwork) : 0;
    DWORD got = 0;
    if (result) *result = 0;
    memset(&q, 0, sizeof(q));
    q.op = op;
    if (size) memcpy(&q.u, req, size);
    ULONGLONG end = GetTickCount64() + (away ? 0 : 6000);     /* (it may be starting, or starting again) */
    while (!CallNamedPipeA(FIREWALL_PIPE, &q, sizeof(q), &q, sizeof(q), &got, 1000) || got != sizeof(q)) {
        if (GetTickCount64() >= end) { away = 1; return 0x800706D9u; }
        Sleep(50);
    }
    away = 0;
    if (size) memcpy(req, &q.u, size);
    if (result) *result = q.result;
    return q.hr;
}
