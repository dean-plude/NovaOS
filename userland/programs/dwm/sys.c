/* sys.c — dwm.exe's Win32 half (sys.h) */
#include <windows.h>
#include <winternl.h>
#include "sys.h"

unsigned long long SysDwm(unsigned long long arg, unsigned op, void *ptr) { return NtNovaGuiCtl(arg, DWM_CTL, op, ptr); }

void SysUrgent(void)
{
    SetPriorityClass(GetCurrentProcess(), REALTIME_PRIORITY_CLASS);
    SetThreadPriority(GetCurrentThread(), -7);          /* 17 */
}

void *SysRoom(unsigned long long bytes)
{
    char *p = VirtualAlloc(NULL, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    for (unsigned long long i = 0; p && i < bytes; i += 4096) ((volatile char *)p)[i] = 0;
    return p;
}

void SysFree(void *p)    { if (p) VirtualFree(p, 0, MEM_RELEASE); }
void SysWait(unsigned ms) { Sleep(ms); }
