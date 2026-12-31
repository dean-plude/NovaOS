/*
 * ask.c — UpdateAsk: the update service's pipe, from a program that shows
 * what it does (novaupdate.h)
 */
#include <windows.h>
#include <novaupdate.h>
#include <stdio.h>
#include <string.h>

int UpdateAsk(int what, NovaUpdate *out, unsigned wait_ms)
{
    BYTE q = (BYTE)what;
    DWORD got = 0;
    ULONGLONG end = GetTickCount64() + wait_ms;
    do {                                                 /* (just after a start the service may not be up yet) */
        if (CallNamedPipeA(UPDATE_PIPE, &q, 1, out, sizeof(*out), &got, 1000) && got == sizeof(*out)) return 1;
        if (GetTickCount64() < end) Sleep(50);
    } while (GetTickCount64() < end);
    memset(out, 0, sizeof(*out));
    out->state = UPDATE_FAILED;
    snprintf(out->error, sizeof(out->error), "The NovaOS Update service is not running.");
    return 0;
}
